// The Modbus master of a Ceza stove controller: polls its register blocks, reads the limits of its settings,
// writes settings and reads them back, and sends the board info.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "ceza-functions.h"
#include "modbus-rtu.h"

namespace ceza_modbus {

enum class RegisterKind : uint8_t {
  HOLDING_REGISTER,  // settings: read with function 0x03, written with 0x10
  INPUT_REGISTER,    // readings: read with function 0x04
};

// A run of registers read by one request.
struct RegisterBlock {
  RegisterKind kind;
  uint16_t first_register;
  uint16_t count;
};

// An IP address takes two registers.
constexpr uint16_t IP_ADDRESS_REGISTER_COUNT = 2;

// The holding registers a Ceza Wi-Fi board writes about itself.
struct BoardInfoRegisters {
  uint16_t state_register;
  uint16_t state_value;  // as a linked Ceza Wi-Fi board writes it
  uint16_t signal_register;  // Wi-Fi signal, dBm
  uint16_t ip_address_register;  // IP_ADDRESS_REGISTER_COUNT registers, the four numbers in order
  uint16_t ssid_register;  // text, zero padded
  uint16_t ssid_register_count;
};

// What the master needs to know about one controller family.
struct BusProfile {
  uint8_t address;
  const RegisterBlock *poll_blocks;
  size_t poll_block_count;
  // Blocks of holding registers whose limits function 0x41 gives.
  const RegisterBlock *limit_blocks;
  size_t limit_block_count;
  BoardInfoRegisters board_info;
  // The technical menu's password: never logged.
  RegisterBlock password_registers;
  // Also read the chrono state byte and the chrono programs in every round, as a Ceza Wi-Fi board does:
  // after the holding registers and before the input registers.
  bool polls_chrono;
  // Polled registers logged after each clock write the stove confirmed, inside one poll block; a count of 0
  // logs none.
  RegisterBlock stove_clock_registers;
  // What is known of those registers, for that log line.
  const char *stove_clock_note;
};

// The profile in use. Defined by the table file the component includes.
inline const BusProfile &bus_profile();

// True when registers `first` to `first + count - 1` of `kind` hold a private value of the profile: the board's
// IP address, the Wi-Fi name or the technical menu's password.
inline bool overlaps_private_registers(const BusProfile &profile, RegisterKind kind, uint16_t first, uint16_t count) {
  const auto overlaps = [kind, first, count](RegisterKind block_kind, uint16_t start, uint16_t length) {
    return block_kind == kind && first < start + length && start < first + count;
  };
  const BoardInfoRegisters &board_info = profile.board_info;
  const RegisterBlock &password = profile.password_registers;
  return overlaps(RegisterKind::HOLDING_REGISTER, board_info.ip_address_register, IP_ADDRESS_REGISTER_COUNT) ||
         overlaps(RegisterKind::HOLDING_REGISTER, board_info.ssid_register, board_info.ssid_register_count) ||
         overlaps(password.kind, password.first_register, password.count);
}

// The board info, sent to the stove as a Ceza Wi-Fi board sends it.
struct BoardInfo {
  bool is_wifi_connected = false;
  std::array<uint8_t, 4> ip_address = {0, 0, 0, 0};
  std::string ssid;
  int16_t signal_dbm = 0;
  // Unix timestamp shifted to local time; 0 while the board has no time.
  uint32_t local_time = 0;
};

// Reads "192.0.2.10" into four numbers up to 255; `%3u` also takes white space and a sign before a number.
inline bool parse_ip_address(const std::string &text, std::array<uint8_t, 4> &ip_address) {
  unsigned numbers[4];
  char rest;
  const int read = std::sscanf(text.c_str(), "%3u.%3u.%3u.%3u%c", &numbers[0], &numbers[1], &numbers[2], &numbers[3],
                               &rest);
  if (read != 4) {
    return false;
  }
  for (size_t index = 0; index < 4; index++) {
    if (numbers[index] > 255) {
      return false;
    }
    ip_address[index] = static_cast<uint8_t>(numbers[index]);
  }
  return true;
}

enum class AnswerStatus {
  ANSWERED,
  REFUSED,    // an exception answer
  NO_ANSWER,  // nothing, or an invalid frame, within answer_timeout_ms
};

inline const char *answer_status_to_string(AnswerStatus status) {
  switch (status) {
    case AnswerStatus::ANSWERED:
      return "answered";
    case AnswerStatus::REFUSED:
      return "refused";
    case AnswerStatus::NO_ANSWER:
      return "no answer";
  }
  return "";
}

// How a write ended.
enum class WriteResult {
  CONFIRMED,      // written, and the read-back shows it
  ALREADY_SET,    // not written: the register already held it
  NOT_KEPT,       // written, but the read-back shows another value
  REFUSED,        // the stove refused it; Bus::last_exception_code() says why
  NO_ANSWER,      // sent, no valid answer
  NOT_READ_BACK,  // written and answered, but the read-back got no valid answer
  NOT_CONNECTED,  // not sent: the link is down, or went down while it waited
  READ_ONLY,      // not sent: the master is set to read only
  EXPIRED,        // not sent: it waited longer than command_max_age_ms
  BUSY,           // not sent: max_waiting_writes writes already wait, twice as many for a stop
  BLOCKED,        // not sent: is_write_allowed said no, or is not set
  DROPPED,        // not sent: drop_unsent_bit_writes ended it before its write frame went out
  JUST_ANSWERING, // not sent: a start, and the stove started answering again after it was asked for
  NOT_ANSWERING,  // not sent: a start, its turn answer_gap_ms - answer_timeout_ms after the last answer's request
};

using WriteHandler = std::function<void(WriteResult)>;

class Bus {
 public:
  // Sends a frame on the wire. Set before the first loop().
  std::function<void(const Frame &)> transmit;
  // Called after every exchange, for logging: the request, how it ended and the answer.
  std::function<void(const Frame &request, AnswerStatus status, const Frame &answer)> on_exchange;
  // Called once per clock write when it ends: "clock write <local time> confirmed" with is_confirmed true when
  // the stove confirmed it, else "clock write <local time> not confirmed: <why>".
  std::function<void(bool is_confirmed, const std::string &text)> on_clock_result;
  // Called with the profile's stove_clock_registers as text, from the first poll that read them after a clock
  // write the stove confirmed, with the link up in between.
  std::function<void(const std::string &text)> on_stove_clock_read;

