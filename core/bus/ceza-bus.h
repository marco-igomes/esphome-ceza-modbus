// The Modbus master of a Ceza stove controller: one request at a time, paced like a Ceza Wi-Fi board. It polls
// the controller's register blocks into a register image, reads the limits of its settings, writes settings
// and reads each one back, and sends the values a Ceza Wi-Fi board sends about itself (network and clock).
// Platform-independent C++ with injected timestamps and a transmit callback, so it also builds and runs on a
// host; ceza-bus-esphome.h binds it to an ESPHome UART.
//
// Which registers to poll, and where the board's own values go, comes from a BusProfile: one per controller
// family, defined beside its register table.
//
// Order of work: a write, its read-back or a limits request first, then the requests of the current poll
// round. A new round starts every poll_interval_ms. When the link comes up the limits are read and the board's
// values sent.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "ceza-functions.h"
#include "modbus-rtu.h"

namespace ceza_modbus {

enum class RegisterKind : uint8_t {
  HOLDING,  // settings: read with function 0x03, written with 0x10
  INPUT,    // readings: read with function 0x04
};

// A run of registers read by one request.
struct RegisterBlock {
  RegisterKind kind;
  uint16_t first_register;
  uint16_t count;
};

// The holding registers a Ceza Wi-Fi board writes about itself.
struct BoardInfoRegisters {
  uint16_t state_register;
  uint16_t state_value;  // as a linked Ceza Wi-Fi board writes it; its meaning is not known
  uint16_t signal_register;  // Wi-Fi signal, dBm
  uint16_t ip_address_register;  // two registers, the four numbers in order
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
  // Also read the chrono state byte and the chrono programs in every round, as a Ceza Wi-Fi board does:
  // after the holding registers and before the input registers.
  bool polls_chrono;
};

// The profile in use. Defined by the table file the device includes, from tables/.
inline const BusProfile &bus_profile();

// The board's own values, sent to the stove as a Ceza Wi-Fi board sends them.
struct BoardInfo {
  bool is_wifi_connected = false;
  std::array<uint8_t, 4> ip_address = {0, 0, 0, 0};
  std::string ssid;
  int16_t signal_dbm = 0;
  // Unix timestamp shifted to local time; 0 while the clock is not set.
  uint32_t local_time = 0;
};

enum class AnswerStatus {
  ANSWERED,
  REFUSED,    // an exception answer
  NO_ANSWER,  // nothing, or an invalid frame, within answer_timeout_ms
};

// How a write ended.
enum class WriteResult {
  CONFIRMED,      // written, and the read-back shows it
  ALREADY_SET,    // not written: the register already held it
  NOT_KEPT,       // written, but the read-back shows another value
  REFUSED,        // the stove refused it
  NO_ANSWER,      // sent, no valid answer
  NOT_CONNECTED,  // not sent: the link is down
  READ_ONLY,      // not sent: the master is set to read only
};

using WriteHandler = std::function<void(WriteResult)>;

class Bus {
 public:
  // Sends a frame on the wire. Set before the first loop().
  std::function<void(const Frame &)> transmit;
  // Called after every exchange, for logging: the request, how it ended and the answer.
  std::function<void(const Frame &request, AnswerStatus status, const Frame &answer)> on_exchange;

  // When true no write, command or board value is ever sent: the master only reads.
  bool read_only = false;
  // When false the board's own values and the clock are not sent.
  bool sends_board_info = true;

  // A valid answer must be complete this long after the request.
  uint32_t answer_timeout_ms = 500;
  // The pause between an answer and the next request.
  uint32_t request_gap_ms = 20;
  // A 0x43 answer has no size field: it is complete when its checksum fits and no byte came for this long.
  uint32_t frame_gap_ms = 10;
  // A poll round starts this often. A Ceza Wi-Fi board runs one round after the other, about 0.85 s each.
  uint32_t poll_interval_ms = 1000;
  // The link is down after this long without a valid answer.
  uint32_t connection_timeout_ms = 10000;
  // The board's values are sent when the link comes up and again this often.
  uint32_t board_info_interval_ms = 15 * 60 * 1000;