  // When true no write, command or board info is ever sent: the master only reads.
  bool read_only = false;
  // When true the board info and the clock are sent to the stove.
  bool sends_board_info = false;
  // Asked before a write, command or board info is taken and again at its turn on the wire: false ends it unsent.
  // Set by the layer above this one; while unset no write goes.
  std::function<bool()> is_write_allowed;

  // A valid answer must be complete this long after the request.
  uint32_t answer_timeout_ms = 500;
  // The pause between an answer and the next request.
  uint32_t request_gap_ms = 20;
  // No byte may arrive for this long before a request goes out, so a late answer is never taken for the next.
  uint32_t silent_interval_ms = 50;
  // After a request with no valid answer, the line must be silent this long: a late answer arrives in it.
  uint32_t late_answer_wait_ms = 200;
  // A 0x43 answer has no size field: it is complete when its checksum fits and no byte came for this long.
  uint32_t frame_gap_ms = 10;
  // A poll round starts this often.
  uint32_t poll_interval_ms = 1000;
  // A poll block not read for this long reads nothing until its next good read.
  uint32_t stale_block_ms = 5000;
  // A command first waits for one input block poll when that block's last poll is older than this.
  uint32_t input_block_max_age_ms = 2000;
  // The link is down after this long without a valid answer.
  uint32_t connection_timeout_ms = 10000;
  // A valid answer this long or more after the request of the last one went out counts as the stove starting to
  // answer (answering_start_ms).
  uint32_t answer_gap_ms = 3000;
  // A write still waiting this long after it was asked for ends EXPIRED, unsent; a stop (`is_stop`) never does.
  uint32_t command_max_age_ms = 2000;
  // The most writes that may wait, twice as many for a stop. Limits requests, read-backs and board info are not
  // counted.
  size_t max_waiting_writes = 8;
  // The board info is sent when the link comes up and again this often.
  uint32_t board_info_interval_ms = 15 * 60 * 1000;

  // Counters since boot.
  uint32_t request_count = 0;
  uint32_t failed_request_count = 0;
  // Bytes received while no request was out: late answers, or another master on the wire.
  uint32_t stray_byte_count = 0;
  // True once the stove confirmed the last clock it was sent.
  bool is_clock_confirmed = false;

  explicit Bus(const BusProfile &profile) : profile_(profile) {
    blocks_.resize(profile_.poll_block_count);
    limits_.resize(profile_.limit_block_count);
    // The input block is the profile's first block of input registers
    for (size_t index = 0; index < profile_.poll_block_count && !has_input_block_; index++) {
      if (profile_.poll_blocks[index].kind == RegisterKind::INPUT_REGISTER) {
        has_input_block_ = true;
        input_block_index_ = index;
      }
    }
  }
  // Queued requests hold this bus: a copy would answer them on the wrong one.
  Bus(const Bus &) = delete;
  Bus &operator=(const Bus &) = delete;

  // LINK

  // True while the stove answers. A time before the last answer counts as connected.
  bool is_connected(uint32_t now_ms) const {
    const int32_t since_answer_ms = static_cast<int32_t>(now_ms - last_answer_ms_);
    return has_answer_ && since_answer_ms < static_cast<int32_t>(connection_timeout_ms);
  }

  // True while every poll block holds a good read: false after a link loss, and once a block was not read for
  // stale_block_ms.
  bool is_ready() const {
    for (const BlockImage &block : blocks_) {
      if (!block.is_read) {
        return false;
      }
    }
    return true;
  }

  // Times the link went down since boot.
  uint32_t link_loss_count() const { return link_loss_count_; }

  // Times the stove started answering since boot, and when it last did: its first valid answer after boot, after a
  // link loss, or answer_gap_ms or more after the request of the last one went out.
  uint32_t answering_start_count() const { return answering_start_count_; }
  uint32_t answering_start_ms() const { return answering_start_ms_; }

  // The time given to the loop() call in progress, else to the last one: in a write handler called from loop(),
  // when the master ended the write.
  uint32_t loop_time_ms() const { return now_ms_; }

  // Goes up each time a polled value, a limit, a chrono program or the link state changes.
  uint32_t data_version() const { return data_version_; }

  // The exception code of the last answer that refused a request; 0 before the first.
  uint8_t last_exception_code() const { return last_exception_code_; }

  // REGISTER IMAGE

  // The last value read from a register. False when no poll block holds it, or its block is unread or stale.
  bool read_register(RegisterKind kind, uint16_t address, uint16_t &value) const {
    return read_block_value(kind, address, &BlockImage::is_read, value);
  }

  // Like read_register, but a stale block still gives the last value it held. False when no poll block holds
  // the register, or its block was not read since the link came up.
  bool read_register_since_link_up(RegisterKind kind, uint16_t address, uint16_t &value) const {
    return read_block_value(kind, address, &BlockImage::is_read_since_link_up, value);
  }

  // When the request of the last good read of the poll block that holds a register went out. False when no poll
  // block holds it, or its block is unread or stale.
  bool read_time_ms(RegisterKind kind, uint16_t address, uint32_t &read_ms) const {
    const size_t index = find_block(kind, address, &BlockImage::is_read);
    if (index == blocks_.size()) {
      return false;
    }
    read_ms = blocks_[index].read_ms;
    return true;
  }

  // The limits the stove gave for a holding register. False when it gave none yet.
  bool read_limits(uint16_t address, RegisterLimits &limits) const {
    for (size_t index = 0; index < limits_.size(); index++) {
      const RegisterBlock &block = profile_.limit_blocks[index];
      const bool is_inside = address >= block.first_register && address < block.first_register + block.count;
      if (is_inside && !limits_[index].empty()) {
        limits = limits_[index][address - block.first_register];
        return true;
      }
    }
    return false;
  }

  // The six chrono programs. False until read, after a link loss, and once not read for stale_block_ms.
  bool read_chrono_programs(ChronoPrograms &programs) const {
    if (!has_chrono_) {
      return false;
    }
    programs = chrono_;
    return true;
  }

  // True while a write to this holding register, or its read-back, waits or is on the wire.
  bool has_waiting_write(uint16_t address) const {
    if (is_in_flight_ && writes_register(in_flight_, address)) {
      return true;
    }
    for (const Request &request : urgent_) {
      if (writes_register(request, address)) {
        return true;
      }
    }
    return false;
  }