  // Counters since boot.
  uint32_t request_count = 0;
  uint32_t failed_request_count = 0;

  explicit Bus(const BusProfile &profile) : profile_(profile) {
    blocks_.resize(profile_.poll_block_count);
    limits_.resize(profile_.limit_block_count);
  }

  const BusProfile &profile() const { return profile_; }

  // LINK

  // True while the stove answers.
  bool is_connected(uint32_t now_ms) const {
    return has_answer_ && now_ms - last_answer_ms_ < connection_timeout_ms;
  }

  // True once every poll block was read since the link came up.
  bool is_ready() const {
    for (const BlockImage &block : blocks_) {
      if (!block.is_read) {
        return false;
      }
    }
    return true;
  }

  // Goes up each time a polled value, a limit, a chrono program or the link state changes.
  uint32_t data_version() const { return data_version_; }

  // REGISTER IMAGE

  // The last value read from a register. False when no poll block holds it or it was not read yet.
  bool read_register(RegisterKind kind, uint16_t address, uint16_t &value) const {
    for (size_t index = 0; index < blocks_.size(); index++) {
      const RegisterBlock &block = profile_.poll_blocks[index];
      const bool is_inside = block.kind == kind && address >= block.first_register &&
                             address < block.first_register + block.count;
      if (is_inside && blocks_[index].is_read) {
        value = blocks_[index].values[address - block.first_register];
        return true;
      }
    }
    return false;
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

  // The six chrono programs. False until they were read.
  bool read_chrono_programs(ChronoPrograms &programs) const {
    if (!has_chrono_) {
      return false;
    }
    programs = chrono_;
    return true;
  }

  // WRITES
  // Each calls `on_done` once, at once when the write is not sent.

  // Writes whole holding registers from `first_register`, then reads them back.
  void write_registers(uint16_t first_register, const std::vector<uint16_t> &values, uint32_t now_ms,
                       WriteHandler on_done) {
    if (!accepts_write(now_ms, on_done)) {
      return;
    }
    queue_register_write(first_register, values, std::move(on_done), false);
  }

  // Changes the bits of `mask` in one holding register to those of `bits`: reads the register, writes it with
  // the new bits and reads it back. The other bits keep what the stove holds at that moment.
  void write_register_bits(uint16_t address, uint16_t mask, uint16_t bits, uint32_t now_ms, WriteHandler on_done) {
    if (!accepts_write(now_ms, on_done)) {
      return;
    }
    Request request;
    request.frame = build_read_request(profile_.address, functions::READ_HOLDING_REGISTERS, address, 1);
    request.on_done = [this, address, mask, bits, on_done](AnswerStatus status, const Frame &answer) {
      std::vector<uint16_t> current;
      if (!is_read_answered(status, answer, functions::READ_HOLDING_REGISTERS, 1, current)) {
        on_done(to_write_result(status));
        return;
      }
      store_register(RegisterKind::HOLDING, address, current[0]);
      const uint16_t wanted = static_cast<uint16_t>((current[0] & ~mask) | (bits & mask));
      if (wanted == current[0]) {
        on_done(WriteResult::ALREADY_SET);
        return;
      }
      queue_register_write(address, {wanted}, on_done, true);
    };
    urgent_.push_back(std::move(request));
  }

  // Clears the stove's alarm. CONFIRMED when the stove echoes the request.
  void clear_alarm(uint32_t now_ms, WriteHandler on_done) {
    if (!accepts_write(now_ms, on_done)) {
      return;
    }
    Request request;
    request.frame = build_clear_alarm_request(profile_.address);
    request.is_write = true;
    request.on_done = [this, on_done](AnswerStatus status, const Frame &answer) {
      const bool is_echoed = status == AnswerStatus::ANSWERED && is_clear_alarm_answer(answer, profile_.address);
      on_done(is_echoed ? WriteResult::CONFIRMED : to_write_result(status));
    };
    urgent_.push_back(std::move(request));
  }

  // Starts or stops a motor run: `group` is command_groups::PELLET_LOADING or FUMES_EXTRACTOR. CONFIRMED when
  // the stove answers, with any 0x43 answer: it answers "pellet loading off" with the short one.
  void run_motor(uint8_t group, bool is_on, uint32_t now_ms, WriteHandler on_done) {
    if (!accepts_write(now_ms, on_done)) {
      return;
    }
    Request request;
    request.frame = build_motor_request(profile_.address, group, is_on);
    request.is_write = true;
    request.on_done = [this, on_done](AnswerStatus status, const Frame &answer) {
      const bool is_answered = status == AnswerStatus::ANSWERED && is_command_answer(answer, profile_.address);
      on_done(is_answered ? WriteResult::CONFIRMED : to_write_result(status));
    };
    urgent_.push_back(std::move(request));
  }

  // Writes one chrono program, then reads all six back.
  void write_chrono_program(const ChronoProgram &program, uint32_t now_ms, WriteHandler on_done) {
    if (!accepts_write(now_ms, on_done)) {
      return;
    }
    Request request;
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
      read_back.on_done = [this, program, on_done](AnswerStatus read_status, const Frame &read_answer) {
        if (!store_chrono(read_status, read_answer)) {
          on_done(to_write_result(read_status));
          return;
        }
        const bool is_kept = program.index < CHRONO_PROGRAM_COUNT && chrono_[program.index] == program;
        on_done(is_kept ? WriteResult::CONFIRMED : WriteResult::NOT_KEPT);
      };
      urgent_.push_front(std::move(read_back));
    };
    urgent_.push_back(std::move(request));
  }