  // True while a write someone asked for, or its read-back, waits or is on the wire.
  bool has_unfinished_write() const {
    const auto is_of_asked_write = [](const Request &request) { return request.is_command || request.is_read_back; };
    return (is_in_flight_ && is_of_asked_write(in_flight_)) ||
           std::any_of(urgent_.begin(), urgent_.end(), is_of_asked_write);
  }

  // WRITES
  // Each returns true when it took the write, and calls `on_done` once: at once when the write is not taken,
  // else when it ends. `now_ms` is when the write was asked for: it ages from then. A stop (`is_stop`) never
  // expires: it waits for its turn as long as it takes, and may wait while fewer than twice max_waiting_writes wait.
  // A start (`is_start`, a clear, a motor run start) can light the stove or run a motor. Its first request, and a
  // bit write's write, go at their turn only while the request of the last valid answer went out less than
  // answer_gap_ms - answer_timeout_ms before, else it ends NOT_ANSWERING; and only while the stove has not started
  // answering again since it was asked for, else it ends JUST_ANSWERING. So a stove that answers each frame within
  // answer_timeout_ms answers a start less than answer_gap_ms after its last answer before it.

  // Writes whole holding registers from `first_register`, then reads them back.
  bool write_registers(uint16_t first_register, const std::vector<uint16_t> &values, uint32_t now_ms,
                       WriteHandler on_done, bool is_stop = false, bool is_start = false) {
    if (!accepts_write(now_ms, on_done, is_stop)) {
      return false;
    }
    queue_register_write(first_register, values, std::move(on_done), now_ms, false, 0, 0, is_stop, is_start);
    return true;
  }

  // Changes the bits of `mask` in one holding register to those of `bits`: reads it, writes the new bits, reads
  // it back; the other bits keep what the stove holds then. NOT_CONNECTED, nothing written, when the link went
  // down while the first read was out. A stop (`is_stop`) goes before the poll due after a request with no answer
  // (see is_input_poll_next); its write is a stop too. A start writes nothing when the answer to its read is the
  // stove starting to answer again: JUST_ANSWERING; its write is a start too.
  bool write_register_bits(uint16_t address, uint16_t mask, uint16_t bits, uint32_t now_ms, WriteHandler on_done,
                           bool is_stop = false, bool is_start = false) {
    if (!accepts_write(now_ms, on_done, is_stop)) {
      return false;
    }
    Request request = command_request(now_ms, on_done, is_start);
    request.frame = build_read_request(profile_.address, functions::READ_HOLDING_REGISTERS, address, 1);
    request.written_first = address;
    request.written_count = 1;
    request.is_stop = is_stop;
    request.skips_poll_after_no_answer = is_stop;
    request.bit_mask = mask;
    request.bits = static_cast<uint16_t>(bits & mask);
    const uint32_t link_losses_before = link_loss_count_;
    const uint32_t answering_starts_before = request.answering_starts_before;
    request.on_done = [this, address, mask, bits, now_ms, on_done, link_losses_before, is_stop, is_start,
                       answering_starts_before](AnswerStatus status, const Frame &answer) {
      std::vector<uint16_t> current;
      if (!is_read_answered(status, answer, functions::READ_HOLDING_REGISTERS, 1, current)) {
        on_done(to_write_result(status));
        return;
      }
      // This answer can be the one that brings the link back: no write follows a link loss
      if (link_loss_count_ != link_losses_before) {
        on_done(WriteResult::NOT_CONNECTED);
        return;
      }
      store_register(RegisterKind::HOLDING_REGISTER, address, current[0]);
      const uint16_t wanted = static_cast<uint16_t>((current[0] & ~mask) | (bits & mask));
      if (wanted == current[0]) {
        on_done(WriteResult::ALREADY_SET);
        return;
      }
      // It can also be the first answer after a gap: no start is written once the stove started answering again
      if (is_start && answering_start_count_ != answering_starts_before) {
        on_done(WriteResult::JUST_ANSWERING);
        return;
      }
      queue_register_write(address, {wanted}, on_done, now_ms, true, mask, static_cast<uint16_t>(bits & mask),
                           is_stop, is_start);
    };
    urgent_.push_back(std::move(request));
    return true;
  }

  // Ends with DROPPED every bit write of `mask` to `bits` in this holding register whose write frame has not gone
  // out: at once while it waits, and when its answer is in while its first read is on the wire.
  void drop_unsent_bit_writes(uint16_t address, uint16_t mask, uint16_t bits) {
    const auto is_unsent_bit_write = [address, mask, bits](const Request &request) {
      return mask != 0 && request.bit_mask == mask && request.bits == (bits & mask) &&
             request.written_first == address;
    };
    if (is_in_flight_ && !in_flight_.is_write && is_unsent_bit_write(in_flight_)) {
      in_flight_.is_dropped = true;
    }
    std::deque<Request> kept;
    std::deque<Request> dropped;
    for (Request &request : urgent_) {
      (is_unsent_bit_write(request) ? dropped : kept).push_back(std::move(request));
    }
    urgent_.swap(kept);
    for (Request &request : dropped) {
      request.on_dropped(WriteResult::DROPPED);
    }
  }

  // Clears the stove's alarm. CONFIRMED when the stove echoes the request. A start: the stove can relight once
  // cleared.
  bool clear_alarm(uint32_t now_ms, WriteHandler on_done) {
    if (!accepts_write(now_ms, on_done)) {
      return false;
    }
    Request request = command_request(now_ms, on_done, true);
    request.frame = build_clear_alarm_request(profile_.address);
    request.is_write = true;
    request.on_done = [this, on_done](AnswerStatus status, const Frame &answer) {
      const bool is_echoed = status == AnswerStatus::ANSWERED && is_clear_alarm_answer(answer, profile_.address);
      on_done(is_echoed ? WriteResult::CONFIRMED : to_write_result(status));
    };
    urgent_.push_back(std::move(request));
    return true;
  }

  // Starts or stops a motor run: `group` is command_groups::PELLET_FEEDER or FUMES_EXTRACTOR. CONFIRMED on any
  // valid 0x43 answer. A run start is a start (see WRITES); a stop may wait while fewer than twice
  // max_waiting_writes wait, and expires as any other write.
  bool run_motor(uint8_t group, bool is_on, uint32_t now_ms, WriteHandler on_done) {
    if (!accepts_write(now_ms, on_done, !is_on)) {
      return false;
    }
    Request request = command_request(now_ms, on_done, is_on);
    request.frame = build_motor_request(profile_.address, group, is_on);
    request.is_write = true;
    request.on_done = [this, on_done](AnswerStatus status, const Frame &answer) {
      const bool is_answered = status == AnswerStatus::ANSWERED && is_command_answer(answer, profile_.address);
      on_done(is_answered ? WriteResult::CONFIRMED : to_write_result(status));
    };
    urgent_.push_back(std::move(request));
    return true;
  }