  // BOARD VALUES

  // Gives the board's current network values and clock. They are sent when next due.
  void set_board_info(const BoardInfo &info) { board_info_ = info; }

  // WIRE

  // Appends one received byte.
  void feed_byte(uint8_t byte, uint32_t now_ms) {
    receive_buffer_.push_back(byte);
    last_byte_ms_ = now_ms;
  }

  // To call every few milliseconds: ends the request in flight when its answer is complete or late, then sends
  // the next one.
  void loop(uint32_t now_ms) {
    if (is_in_flight_) {
      finish_in_flight_request(now_ms);
    }
    if (is_in_flight_) {
      return;
    }
    receive_buffer_.clear();
    update_link_state(now_ms);
    if (has_exchange_ && now_ms - last_exchange_ms_ < request_gap_ms) {
      return;
    }
    queue_board_info_when_due(now_ms);
    if (!urgent_.empty()) {
      send(std::move(urgent_.front()), now_ms);
      urgent_.pop_front();
      return;
    }
    if (polls_.empty() && (!has_round_ || now_ms - round_started_ms_ >= poll_interval_ms)) {
      start_poll_round(now_ms);
    }
    if (!polls_.empty()) {
      send(std::move(polls_.front()), now_ms);
      polls_.pop_front();
    }
  }

 private:
  struct Request {
    Frame frame;
    bool is_write = false;
    std::function<void(AnswerStatus, const Frame &)> on_done;
  };

  struct BlockImage {
    std::vector<uint16_t> values;
    bool is_read = false;
  };

  static WriteResult to_write_result(AnswerStatus status) {
    return status == AnswerStatus::REFUSED ? WriteResult::REFUSED : WriteResult::NO_ANSWER;
  }

  static uint8_t read_function(RegisterKind kind) {
    return kind == RegisterKind::HOLDING ? functions::READ_HOLDING_REGISTERS : functions::READ_INPUT_REGISTERS;
  }

  bool accepts_write(uint32_t now_ms, const WriteHandler &on_done) const {
    if (read_only) {
      on_done(WriteResult::READ_ONLY);
      return false;
    }
    if (!is_connected(now_ms)) {
      on_done(WriteResult::NOT_CONNECTED);
      return false;
    }
    return true;
  }