  // Writes one chrono program, then reads all six back. `is_start`: the program change is a start (see WRITES).
  bool write_chrono_program(const ChronoProgram &program, uint32_t now_ms, WriteHandler on_done,
                            bool is_start = false) {
    if (!accepts_write(now_ms, on_done)) {
      return false;
    }
    Request request = command_request(now_ms, on_done, is_start);
    request.frame = build_write_chrono_request(profile_.address, program);
    request.is_write = true;
    request.on_done = [this, program, on_done](AnswerStatus status, const Frame &answer) {
      if (status != AnswerStatus::ANSWERED) {
        on_done(to_write_result(status));
        return;
      }
      if (!is_write_chrono_answer(answer, profile_.address, program.index)) {
        on_done(WriteResult::REFUSED);
        return;
      }
      Request read_back = chrono_read_request();
      read_back.is_read_back = true;
      read_back.on_dropped = [on_done](WriteResult) { on_done(WriteResult::NOT_READ_BACK); };
      read_back.on_done = [this, program, on_done](AnswerStatus read_status, const Frame &read_answer) {
        if (!store_chrono(read_status, read_answer)) {
          on_done(WriteResult::NOT_READ_BACK);
          return;
        }
        const bool is_kept = program.index < CHRONO_PROGRAM_COUNT && chrono_[program.index] == program;
        on_done(is_kept ? WriteResult::CONFIRMED : WriteResult::NOT_KEPT);
      };
      urgent_.push_front(std::move(read_back));
    };
    urgent_.push_back(std::move(request));
    return true;
  }

  // BOARD INFO

  // Gives the board info: the board's network and clock. It is sent when next due.
  void set_board_info(const BoardInfo &info) { board_info_ = info; }

  // WIRE

  // Appends one received byte.
  void feed_byte(uint8_t byte, uint32_t now_ms) {
    receive_buffer_.push_back(byte);
    has_byte_ = true;
    last_byte_ms_ = now_ms;
  }

  // To call every few milliseconds: takes the link down once it timed out, ends the request in flight when its
  // answer is complete or late, then sends the next one once the line was silent.
  void loop(uint32_t now_ms) {
    now_ms_ = now_ms;
    // Before an answer is taken: a link that timed out during a request still goes down
    update_link_state(now_ms);
    if (is_in_flight_) {
      finish_in_flight_request(now_ms);
    }
    if (is_in_flight_) {
      return;
    }
    stray_byte_count += static_cast<uint32_t>(receive_buffer_.size());
    receive_buffer_.clear();
    expire_stale_blocks(now_ms);
    if (has_exchange_ && now_ms - last_exchange_ms_ < request_gap_ms) {
      return;
    }
    if (has_byte_ && now_ms - last_byte_ms_ < silent_interval_ms) {
      return;
    }
    if (is_after_failed_request_) {
      const uint32_t silent_ms = has_byte_ ? std::min(now_ms - last_byte_ms_, now_ms - last_exchange_ms_)
                                           : now_ms - last_exchange_ms_;
      if (silent_ms < late_answer_wait_ms) {
        return;
      }
      is_after_failed_request_ = false;
    }
    queue_board_info_when_due(now_ms);
    drop_expired_writes(now_ms);
    if (is_input_poll_next(now_ms)) {
      is_poll_after_no_answer_due_ = false;
      send(poll_request(input_block_index_), now_ms);
      return;
    }
    if (!urgent_.empty()) {
      Request next = std::move(urgent_.front());
      urgent_.pop_front();
      send(std::move(next), now_ms);
      return;
    }
    if (polls_.empty() && (!has_round_ || now_ms - round_started_ms_ >= poll_interval_ms)) {
      start_poll_round(now_ms);
    }
    if (!polls_.empty()) {
      Request next = std::move(polls_.front());
      polls_.pop_front();
      send(std::move(next), now_ms);
    }
  }

 private:
  struct Request {
    Frame frame;
    bool is_write = false;
    // Part of a write someone asked for: counts toward max_waiting_writes and ages from command_ms.
    bool is_command = false;
    uint32_t command_ms = 0;
    // The holding registers this request writes, or reads back for a write.
    uint16_t written_first = 0;
    uint16_t written_count = 0;
    // The next step of a write whose last request was answered: nothing goes between them.
    bool continues_command = false;
    // The read-back of a write someone asked for.
    bool is_read_back = false;
    // A write that goes before the input block's poll due after a request with no valid answer.
    bool skips_poll_after_no_answer = false;
    bool is_input_poll = false;
    // The bits a bit write sets in written_first, on its first read and its write; mask 0 for any other request.
    uint16_t bit_mask = 0;
    uint16_t bits = 0;
    // Set by drop_unsent_bit_writes while it was on the wire: it ends with on_dropped once its answer is in.
    bool is_dropped = false;
    // A request of a stop (`is_stop`), which never expires (see WRITES).
    bool is_stop = false;
    // A request of a start checked at its turn (see WRITES), and answering_start_count() when it was queued.
    bool is_start = false;
    uint32_t answering_starts_before = 0;
    std::function<void(AnswerStatus, const Frame &)> on_done;
    // Called instead of on_done when the request ends unsent.
    WriteHandler on_dropped;
  };

  struct BlockImage {
    std::vector<uint16_t> values;
    bool is_read = false;
    // When the request of the last good read went out.
    uint32_t read_ms = 0;
    // True from the first good read after the link came up until the link goes down: also while stale.
    bool is_read_since_link_up = false;
  };

  // The index of the first poll block that holds the register and has `read_flag` set; blocks_.size() for none.
  size_t find_block(RegisterKind kind, uint16_t address, bool BlockImage::*read_flag) const {
    for (size_t index = 0; index < blocks_.size(); index++) {
      const RegisterBlock &block = profile_.poll_blocks[index];
      const bool is_inside = block.kind == kind && address >= block.first_register &&
                             address < block.first_register + block.count;
      if (is_inside && blocks_[index].*read_flag) {
        return index;
      }
    }
    return blocks_.size();
  }