  bool is_read_answered(AnswerStatus status, const Frame &answer, uint8_t function, uint16_t count,
                        std::vector<uint16_t> &values) const {
    return status == AnswerStatus::ANSWERED && parse_read_answer(answer, profile_.address, function, count, values);
  }

  // SENDING AND RECEIVING

  void send(Request request, uint32_t now_ms) {
    if (read_only && request.is_write) {
      if (request.on_done) {
        request.on_done(AnswerStatus::NO_ANSWER, {});
      }
      return;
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
      return 5;
    }
    switch (in_flight_.frame[1]) {
      case functions::READ_HOLDING_REGISTERS:
      case functions::READ_INPUT_REGISTERS:
        return receive_buffer_.size() >= 3 ? 5 + static_cast<size_t>(receive_buffer_[2]) : 0;
      case functions::WRITE_REGISTERS:
        return 8;
      case functions::LIMITS:
        return limits_answer_size(receive_buffer_);
      case functions::CLEAR_ALARM:
        return 4;
      default:
        return 0;
    }
  }

  void finish_in_flight_request(uint32_t now_ms) {
    const size_t expected_size = expected_answer_size();
    const bool has_size_field = in_flight_.frame[1] != functions::COMMAND;
    const bool is_complete_by_size = expected_size != 0 && receive_buffer_.size() >= expected_size;
    const bool is_complete_by_gap = !has_size_field && expected_size == 0 && has_valid_crc(receive_buffer_) &&
                                    now_ms - last_byte_ms_ >= frame_gap_ms;
    const bool is_late = now_ms - sent_ms_ >= answer_timeout_ms;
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
      has_answer_ = true;
      last_answer_ms_ = now_ms;
    } else {
      failed_request_count += 1;
    }
    Request finished = std::move(in_flight_);
    is_in_flight_ = false;
    has_exchange_ = true;
    last_exchange_ms_ = now_ms;
    receive_buffer_.clear();
    update_link_state(now_ms);
    if (on_exchange) {
      on_exchange(finished.frame, status, answer);
    }
    if (finished.on_done) {
      finished.on_done(status, answer);
    }
  }