  // The register's value from the first poll block that holds it and has `read_flag` set.
  bool read_block_value(RegisterKind kind, uint16_t address, bool BlockImage::*read_flag, uint16_t &value) const {
    const size_t index = find_block(kind, address, read_flag);
    if (index == blocks_.size()) {
      return false;
    }
    value = blocks_[index].values[address - profile_.poll_blocks[index].first_register];
    return true;
  }

  static WriteResult to_write_result(AnswerStatus status) {
    return status == AnswerStatus::REFUSED ? WriteResult::REFUSED : WriteResult::NO_ANSWER;
  }

  static uint8_t read_function(RegisterKind kind) {
    return kind == RegisterKind::HOLDING_REGISTER ? functions::READ_HOLDING_REGISTERS
                                                  : functions::READ_INPUT_REGISTERS;
  }

  static bool writes_register(const Request &request, uint16_t address) {
    return request.written_count != 0 && address >= request.written_first &&
           address < request.written_first + request.written_count;
  }

  Request command_request(uint32_t now_ms, const WriteHandler &on_done, bool is_start = false) const {
    Request request;
    request.is_command = true;
    request.command_ms = now_ms;
    request.on_dropped = on_done;
    request.is_start = is_start;
    request.answering_starts_before = answering_start_count_;
    return request;
  }

  size_t waiting_write_count() const {
    size_t count = 0;
    for (const Request &request : urgent_) {
      count += request.is_command ? 1 : 0;
    }
    return count;
  }

  bool is_write_blocked() const { return !is_write_allowed || !is_write_allowed(); }

  bool accepts_write(uint32_t now_ms, const WriteHandler &on_done, bool is_stop = false) const {
    if (!on_done) {
      return false;
    }
    if (read_only) {
      on_done(WriteResult::READ_ONLY);
      return false;
    }
    if (!is_connected(now_ms)) {
      on_done(WriteResult::NOT_CONNECTED);
      return false;
    }
    if (is_write_blocked()) {
      on_done(WriteResult::BLOCKED);
      return false;
    }
    // A stop is still taken while the other writes fill the max_waiting_writes places they may take
    const size_t waiting_limit = is_stop ? 2 * max_waiting_writes : max_waiting_writes;
    if (waiting_write_count() >= waiting_limit) {
      on_done(WriteResult::BUSY);
      return false;
    }
    return true;
  }

  bool is_read_answered(AnswerStatus status, const Frame &answer, uint8_t function, uint16_t count,
                        std::vector<uint16_t> &values) const {
    return status == AnswerStatus::ANSWERED && parse_read_answer(answer, profile_.address, function, count, values);
  }

  // SENDING AND RECEIVING

  // True when the input block's poll goes before the next request. Never between the steps of one write.
  bool is_input_poll_next(uint32_t now_ms) const {
    const Request *next = urgent_.empty() ? nullptr : &urgent_.front();
    const bool is_command_step_next = next != nullptr && next->continues_command;
    if (!has_input_block_ || is_command_step_next) {
      return false;
    }
    // A late answer then lands in a request whose function and size no other request has
    const bool is_skipping_next = next != nullptr && next->skips_poll_after_no_answer;
    if (is_poll_after_no_answer_due_ && !is_skipping_next) {
      return true;
    }
    const bool is_command_next = next != nullptr && next->is_command;
    const bool is_polled_recently = has_polled_input_block_ && now_ms - input_poll_sent_ms_ <= input_block_max_age_ms;
    return is_command_next && !is_polled_recently;
  }

  // Ends unsent every write at the head of the queue that waited longer than command_max_age_ms, up to a stop.
  void drop_expired_writes(uint32_t now_ms) {
    while (!urgent_.empty() && urgent_.front().is_command && !urgent_.front().is_stop) {
      // Signed across the wrap: a write asked for after now_ms, by a handler this loop called, has not waited
      const int32_t waited_ms = static_cast<int32_t>(now_ms - urgent_.front().command_ms);
      if (waited_ms <= static_cast<int32_t>(command_max_age_ms)) {
        return;
      }
      Request expired = std::move(urgent_.front());
      urgent_.pop_front();
      if (expired.on_dropped) {
        expired.on_dropped(WriteResult::EXPIRED);
      }
    }
  }

  void send(Request request, uint32_t now_ms) {
    if (request.is_write && (read_only || is_write_blocked())) {
      if (request.on_dropped) {
        request.on_dropped(read_only ? WriteResult::READ_ONLY : WriteResult::BLOCKED);
      }
      return;
    }
    if (request.is_start) {
      // From the send of the last valid answer's request, as the gap; signed, as in is_connected
      const int32_t since_answer_ms = static_cast<int32_t>(now_ms - last_answered_sent_ms_);
      // So an answer within answer_timeout_ms comes before answer_gap_ms: a stove whose power was cut is silent longer
      const bool is_answering = since_answer_ms < static_cast<int32_t>(answer_gap_ms - answer_timeout_ms);
      if (!is_answering || answering_start_count_ != request.answering_starts_before) {
        request.on_dropped(is_answering ? WriteResult::JUST_ANSWERING : WriteResult::NOT_ANSWERING);
        return;
      }
    }
    if (request.is_input_poll) {
      has_polled_input_block_ = true;
      input_poll_sent_ms_ = now_ms;
    }
    in_flight_ = std::move(request);
    is_in_flight_ = true;
    sent_ms_ = now_ms;
    receive_buffer_.clear();
    request_count += 1;
    if (transmit) {
      transmit(in_flight_.frame);
    }
  }

  // The size of the answer to the request in flight once its first bytes say it, 0 while unknown.
  size_t expected_answer_size() const {
    if (receive_buffer_.size() >= 2 && (receive_buffer_[1] & EXCEPTION_FLAG) != 0) {
      return EXCEPTION_ANSWER_SIZE;
    }
    switch (in_flight_.frame[1]) {
      case functions::READ_HOLDING_REGISTERS:
      case functions::READ_INPUT_REGISTERS:
        return read_answer_size(receive_buffer_);
      case functions::WRITE_REGISTERS:
        return WRITE_ANSWER_SIZE;
      case functions::LIMITS:
        return limits_answer_size(receive_buffer_);
      case functions::CLEAR_ALARM:
        return CLEAR_ALARM_ANSWER_SIZE;
      default:
        return 0;
    }
  }

  void finish_in_flight_request(uint32_t now_ms) {
    const size_t expected_size = expected_answer_size();
    const bool has_size_field = in_flight_.frame[1] != functions::COMMAND;
    const bool is_late = now_ms - sent_ms_ >= answer_timeout_ms;
    const bool is_complete_by_size = expected_size != 0 && receive_buffer_.size() >= expected_size;
    // A loop that stalled feeds the bytes and checks the time at once: late then also ends a whole answer.
    const bool is_line_silent = now_ms - last_byte_ms_ >= frame_gap_ms || is_late;
    const bool is_complete_by_gap =
        !has_size_field && expected_size == 0 && has_valid_crc(receive_buffer_) && is_line_silent;
    if (!is_complete_by_size && !is_complete_by_gap && !is_late) {
      return;
    }
    Frame answer = receive_buffer_;
    if (is_complete_by_size) {
      answer.resize(expected_size);
    }
    const bool is_valid = (is_complete_by_size || is_complete_by_gap) && has_valid_crc(answer) &&
                          answer[0] == profile_.address &&
                          (answer[1] & ~EXCEPTION_FLAG) == in_flight_.frame[1];
    AnswerStatus status = AnswerStatus::NO_ANSWER;
    if (is_valid) {
      status = is_exception_answer(answer) ? AnswerStatus::REFUSED : AnswerStatus::ANSWERED;
      if (status == AnswerStatus::REFUSED) {
        last_exception_code_ = exception_code(answer);
      }
      // From the send of the last valid answer's request, so a late loop hides no part of a gap; signed, as in
      // is_connected
      const int32_t since_answer_ms = static_cast<int32_t>(now_ms - last_answered_sent_ms_);
      if (!has_answer_ || since_answer_ms >= static_cast<int32_t>(answer_gap_ms)) {
        answering_start_count_ += 1;
        answering_start_ms_ = now_ms;
      }
      has_answer_ = true;
      last_answer_ms_ = now_ms;
      last_answered_sent_ms_ = sent_ms_;
    } else {
      failed_request_count += 1;
    }
    Request finished = std::move(in_flight_);
    is_in_flight_ = false;
    is_after_failed_request_ = !is_valid;
    const bool can_late_answer_pass_for_another = !is_valid && !finished.is_input_poll;
    if (can_late_answer_pass_for_another) {
      is_poll_after_no_answer_due_ = true;
    }
    has_exchange_ = true;
    last_exchange_ms_ = now_ms;
    receive_buffer_.clear();
    update_link_state(now_ms);
    if (on_exchange) {
      on_exchange(finished.frame, status, answer);
    }
    if (finished.is_dropped) {
      finished.on_dropped(WriteResult::DROPPED);
    } else if (finished.on_done) {
      finished.on_done(status, answer);
    }
  }

  // LINK STATE

  // When the link changes: at link-up asks the stove's limits and makes the board info due; at link-down counts
  // the loss, forgets every value, limit and chrono program read, ends the poll round and drops the writes and
  // requests of urgent_ (each on_dropped gets NOT_CONNECTED).
  void update_link_state(uint32_t now_ms) {
    const bool is_connected_now = is_connected(now_ms);
    if (is_connected_now == was_connected_) {
      return;
    }
    was_connected_ = is_connected_now;
    data_version_ += 1;
    if (is_connected_now) {
      for (size_t index = 0; index < profile_.limit_block_count; index++) {
        urgent_.push_back(limits_request(index));
      }
      is_board_info_due_ = true;
      return;
    }
    link_loss_count_ += 1;
    has_answer_ = false;
    has_chrono_ = false;
    is_stove_clock_read_due_ = false;
    for (BlockImage &block : blocks_) {
      block.is_read = false;
      block.is_read_since_link_up = false;
    }
    // Asked again at link-up: the stove on the wire may not be the one that gave them
    for (std::vector<RegisterLimits> &limits : limits_) {
      limits.clear();
    }
    polls_.clear();
    std::deque<Request> dropped;
    dropped.swap(urgent_);
    for (Request &request : dropped) {
      if (request.on_dropped) {
        request.on_dropped(WriteResult::NOT_CONNECTED);
      }
    }
  }

  // POLLING

  void start_poll_round(uint32_t now_ms) {
    has_round_ = true;
    round_started_ms_ = now_ms;
    // The link-up request of a block can be lost: ask again for one block a round, in turn, until each is given
    for (size_t tried = 0; is_connected(now_ms) && tried < limits_.size(); tried++) {
      const size_t index = (next_limits_index_ + tried) % limits_.size();
      if (limits_[index].empty()) {
        polls_.push_back(limits_request(index));
        next_limits_index_ = (index + 1) % limits_.size();
        break;
      }
    }
    queue_polls(RegisterKind::HOLDING_REGISTER);
    if (profile_.polls_chrono) {
      // Read only to pace like a Ceza Wi-Fi board; the answer is not stored.
      Request state;
      state.frame = build_read_chrono_state_request(profile_.address);
      polls_.push_back(std::move(state));
      Request programs = chrono_read_request();
      programs.on_done = [this](AnswerStatus status, const Frame &answer) { store_chrono(status, answer); };
      polls_.push_back(std::move(programs));
    }
    queue_polls(RegisterKind::INPUT_REGISTER);
  }

  void queue_polls(RegisterKind kind) {
    for (size_t index = 0; index < profile_.poll_block_count; index++) {
      if (profile_.poll_blocks[index].kind == kind) {
        polls_.push_back(poll_request(index));
      }
    }
  }

  Request poll_request(size_t index) {
    const RegisterBlock &block = profile_.poll_blocks[index];
    Request request;
    request.frame = build_read_request(profile_.address, read_function(block.kind), block.first_register, block.count);
    request.is_input_poll = has_input_block_ && index == input_block_index_;
    request.on_done = [this, index](AnswerStatus status, const Frame &answer) {
      const RegisterBlock &polled = profile_.poll_blocks[index];
      std::vector<uint16_t> values;
      if (!is_read_answered(status, answer, read_function(polled.kind), polled.count, values)) {
        return;
      }
      BlockImage &image = blocks_[index];
      image.read_ms = sent_ms_;
      image.is_read_since_link_up = true;
      if (!image.is_read || image.values != values) {
        image.values = std::move(values);
        image.is_read = true;
        data_version_ += 1;
      }
      report_stove_clock_when_due(polled, image.values);
    };
    return request;
  }

  // Marks unread every block, and the chrono programs, whose last good read is older than stale_block_ms.
  void expire_stale_blocks(uint32_t now_ms) {
    for (BlockImage &block : blocks_) {
      if (block.is_read && now_ms - block.read_ms >= stale_block_ms) {
        block.is_read = false;
        data_version_ += 1;
      }
    }
    if (has_chrono_ && now_ms - chrono_read_ms_ >= stale_block_ms) {
      has_chrono_ = false;
      data_version_ += 1;
    }
  }