  // LINK STATE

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
    } else {
      for (BlockImage &block : blocks_) {
        block.is_read = false;
      }
    }
  }

  // POLLING

  void start_poll_round(uint32_t now_ms) {
    has_round_ = true;
    round_started_ms_ = now_ms;
    queue_polls(RegisterKind::HOLDING);
    if (profile_.polls_chrono) {
      Request state;
      state.frame = build_read_chrono_state_request(profile_.address);
      polls_.push_back(std::move(state));
      Request programs = chrono_read_request();
      programs.on_done = [this](AnswerStatus status, const Frame &answer) { store_chrono(status, answer); };
      polls_.push_back(std::move(programs));
    }
    queue_polls(RegisterKind::INPUT);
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
    request.on_done = [this, index](AnswerStatus status, const Frame &answer) {
      const RegisterBlock &polled = profile_.poll_blocks[index];
      std::vector<uint16_t> values;
      if (!is_read_answered(status, answer, read_function(polled.kind), polled.count, values)) {
        return;
      }
      BlockImage &image = blocks_[index];
      if (!image.is_read || image.values != values) {
        image.values = std::move(values);
        image.is_read = true;
        data_version_ += 1;
      }
    };
    return request;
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

  // Queues the write and its read-back. `is_next` puts it ahead of the writes already waiting.
  void queue_register_write(uint16_t first_register, const std::vector<uint16_t> &values, WriteHandler on_done,
                            bool is_next) {
    Request request;
    request.frame = build_write_request(profile_.address, first_register, values);
    request.is_write = true;
    request.on_done = [this, first_register, values, on_done](AnswerStatus status, const Frame &answer) {
      const uint16_t count = static_cast<uint16_t>(values.size());
      if (status != AnswerStatus::ANSWERED || !is_write_answer(answer, profile_.address, first_register, count)) {
        on_done(to_write_result(status));
        return;
      }
      Request read_back;
      read_back.frame = build_read_request(profile_.address, functions::READ_HOLDING_REGISTERS, first_register, count);
      read_back.on_done = [this, first_register, values, on_done](AnswerStatus read_status,
                                                                  const Frame &read_answer) {
        std::vector<uint16_t> kept;
        const uint16_t read_count = static_cast<uint16_t>(values.size());
        if (!is_read_answered(read_status, read_answer, functions::READ_HOLDING_REGISTERS, read_count, kept)) {
          on_done(to_write_result(read_status));
          return;
        }
        for (size_t index = 0; index < kept.size(); index++) {
          store_register(RegisterKind::HOLDING, static_cast<uint16_t>(first_register + index), kept[index]);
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

  // BOARD VALUES

  // Queues the board's values in the order a Ceza Wi-Fi board sends them: IP address, Wi-Fi name, signal,
  // clock, state. Waits for Wi-Fi; leaves the clock out while it is not set.
  void queue_board_info_when_due(uint32_t now_ms) {
    const bool is_interval_over = has_sent_board_info_ && now_ms - board_info_sent_ms_ >= board_info_interval_ms;
    if (is_interval_over) {
      is_board_info_due_ = true;
    }
    const bool can_send = sends_board_info && !read_only && is_connected(now_ms) && board_info_.is_wifi_connected;
    if (!is_board_info_due_ || !can_send) {
      return;
    }
    is_board_info_due_ = false;
    has_sent_board_info_ = true;
    board_info_sent_ms_ = now_ms;
    const BoardInfoRegisters &registers = profile_.board_info;
    const std::array<uint8_t, 4> &ip = board_info_.ip_address;
    queue_plain_write(build_write_request(profile_.address, registers.ip_address_register,
                                          {static_cast<uint16_t>(ip[0] << 8 | ip[1]),
                                           static_cast<uint16_t>(ip[2] << 8 | ip[3])}));
    std::vector<uint16_t> ssid_registers(registers.ssid_register_count, 0);
    for (size_t index = 0; index < board_info_.ssid.size() && index / 2 < ssid_registers.size(); index++) {
      const uint16_t character = static_cast<uint8_t>(board_info_.ssid[index]);
      ssid_registers[index / 2] |= index % 2 == 0 ? character << 8 : character;
    }
    queue_plain_write(build_write_request(profile_.address, registers.ssid_register, ssid_registers));
    queue_plain_write(build_write_request(profile_.address, registers.signal_register,
                                          {static_cast<uint16_t>(board_info_.signal_dbm)}));
    if (board_info_.local_time != 0) {
      queue_plain_write(build_set_clock_request(profile_.address, board_info_.local_time));
    }
    queue_plain_write(build_write_request(profile_.address, registers.state_register, {registers.state_value}));
  }

  // A write nobody waits for. The next poll round reads what the stove kept.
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
  uint32_t data_version_ = 0;

  // Writes, their read-backs and the limits requests: sent before the poll round goes on.
  std::deque<Request> urgent_;
  // What is left of the current poll round.
  std::deque<Request> polls_;
  Request in_flight_;
  bool is_in_flight_ = false;
  uint32_t sent_ms_ = 0;
  Frame receive_buffer_;
  uint32_t last_byte_ms_ = 0;
  bool has_exchange_ = false;
  uint32_t last_exchange_ms_ = 0;
  bool has_round_ = false;
  uint32_t round_started_ms_ = 0;

  bool has_answer_ = false;
  uint32_t last_answer_ms_ = 0;
  bool was_connected_ = false;

  BoardInfo board_info_;
  bool is_board_info_due_ = false;
  bool has_sent_board_info_ = false;
  uint32_t board_info_sent_ms_ = 0;
};

}  // namespace ceza_modbus