  Request limits_request(size_t index) {
    const RegisterBlock &block = profile_.limit_blocks[index];
    Request request;
    request.frame = build_limits_request(profile_.address, block.first_register, block.count);
    request.on_done = [this, index](AnswerStatus status, const Frame &answer) {
      std::vector<RegisterLimits> limits;
      const bool is_parsed = status == AnswerStatus::ANSWERED &&
                             parse_limits_answer(answer, profile_.address, profile_.limit_blocks[index].count, limits);
      if (is_parsed) {
        limits_[index] = std::move(limits);
        data_version_ += 1;
      }
    };
    return request;
  }

  Request chrono_read_request() {
    Request request;
    request.frame = build_read_chrono_request(profile_.address);
    return request;
  }

  bool store_chrono(AnswerStatus status, const Frame &answer) {
    ChronoPrograms programs;
    if (status != AnswerStatus::ANSWERED || !parse_chrono_answer(answer, profile_.address, programs)) {
      return false;
    }
    chrono_read_ms_ = sent_ms_;
    if (!has_chrono_ || !(programs == chrono_)) {
      chrono_ = programs;
      has_chrono_ = true;
      data_version_ += 1;
    }
    return true;
  }

  void store_register(RegisterKind kind, uint16_t address, uint16_t value) {
    for (size_t index = 0; index < blocks_.size(); index++) {
      const RegisterBlock &block = profile_.poll_blocks[index];
      const bool is_inside = block.kind == kind && address >= block.first_register &&
                             address < block.first_register + block.count;
      if (!is_inside || !blocks_[index].is_read) {
        continue;
      }
      uint16_t &stored = blocks_[index].values[address - block.first_register];
      if (stored != value) {
        stored = value;
        data_version_ += 1;
      }
    }
  }

  // REGISTER WRITES

  // Queues the write and its read-back. `is_next` puts it ahead of the writes already waiting, as the next step
  // of a bit write; `bit_mask` and `bits` are that bit write's, 0 for a write of whole registers. `is_stop`,
  // `is_start`: the write is of a stop, of a start (see WRITES).
  void queue_register_write(uint16_t first_register, const std::vector<uint16_t> &values, WriteHandler on_done,
                            uint32_t command_ms, bool is_next, uint16_t bit_mask, uint16_t bits, bool is_stop,
                            bool is_start) {
    const uint16_t count = static_cast<uint16_t>(values.size());
    Request request = command_request(command_ms, on_done, is_start);
    request.frame = build_write_request(profile_.address, first_register, values);
    request.is_write = true;
    request.is_stop = is_stop;
    request.written_first = first_register;
    request.written_count = count;
    request.continues_command = is_next;
    request.bit_mask = bit_mask;
    request.bits = bits;
    request.on_done = [this, first_register, values, count, on_done](AnswerStatus status, const Frame &answer) {
      if (status != AnswerStatus::ANSWERED || !is_write_answer(answer, profile_.address, first_register, count)) {
        on_done(to_write_result(status));
        return;
      }
      Request read_back;
      read_back.frame = build_read_request(profile_.address, functions::READ_HOLDING_REGISTERS, first_register, count);
      read_back.written_first = first_register;
      read_back.written_count = count;
      read_back.continues_command = true;
      read_back.is_read_back = true;
      read_back.on_dropped = [on_done](WriteResult) { on_done(WriteResult::NOT_READ_BACK); };
      read_back.on_done = [this, first_register, values, count, on_done](AnswerStatus read_status,
                                                                         const Frame &read_answer) {
        std::vector<uint16_t> kept;
        if (!is_read_answered(read_status, read_answer, functions::READ_HOLDING_REGISTERS, count, kept)) {
          on_done(WriteResult::NOT_READ_BACK);
          return;
        }
        for (size_t index = 0; index < kept.size(); index++) {
          store_register(RegisterKind::HOLDING_REGISTER, static_cast<uint16_t>(first_register + index), kept[index]);
        }
        on_done(kept == values ? WriteResult::CONFIRMED : WriteResult::NOT_KEPT);
      };
      urgent_.push_front(std::move(read_back));
    };
    if (is_next) {
      urgent_.push_front(std::move(request));
    } else {
      urgent_.push_back(std::move(request));
    }
  }

  // BOARD INFO

  // Queues the board info in the order a Ceza Wi-Fi board sends it: IP address, Wi-Fi name, signal, clock,
  // state. Waits for Wi-Fi; leaves the clock out while the board has no time, and sends it alone once it has one.
  void queue_board_info_when_due(uint32_t now_ms) {
    const bool is_interval_over = has_sent_board_info_ && now_ms - board_info_sent_ms_ >= board_info_interval_ms;
    if (is_interval_over) {
      is_board_info_due_ = true;
    }
    const bool is_clock_due = is_clock_left_out_ && board_info_.local_time != 0;
    // is_write_blocked() last: it costs the most
    const bool can_send = sends_board_info && !read_only && is_connected(now_ms) && board_info_.is_wifi_connected &&
                          (is_board_info_due_ || is_clock_due) && !is_write_blocked();
    if (!can_send) {
      return;
    }
    if (!is_board_info_due_) {
      is_clock_left_out_ = false;
      queue_set_clock();
      return;
    }
    is_board_info_due_ = false;
    has_sent_board_info_ = true;
    board_info_sent_ms_ = now_ms;
    const BoardInfoRegisters &registers = profile_.board_info;
    const std::array<uint8_t, 4> &ip_address = board_info_.ip_address;
    // Written in order, high byte first.
    queue_plain_write(build_write_request(profile_.address, registers.ip_address_register,
                                          {static_cast<uint16_t>(ip_address[0] << 8 | ip_address[1]),
                                           static_cast<uint16_t>(ip_address[2] << 8 | ip_address[3])}));
    std::vector<uint16_t> ssid_registers(registers.ssid_register_count, 0);
    for (size_t index = 0; index < board_info_.ssid.size() && index / 2 < ssid_registers.size(); index++) {
      const uint16_t character = static_cast<uint8_t>(board_info_.ssid[index]);
      ssid_registers[index / 2] |= index % 2 == 0 ? character << 8 : character;
    }
    queue_plain_write(build_write_request(profile_.address, registers.ssid_register, ssid_registers));
    queue_plain_write(build_write_request(profile_.address, registers.signal_register,
                                          {static_cast<uint16_t>(board_info_.signal_dbm)}));
    is_clock_left_out_ = board_info_.local_time == 0;
    if (!is_clock_left_out_) {
      queue_set_clock();
    }
    queue_plain_write(build_write_request(profile_.address, registers.state_register, {registers.state_value}));
  }

  // Queues the clock write of the board info's local_time; on_clock_result reports how it ends.
  void queue_set_clock() {
    const uint32_t local_time = board_info_.local_time;
    Request clock;
    clock.frame = build_set_clock_request(profile_.address, local_time);
    clock.is_write = true;
    clock.on_done = [this, local_time](AnswerStatus status, const Frame &answer) {
      is_clock_confirmed = status == AnswerStatus::ANSWERED && is_set_clock_answer(answer, profile_.address);
      // The register line follows only the last clock write, and only when the stove confirmed it
      is_stove_clock_read_due_ = is_clock_confirmed;
      if (is_clock_confirmed) {
        report_clock(true, local_time, "");
      } else if (status == AnswerStatus::ANSWERED) {
        report_clock(false, local_time, "wrong answer " + to_hex_text(answer));
      } else if (status == AnswerStatus::REFUSED) {
        report_clock(false, local_time, "refused (exception " + std::to_string(last_exception_code_) + ")");
      } else {
        report_clock(false, local_time, "no answer");
      }
    };
    clock.on_dropped = [this, local_time](WriteResult) {
      is_stove_clock_read_due_ = false;
      report_clock(false, local_time, "not sent");
    };
    urgent_.push_back(std::move(clock));
  }

  void report_clock(bool is_confirmed, uint32_t local_time, const std::string &why) {
    if (!on_clock_result) {
      return;
    }
    // local_time as "YYYY-MM-DD hh:mm:ss"
    const std::time_t time = local_time;
    std::tm parts{};
    gmtime_r(&time, &parts);
    char time_text[20];
    std::strftime(time_text, sizeof(time_text), "%Y-%m-%d %H:%M:%S", &parts);
    const std::string write = std::string("clock write ") + time_text;
    on_clock_result(is_confirmed, is_confirmed ? write + " confirmed" : write + " not confirmed: " + why);
  }

  // After a clock write the stove confirmed, while the link stayed up: reports the stove clock registers from the
  // first read of `block` that holds them all.
  void report_stove_clock_when_due(const RegisterBlock &block, const std::vector<uint16_t> &values) {
    const RegisterBlock &clock = profile_.stove_clock_registers;
    const bool holds_clock = clock.count != 0 && clock.kind == block.kind &&
                             clock.first_register >= block.first_register &&
                             clock.first_register + clock.count <= block.first_register + block.count;
    if (!is_stove_clock_read_due_ || !holds_clock) {
      return;
    }
    is_stove_clock_read_due_ = false;
    if (!on_stove_clock_read) {
      return;
    }
    std::string text = clock.kind == RegisterKind::INPUT_REGISTER ? "input" : "holding";
    text += " registers polled after the clock write:";
    for (uint16_t offset = 0; offset < clock.count; offset++) {
      const unsigned address = clock.first_register + offset;
      const unsigned value = values[address - block.first_register];
      char item[48];
      std::snprintf(item, sizeof(item), "%s 0x%04X=%u (0x%04X)", offset == 0 ? "" : ",", address, value, value);
      text += item;
    }
    if (profile_.stove_clock_note != nullptr) {
      text += "; ";
      text += profile_.stove_clock_note;
    }
    on_stove_clock_read(text);
  }

  // The bytes of a frame as "01 43 80 11".
  static std::string to_hex_text(const Frame &frame) {
    std::string text;
    char byte_text[8];
    for (size_t index = 0; index < frame.size(); index++) {
      std::snprintf(byte_text, sizeof(byte_text), index == 0 ? "%02X" : " %02X", static_cast<unsigned>(frame[index]));
      text += byte_text;
    }
    return text;
  }

  // A write nobody waits for.
  void queue_plain_write(Frame frame) {
    Request request;
    request.frame = std::move(frame);
    request.is_write = true;
    urgent_.push_back(std::move(request));
  }

  const BusProfile &profile_;
  std::vector<BlockImage> blocks_;
  std::vector<std::vector<RegisterLimits>> limits_;
  ChronoPrograms chrono_;
  bool has_chrono_ = false;
  uint32_t chrono_read_ms_ = 0;
  uint32_t data_version_ = 0;
  uint8_t last_exception_code_ = 0;
  bool is_after_failed_request_ = false;
  uint32_t now_ms_ = 0;

  bool has_input_block_ = false;
  size_t input_block_index_ = 0;
  // True from a request with no valid answer, other than the input block's poll, until that poll goes
  bool is_poll_after_no_answer_due_ = false;
  bool has_polled_input_block_ = false;
  uint32_t input_poll_sent_ms_ = 0;
  // The limit block a poll round asks for first when it is missing
  size_t next_limits_index_ = 0;

  // Writes, their read-backs and the limits requests: sent before the poll round goes on.
  std::deque<Request> urgent_;
  // What is left of the current poll round.
  std::deque<Request> polls_;
  Request in_flight_;
  bool is_in_flight_ = false;
  // When the request in flight, or the one whose handler runs, went out.
  uint32_t sent_ms_ = 0;
  Frame receive_buffer_;
  bool has_byte_ = false;
  uint32_t last_byte_ms_ = 0;
  bool has_exchange_ = false;
  uint32_t last_exchange_ms_ = 0;
  bool has_round_ = false;
  uint32_t round_started_ms_ = 0;

  bool has_answer_ = false;
  uint32_t last_answer_ms_ = 0;
  // When the request of the last valid answer went out: the stove answered after it, however late the loop took it.
  uint32_t last_answered_sent_ms_ = 0;
  bool was_connected_ = false;
  uint32_t link_loss_count_ = 0;
  uint32_t answering_start_count_ = 0;
  uint32_t answering_start_ms_ = 0;

  BoardInfo board_info_;
  bool is_board_info_due_ = false;
  bool has_sent_board_info_ = false;
  uint32_t board_info_sent_ms_ = 0;
  // True when the last board info went without the clock.
  bool is_clock_left_out_ = false;
  // True from a confirmed clock write until the stove clock registers are reported, the next clock write ends
  // unconfirmed or the link goes down.
  bool is_stove_clock_read_due_ = false;
};

}  // namespace ceza_modbus
