// What the test programs share: hex text, the fixture files, the start checks, and two stand-ins for the stove:
// RecordedStove gives the answer a fixture recorded, byte for byte; SimulatedStove keeps registers, limits and
// chrono programs, takes writes and commands, and checks no request's address or checksum. Bench runs one.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The table file under test; `make TABLE=` picks another
#ifndef CEZA_TABLE_HEADER
#define CEZA_TABLE_HEADER "ceza-ph2-registers.h"
#endif
#include CEZA_TABLE_HEADER
#include "ceza-stove-limits.h"
#include "ceza-stove.h"
#include "test-runner.h"

namespace test_support {

using ceza_modbus::Frame;

// HEX

inline Frame from_hex(const std::string &hex) {
  Frame frame;
  for (size_t index = 0; index + 1 < hex.size(); index += 2) {
    frame.push_back(static_cast<uint8_t>(std::stoul(hex.substr(index, 2), nullptr, 16)));
  }
  return frame;
}

inline std::string to_hex(const Frame &frame) {
  std::string hex;
  char digits[3];
  for (const uint8_t byte : frame) {
    std::snprintf(digits, sizeof(digits), "%02x", byte);
    hex += digits;
  }
  return hex;
}

// A frame from the hex text of its bytes before the checksum.
inline Frame with_crc(const std::string &hex) {
  Frame frame = from_hex(hex);
  ceza_modbus::append_crc(frame);
  return frame;
}

// FIXTURES

struct Exchange {
  Frame request;
  Frame answer;
};

inline std::string fixtures_folder() {
  const std::string file = __FILE__;
  return file.substr(0, file.find_last_of('/')) + "/fixtures/";
}

inline std::vector<std::string> read_lines(const std::string &name) {
  std::ifstream file(fixtures_folder() + name);
  if (!file) {
    std::fprintf(stderr, "fixture not found: %s%s\n", fixtures_folder().c_str(), name.c_str());
    std::exit(1);
  }
  std::vector<std::string> lines;
  std::string line;
  while (std::getline(file, line)) {
    if (!line.empty() && line[0] != '#') {
      lines.push_back(line);
    }
  }
  return lines;
}

// The exchanges of a fixture: one "request answer" pair of hex texts per line.
inline std::vector<Exchange> load_exchanges(const std::string &name) {
  std::vector<Exchange> exchanges;
  for (const std::string &line : read_lines(name)) {
    const size_t space = line.find(' ');
    exchanges.push_back({from_hex(line.substr(0, space)), from_hex(line.substr(space + 1))});
  }
  return exchanges;
}

// The expected value of each code: one "code value" pair per line; a code alone has an empty value.
inline std::vector<std::pair<std::string, std::string>> load_expected(const std::string &name) {
  std::vector<std::pair<std::string, std::string>> expected;
  for (const std::string &line : read_lines(name)) {
    const size_t space = line.find(' ');
    expected.emplace_back(line.substr(0, space), space == std::string::npos ? std::string() : line.substr(space + 1));
  }
  return expected;
}

// RECORDED STOVE

struct RecordedStove {
  std::map<Frame, Frame> answers;

  void load(const std::string &name) {
    for (const Exchange &exchange : load_exchanges(name)) {
      answers[exchange.request] = exchange.answer;
    }
  }

  // The recorded answer, or nothing for a request no fixture holds.
  Frame answer(const Frame &request) const {
    const auto found = answers.find(request);
    return found == answers.end() ? Frame() : found->second;
  }
};

// SIMULATED STOVE

// The simulated stove spells out its own bytes and addresses instead of reading the code under test, so a
// mistake there cannot hide the same mistake here.

// Where the simulated stove keeps what its commands change. Input registers.
constexpr uint16_t ALARM_REGISTER = 0x0014;
constexpr uint16_t MOTORS_REGISTER = 0x0019;
constexpr uint16_t FEEDER_MOTOR_BIT = 5;
constexpr uint16_t LOGIC_STATE_REGISTER = 0x0029;
constexpr uint16_t LOGIC_STATE_OFF = 2;
constexpr uint16_t LOGIC_STATE_MOTOR_RUN = 10;
// The F000 register, a holding register, and the mask of its power bit.
constexpr uint16_t POWER_REGISTER = 0x0007;
constexpr uint16_t POWER_MASK = 1;
// The F001 register, a holding register, and the mask of its bit, 1 for automatic.
constexpr uint16_t MODE_REGISTER = 0x0006;
constexpr uint16_t MODE_MASK = 1;
// The D009 register, an input register.
constexpr uint16_t STATE_REGISTER = 0x0013;

// The first bytes of frames the tests look for, as hex: the input block's poll, a write of the target
// temperature (E001), and the board info's first write.
inline const std::string INPUT_POLL_PREFIX_HEX = "010400000074";
inline const std::string TARGET_WRITE_PREFIX_HEX = "01100008";
inline const std::string BOARD_INFO_WRITE_PREFIX_HEX = "01102004";

struct SimulatedStove {
  std::map<uint16_t, uint16_t> holding;
  std::map<uint16_t, uint16_t> input;
  std::map<uint16_t, std::array<uint8_t, 5>> limits;
  std::array<std::array<uint8_t, 7>, 6> chrono = {};
  uint32_t clock = 0;

  // What a test can break. Each comment says what the stand-in does when the field is set.
  bool is_silent = false;            // answers nothing
  uint8_t silent_function = 0;       // a request with this function code: neither acted on nor answered
  uint8_t unanswered_function = 0;   // a request with this function code: acted on, not answered
  std::optional<uint16_t> silent_limit_block;  // a limits request of the block that starts here: not answered
  bool refuses_writes = false;       // answers a write with an exception
  bool keeps_writes = true;          // false: confirms a write and keeps its old value
  bool keeps_alarm = false;          // confirms "clear alarm" and keeps the alarm
  bool refuses_clear_alarm = false;  // answers "clear alarm" with an exception and keeps the alarm
  bool ignores_motor_runs = false;   // answers a motor run and leaves the logic state and the motors as they were
  bool refuses_motor_runs = false;   // answers a motor run with an exception and does not run it
  bool refuses_clock = false;        // answers a clock write with the short 01 43 and keeps its clock
  bool corrupts_answers = false;     // changes the last byte of every answer
  uint8_t answer_address = 0;        // not 0: answers from this address, with a valid checksum

  // Every request received, in order.
  std::vector<Frame> requests;

  // Sets the limits given for one register: minimum and maximum as 16-bit values, step 1.
  void set_limits(uint16_t address, uint16_t minimum, uint16_t maximum) {
    limits[address] = {static_cast<uint8_t>(minimum >> 8), static_cast<uint8_t>(minimum),
                       static_cast<uint8_t>(maximum >> 8), static_cast<uint8_t>(maximum), 1};
  }

  // Loads registers, limits and chrono programs from the exchanges of a fixture.
  void load(const std::string &name) {
    for (const Exchange &exchange : load_exchanges(name)) {
      const Frame &request = exchange.request;
      const Frame &answer = exchange.answer;
      const uint16_t first = static_cast<uint16_t>(request[2] << 8 | request[3]);
      if (request[1] == 0x03 || request[1] == 0x04) {
        std::map<uint16_t, uint16_t> &registers = request[1] == 0x03 ? holding : input;
        for (size_t index = 0; index < answer[2] / 2u; index++) {
          registers[static_cast<uint16_t>(first + index)] =
              static_cast<uint16_t>(answer[3 + 2 * index] << 8 | answer[4 + 2 * index]);
        }
      } else if (request[1] == 0x41) {
        for (size_t index = 0; index < answer[2] / 5u; index++) {
          std::array<uint8_t, 5> entry;
          for (size_t byte = 0; byte < 5; byte++) {
            entry[byte] = answer[3 + 5 * index + byte];
          }
          limits[static_cast<uint16_t>(first + index)] = entry;
        }
      } else if (request[1] == 0x43 && request[2] == 0x13 && request[3] == 0x09) {
        for (size_t slot = 0; slot < 6; slot++) {
          for (size_t byte = 0; byte < 7; byte++) {
            chrono[slot][byte] = answer[4 + 7 * slot + byte];
          }
        }
      }
    }
  }

  Frame answer(const Frame &request) {
    requests.push_back(request);
    const bool is_silent_limit_block =
        request[1] == 0x41 && silent_limit_block == static_cast<uint16_t>(request[2] << 8 | request[3]);
    if (is_silent || request[1] == silent_function || is_silent_limit_block) {
      return Frame();
    }
    Frame body = answer_body(request);
    if (request[1] == unanswered_function) {
      return Frame();
    }
    if (answer_address != 0 && !body.empty()) {
      body[0] = answer_address;
    }
    ceza_modbus::append_crc(body);
    if (corrupts_answers) {
      body.back() ^= 0xFF;
    }
    return body;
  }

  // The requests received with this function code.
  std::vector<Frame> requests_with_function(uint8_t function) const {
    std::vector<Frame> found;
    for (const Frame &request : requests) {
      if (request[1] == function) {
        found.push_back(request);
      }
    }
    return found;
  }

 private:
  Frame exception(const Frame &request, uint8_t code) const {
    return {request[0], static_cast<uint8_t>(request[1] | 0x80), code};
  }

  Frame answer_body(const Frame &request) {
    const uint8_t address = request[0];
    const uint16_t first = request.size() >= 4 ? static_cast<uint16_t>(request[2] << 8 | request[3]) : 0;
    const uint16_t count = request.size() >= 6 ? static_cast<uint16_t>(request[4] << 8 | request[5]) : 0;
    switch (request[1]) {
      case 0x03:
      case 0x04: {
        const std::map<uint16_t, uint16_t> &registers = request[1] == 0x03 ? holding : input;
        Frame body = {address, request[1], static_cast<uint8_t>(count * 2)};
        for (uint16_t index = 0; index < count; index++) {
          const auto found = registers.find(static_cast<uint16_t>(first + index));
          if (found == registers.end()) {
            return exception(request, 0x02);
          }
          body.push_back(static_cast<uint8_t>(found->second >> 8));
          body.push_back(static_cast<uint8_t>(found->second & 0xFF));
        }
        return body;
      }
      case 0x10: {
        if (refuses_writes) {
          return exception(request, 0x03);
        }
        for (uint16_t index = 0; keeps_writes && index < count; index++) {
          holding[static_cast<uint16_t>(first + index)] =
              static_cast<uint16_t>(request[7 + 2 * index] << 8 | request[8 + 2 * index]);
        }
        return {address, 0x10, request[2], request[3], request[4], request[5]};
      }
      case 0x41: {
        Frame body = {address, 0x41, static_cast<uint8_t>(count * 5)};
        for (uint16_t index = 0; index < count; index++) {
          const auto found = limits.find(static_cast<uint16_t>(first + index));
          const std::array<uint8_t, 5> entry =
              found == limits.end() ? std::array<uint8_t, 5>{0x00, 0x00, 0xFF, 0xFF, 0x01} : found->second;
          body.insert(body.end(), entry.begin(), entry.end());
        }
        return body;
      }
      case 0x42:
        if (refuses_clear_alarm) {
          return exception(request, 0x01);
        }
        if (!keeps_alarm) {
          input[ALARM_REGISTER] = 0;
        }
        return {address, 0x42};
      case 0x43:
        return answer_command(request);
      default:
        return exception(request, 0x01);
    }
  }

  Frame answer_command(const Frame &request) {
    const uint8_t address = request[0];
    const uint16_t feeder_mask = static_cast<uint16_t>(1u << FEEDER_MOTOR_BIT);
    if (request[2] == 0x05 || request[2] == 0x06) {
      const bool is_on = request[3] != 0;
      const bool is_feeder = request[2] == 0x05;
      if (refuses_motor_runs) {
        return exception(request, 0x01);
      }
      if (ignores_motor_runs) {
        return {address, 0x43, request[2]};
      }
      input[LOGIC_STATE_REGISTER] = is_on ? LOGIC_STATE_MOTOR_RUN : LOGIC_STATE_OFF;
      input[MOTORS_REGISTER] = static_cast<uint16_t>(is_on && is_feeder ? input[MOTORS_REGISTER] | feeder_mask
                                                                         : input[MOTORS_REGISTER] & ~feeder_mask);
      if (!is_feeder) {
        return {address, 0x43, 0x06};
      }
      return is_on ? Frame{address, 0x43, 0x05, 0x00, 0x00} : Frame{address, 0x43};
    }
    switch (request[3]) {
      case 0x0A:
        if (refuses_clock) {
          return {address, 0x43};
        }
        clock = static_cast<uint32_t>(request[4]) << 24 | static_cast<uint32_t>(request[5]) << 16 |
                static_cast<uint32_t>(request[6]) << 8 | request[7];
        return {address, 0x43, 0x13, 0x0A};
      case 0x09: {
        Frame body = {address, 0x43, 0x13, 0x09};
        for (const std::array<uint8_t, 7> &record : chrono) {
          body.insert(body.end(), record.begin(), record.end());
        }
        body.push_back(0x00);
        return body;
      }
      case 0x05: {
        const uint8_t index = request[4];
        const bool is_taken = index < 6 && request[5] < request[6];
        if (!is_taken) {
          return {address, 0x43};
        }
        for (size_t byte = 0; keeps_writes && byte < 7; byte++) {
          chrono[index][byte] = request[4 + byte];
        }
        return {address, 0x43, 0x13, 0x05, index};
      }
      default:
        return {address, 0x43, 0x13, request[3], 0x00};
    }
  }
};

// BENCH

// How far the clock moves per step.
constexpr uint32_t STEP_MS = 5;
// A late answer the master still takes: just under its answer timeout.
constexpr uint32_t LATE_ANSWER_MS = 450;
// The board's periods of its loops.
constexpr uint32_t BOARD_BUS_LOOP_INTERVAL_MS = 10;
constexpr uint32_t BOARD_STOVE_LOOP_INTERVAL_MS = 50;
constexpr uint32_t BOARD_LIMITS_LOOP_INTERVAL_MS = 100;
// The most steps a test waits for a result: 20 s on the bench clock, past every timeout.
constexpr int RESULT_WAIT_STEPS_MAX = 4000;
// Past the bus's connection timeout, after which the link is down.
constexpr uint32_t LINK_LOST_AFTER_MS = 11000;
// The board's serial line: 19200 baud, 8N1, so 10 bits a byte.
constexpr uint32_t BOARD_BAUD_RATE = 19200;
constexpr uint32_t BITS_PER_BYTE = 10;
// A stove's own delay before it answers a request, for the tests at the wire's speed.
constexpr uint32_t STOVE_ANSWER_DELAY_MS = 5;
// A longer delay gives a longer poll round.
constexpr uint32_t LONGER_STOVE_ANSWER_DELAY_MS = 12;
inline constexpr uint32_t STOVE_ANSWER_DELAYS_MS[] = {STOVE_ANSWER_DELAY_MS, LONGER_STOVE_ANSWER_DELAY_MS};
// The latest a client's command comes after a bus loop: just before the next one.
constexpr uint32_t CLIENT_COMMAND_AFTER_BUS_LOOP_MS = BOARD_BUS_LOOP_INTERVAL_MS - 1;
// Longer than a poll round: every block that answers is read in it.
constexpr uint32_t POLL_ROUND_WAIT_MS = 1500;
// The most steps the bench waits for the master before it ends the test: 10 s at STEP_MS.
constexpr int MASTER_WAIT_STEPS_MAX = 2000;

// A master and a stove on a stand-in for the wire. The answer to a request arrives at the next step, or
// answer_delay_ms after the request when that is set, or at the wire's speed after use_wire_speed.
template<typename StandIn> struct Bench {
  StandIn wire;
  ceza_modbus::Bus bus;
  ceza_modbus::Stove stove;
  uint32_t now_ms = 0;
  uint32_t answer_delay_ms = 0;
  // False: step() runs only the master
  bool runs_stove_loop = true;
  // One step is one Bus::loop, this far after the last.
  uint32_t bus_loop_interval_ms = STEP_MS;
  // 0: the stove loop runs in every step; else in the first step this long after its last run.
  uint32_t stove_loop_interval_ms = 0;
  // In a step where both loops run, the stove loop runs first.
  bool is_stove_loop_first = false;
  // The time of every run of the stove loop.
  std::vector<uint32_t> stove_loop_at_ms;
  // Every frame the master sent, in order.
  std::vector<Frame> sent;
  // When each of them was sent.
  std::vector<uint32_t> sent_at_ms;
  // For each of them: true when the master took an answer to it that is not an exception.
  std::vector<bool> is_answered;
  // When the master last took a valid answer, an exception answer among them, and when its request went out: the
  // master times a gap and a start's turn from that.
  uint32_t last_answer_ms = 0;
  uint32_t last_answered_sent_ms = 0;
  // Every command result, the source of its command and its detail for the log, in order.
  std::vector<std::string> results;
  std::vector<std::string> sources;
  std::vector<std::string> details;
  // Every "taken" line, in order.
  std::vector<std::string> taken_lines;

  // `start_ms`: the clock's first reading, such as one just before the 32-bit millisecond wrap. `profile`: the
  // master's; it must outlive the bench. `table`: the stove's; it must outlive the bench too.
  explicit Bench(uint32_t start_ms = 0, const ceza_modbus::BusProfile &profile = ceza_modbus::bus_profile(),
                 const ceza_modbus::CodeTable &table = ceza_modbus::code_table())
      : bus(profile), stove(bus, table), now_ms(start_ms) {
    // Off, so a test can send a start right after the stove started answering: the tests of that wait turn it on
    stove.start_after_answering_start_ms = 0;
    bus.transmit = [this](const Frame &request) {
      sent.push_back(request);
      sent_at_ms.push_back(now_ms);
      is_answered.push_back(false);
      Frame answer = wire.answer(request);
      const uint32_t delay_ms =
          is_at_wire_speed_ ? stove_answer_delay_ms_ + wire_time_ms(answer.size()) : answer_delay_ms;
      arriving_.push_back({now_ms + delay_ms, std::move(answer)});
    };
    // The request that ends is the last one sent: one is out at a time
    bus.on_exchange = [this](const Frame &, ceza_modbus::AnswerStatus status, const Frame &) {
      is_answered.back() = status == ceza_modbus::AnswerStatus::ANSWERED;
      if (status != ceza_modbus::AnswerStatus::NO_ANSWER) {
        last_answer_ms = now_ms;
        last_answered_sent_ms = sent_at_ms.back();
      }
    };
    stove.on_command_taken = [this](const std::string &line) { taken_lines.push_back(line); };
    stove.on_command_result = [this](const std::string &result, const std::string &source,
                                     const std::string &detail) {
      results.push_back(result);
      sources.push_back(source);
      details.push_back(detail);
    };
  }

  // The board's periods: Bus::loop every BOARD_BUS_LOOP_INTERVAL_MS, Stove::loop every
  // BOARD_STOVE_LOOP_INTERVAL_MS, the next one in the first bus loop `stove_loop_phase_ms` or more from now.
  void use_board_loop_timing(uint32_t stove_loop_phase_ms, bool stove_loop_first) {
    if (stove_loop_phase_ms < BOARD_BUS_LOOP_INTERVAL_MS || stove_loop_phase_ms > BOARD_STOVE_LOOP_INTERVAL_MS) {
      std::fprintf(stderr, "stove_loop_phase_ms %u is outside one stove loop\n",
                   static_cast<unsigned>(stove_loop_phase_ms));
      std::exit(1);
    }
    bus_loop_interval_ms = BOARD_BUS_LOOP_INTERVAL_MS;
    stove_loop_interval_ms = BOARD_STOVE_LOOP_INTERVAL_MS;
    is_stove_loop_first = stove_loop_first;
    last_stove_loop_ms_ = now_ms + stove_loop_phase_ms - BOARD_STOVE_LOOP_INTERVAL_MS;
    next_stove_loop_late_ms_ = 0;
  }

  // Each answer arrives `stove_delay_ms` after its request plus the time its bytes take at BOARD_BAUD_RATE.
  void use_wire_speed(uint32_t stove_delay_ms) {
    is_at_wire_speed_ = true;
    stove_answer_delay_ms_ = stove_delay_ms;
  }

  // The time `byte_count` bytes take on the board's serial line, rounded up to a millisecond.
  static uint32_t wire_time_ms(size_t byte_count) {
    const uint32_t bits = static_cast<uint32_t>(byte_count) * BITS_PER_BYTE;
    return (bits * 1000 + BOARD_BAUD_RATE - 1) / BOARD_BAUD_RATE;
  }

  // The next stove loop runs `late_ms` after it is due; the later ones count from it, as an ESPHome interval
  // does.
  void delay_next_stove_loop(uint32_t late_ms) { next_stove_loop_late_ms_ = late_ms; }

  // One Bus::loop, `step_ms` after the last; 0 means bus_loop_interval_ms, a larger value is one late loop.
  void step(uint32_t step_ms = 0) {
    now_ms += step_ms == 0 ? bus_loop_interval_ms : step_ms;
    while (!arriving_.empty() && now_ms >= arriving_.front().first) {
      for (const uint8_t byte : arriving_.front().second) {
        bus.feed_byte(byte, now_ms);
      }
      arriving_.erase(arriving_.begin());
    }
    const bool is_stove_loop_due =
        runs_stove_loop && (stove_loop_interval_ms == 0 ||
                            now_ms - last_stove_loop_ms_ >= stove_loop_interval_ms + next_stove_loop_late_ms_);
    if (is_stove_loop_due && is_stove_loop_first) {
      run_stove_loop();
    }
    bus.loop(now_ms);
    if (is_stove_loop_due && !is_stove_loop_first) {
      run_stove_loop();
    }
  }

  void run(uint32_t duration_ms) {
    for (uint32_t elapsed = 0; elapsed < duration_ms; elapsed += bus_loop_interval_ms) {
      step();
    }
  }

  // Moves the clock on by `duration_ms` at once, such as the 49.7 days until the 32-bit millisecond clock reads
  // the same again. The answers on their way are lost.
  void jump(uint32_t duration_ms) {
    now_ms += duration_ms;
    arriving_.clear();
  }

  // Runs until every poll block was read and the limits asked for. Ends the test when that takes too long.
  void run_until_ready() {
    for (int steps = 0; steps < MASTER_WAIT_STEPS_MAX && !(bus.is_ready() && bus.is_connected(now_ms)); steps++) {
      step();
    }
    if (!bus.is_ready()) {
      std::fprintf(stderr, "the master did not read the stove\n");
      std::exit(1);
    }
    run(POLL_ROUND_WAIT_MS);
  }

  // Runs until the link is up. Ends the test when that takes too long.
  void run_until_connected() {
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bus.is_connected(now_ms); steps++) {
      step();
    }
    if (!bus.is_connected(now_ms)) {
      std::fprintf(stderr, "the link did not come up\n");
      std::exit(1);
    }
  }

  // The stove answers the first holding read of the next poll round and nothing after it. The round's other
  // requests follow with no pause, so one of them is out when the link times out. Ends the test when no round
  // starts.
  void silence_the_stove_in_a_poll_round() {
    const uint8_t holding_read = ceza_modbus::functions::READ_HOLDING_REGISTERS;
    for (int steps = 0; steps < MASTER_WAIT_STEPS_MAX; steps++) {
      const size_t sent_before = sent.size();
      step();
      const bool is_first_holding_read = sent.size() > sent_before && sent.back()[1] == holding_read &&
                                         sent_before > 0 && sent[sent_before - 1][1] != holding_read;
      if (is_first_holding_read) {
        wire.is_silent = true;
        return;
      }
    }
    std::fprintf(stderr, "no poll round started\n");
    std::exit(1);
  }

  // Leaves the stove silent until `silent_ms` after the request of the master's last valid answer went out, then
  // runs until the master sends a request, which the stove answers: returns with it on the wire. Returns when that
  // request of the last valid answer before the silence went out. Ends the test when no request goes out.
  uint32_t run_until_a_request_is_out_after(uint32_t silent_ms) {
    wire.is_silent = true;
    // The answer to a request already out still comes
    run(bus.answer_timeout_ms + bus.late_answer_wait_ms);
    const uint32_t silence_start_ms = last_answered_sent_ms;
    while (now_ms - silence_start_ms < silent_ms) {
      step();
    }
    wire.is_silent = false;
    for (int steps = 0; steps < MASTER_WAIT_STEPS_MAX; steps++) {
      const size_t sent_before = sent.size();
      step();
      if (sent.size() > sent_before) {
        return silence_start_ms;
      }
    }
    std::fprintf(stderr, "no request went out\n");
    std::exit(1);
  }

  // Leaves the stove silent until `silent_ms` after the request of the master's last valid answer went out, then
  // runs until the master takes the next one. Returns when that request of the last valid answer before the
  // silence went out. Ends the test when the stove does not answer again.
  uint32_t answer_again_after(uint32_t silent_ms) {
    const uint32_t silence_start_ms = run_until_a_request_is_out_after(silent_ms);
    for (int steps = 0; steps < MASTER_WAIT_STEPS_MAX && last_answered_sent_ms == silence_start_ms; steps++) {
      step();
    }
    if (last_answered_sent_ms == silence_start_ms) {
      std::fprintf(stderr, "the stove did not answer again\n");
      std::exit(1);
    }
    return silence_start_ms;
  }

  // For a stove that went silent: runs until a write taken now is the request on the wire when the link times
  // out. The request sent before it ends first, unanswered. Ends the test when the link does not time out.
  void run_until_a_write_taken_now_is_out_at_the_link_timeout() {
    const uint32_t unanswered_request_ms = bus.answer_timeout_ms + bus.late_answer_wait_ms;
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bus.is_connected(now_ms + unanswered_request_ms); steps++) {
      step();
    }
    if (bus.is_connected(now_ms + unanswered_request_ms)) {
      std::fprintf(stderr, "the link did not time out\n");
      std::exit(1);
    }
  }

  // For a stove that went silent: runs until the master sends a request that the stove answers LATE_ANSWER_MS
  // later, after the link timed out. The stove answers every request from then on. Returns with that request
  // on the wire. Ends the test when the link times out with no such request.
  void run_until_a_request_is_out_at_the_link_timeout() {
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bus.is_connected(now_ms + bus_loop_interval_ms); steps++) {
      const bool is_answered_after_timeout = !bus.is_connected(now_ms + LATE_ANSWER_MS);
      wire.is_silent = !is_answered_after_timeout;
      answer_delay_ms = is_answered_after_timeout ? LATE_ANSWER_MS : 0;
      const size_t sent_before = sent.size();
      step();
      const bool has_answer_on_its_way = sent.size() > sent_before && !arriving_.back().second.empty();
      if (is_answered_after_timeout && has_answer_on_its_way) {
        answer_delay_ms = 0;
        return;
      }
    }
    std::fprintf(stderr, "no request was out when the link timed out\n");
    std::exit(1);
  }

  // The result with this index, or "(no result)": a missing result fails the test's check, never crashes it.
  std::string result(size_t index) const { return index < results.size() ? results[index] : "(no result)"; }
  std::string last_result() const { return results.empty() ? "(no result)" : results.back(); }
  std::string last_detail() const { return details.empty() ? "(no result)" : details.back(); }

  // The frames sent from `first_index` on, as hex texts.
  std::vector<std::string> sent_hex(size_t first_index = 0) const {
    std::vector<std::string> hex;
    for (size_t index = first_index; index < sent.size(); index++) {
      hex.push_back(to_hex(sent[index]));
    }
    return hex;
  }

  // True when a frame starting with these bytes was sent from `first_index` on.
  bool has_sent(const std::string &prefix_hex, size_t first_index = 0) const {
    for (const std::string &hex : sent_hex(first_index)) {
      if (hex.starts_with(prefix_hex)) {
        return true;
      }
    }
    return false;
  }

  // When the master sent the last read with an answer that holds the register: function 0x03 for a holding
  // register, 0x04 for an input register. False when none did.
  bool read_request_ms(ceza_modbus::RegisterKind kind, uint16_t address, uint32_t &request_ms) const {
    const uint8_t function = kind == ceza_modbus::RegisterKind::HOLDING_REGISTER
                                 ? ceza_modbus::functions::READ_HOLDING_REGISTERS
                                 : ceza_modbus::functions::READ_INPUT_REGISTERS;
    for (size_t index = sent.size(); index-- > 0;) {
      const Frame &frame = sent[index];
      if (!is_answered[index] || frame[1] != function) {
        continue;
      }
      const uint16_t first = static_cast<uint16_t>(frame[2] << 8 | frame[3]);
      const uint16_t count = static_cast<uint16_t>(frame[4] << 8 | frame[5]);
      if (address >= first && address < first + count) {
        request_ms = sent_at_ms[index];
        return true;
      }
    }
    return false;
  }

 private:
  void run_stove_loop() {
    stove.loop(now_ms);
    stove_loop_at_ms.push_back(now_ms);
    last_stove_loop_ms_ = now_ms;
    next_stove_loop_late_ms_ = 0;
  }

  // Answers on their way, with the time each arrives.
  std::vector<std::pair<uint32_t, Frame>> arriving_;
  bool is_at_wire_speed_ = false;
  uint32_t stove_answer_delay_ms_ = 0;
  uint32_t last_stove_loop_ms_ = 0;
  uint32_t next_stove_loop_late_ms_ = 0;
};

// THE AGE OF THE ALARM READ AT A START

// The age a start-type command may find the alarm and the stove state at.
constexpr uint32_t START_STATE_MAX_AGE_MS = 1500;
// The result text of a start refused for that age.
inline const std::string STATE_NOT_READ_TEXT = "not sent: the stove's state is not read yet";

// The F000 writes from the frame with this index on that set the power bit (`is_on`) or clear it.
inline size_t power_writes(const Bench<SimulatedStove> &bench, bool is_on, size_t first_index = 0) {
  size_t count = 0;
  for (size_t index = first_index; index < bench.sent.size(); index++) {
    const Frame &frame = bench.sent[index];
    const bool is_power_write =
        frame[1] == ceza_modbus::functions::WRITE_REGISTERS && (frame[2] << 8 | frame[3]) == POWER_REGISTER;
    count += is_power_write && ((frame[8] & POWER_MASK) != 0) == is_on ? 1 : 0;
  }
  return count;
}

// The age of the alarm's last read at `at_ms`, from the bench's own record. The master's read time must match it.
inline uint32_t alarm_read_age_ms(const Bench<SimulatedStove> &bench, uint32_t at_ms) {
  uint32_t request_ms = 0;
  CHECK(bench.read_request_ms(ceza_modbus::RegisterKind::INPUT_REGISTER, ALARM_REGISTER, request_ms));
  uint32_t read_ms = 0;
  CHECK(bench.bus.read_time_ms(ceza_modbus::RegisterKind::INPUT_REGISTER, ALARM_REGISTER, read_ms));
  CHECK_EQUAL(read_ms, request_ms);
  return at_ms - request_ms;
}

// Asks a start CLIENT_COMMAND_AFTER_BUS_LOOP_MS after the last bus loop, where the alarm read is then `age_ms`
// old: taken up to START_STATE_MAX_AGE_MS; past it refused with nothing sent, then taken once the alarm is read
// again. True when the first ask was taken.
inline bool ask_a_start_at_the_alarm_read_age(Bench<SimulatedStove> &bench, uint32_t age_ms) {
  const uint32_t asked_ms = bench.now_ms + CLIENT_COMMAND_AFTER_BUS_LOOP_MS;
  CHECK_EQUAL(alarm_read_age_ms(bench, asked_ms), age_ms);
  if (age_ms <= START_STATE_MAX_AGE_MS) {
    CHECK(bench.stove.send_start(asked_ms, "switch Stove"));
    CHECK_TEXT(bench.taken_lines.back(), "F000=1 from switch Stove: taken");
    return true;
  }
  const uint32_t taken_before = bench.stove.commands_taken_count;
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.stove.send_start(asked_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 " + STATE_NOT_READ_TEXT);
  CHECK_EQUAL(bench.stove.commands_taken_count, taken_before);
  const auto is_alarm_read_too_long_ago = [&bench]() {
    return alarm_read_age_ms(bench, bench.now_ms + CLIENT_COMMAND_AFTER_BUS_LOOP_MS) > START_STATE_MAX_AGE_MS;
  };
  for (int steps = 0; steps < MASTER_WAIT_STEPS_MAX && is_alarm_read_too_long_ago(); steps++) {
    bench.step();
  }
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
  CHECK(bench.stove.send_start(bench.now_ms + CLIENT_COMMAND_AFTER_BUS_LOOP_MS, "switch Stove"));
  CHECK_TEXT(bench.taken_lines.back(), "F000=1 from switch Stove: taken");
  return false;
}

// For each offset of a poll round: finds on a probe bench, after `set_up`, the one of the next `loop_count` bus
// loops where the alarm read is oldest, then asks a start there on a second bench with the same set-up. True when the
// start was taken at every offset.
inline bool ask_a_start_where_the_alarm_read_is_oldest(
    uint32_t round_ms, uint32_t loop_count,
    const std::function<void(Bench<SimulatedStove> &, uint32_t offset_ms)> &set_up) {
  bool is_taken_at_every_offset = true;
  for (uint32_t offset_ms = 0; offset_ms <= round_ms; offset_ms += BOARD_BUS_LOOP_INTERVAL_MS) {
    Bench<SimulatedStove> probe_bench;
    set_up(probe_bench, offset_ms);
    uint32_t oldest_age_ms = alarm_read_age_ms(probe_bench, probe_bench.now_ms + CLIENT_COMMAND_AFTER_BUS_LOOP_MS);
    uint32_t oldest_loop = 0;
    for (uint32_t loop = 1; loop <= loop_count; loop++) {
      probe_bench.step();
      const uint32_t age_ms = alarm_read_age_ms(probe_bench, probe_bench.now_ms + CLIENT_COMMAND_AFTER_BUS_LOOP_MS);
      if (age_ms > oldest_age_ms) {
        oldest_age_ms = age_ms;
        oldest_loop = loop;
      }
    }
    Bench<SimulatedStove> bench;
    set_up(bench, offset_ms);
    bench.run(oldest_loop * BOARD_BUS_LOOP_INTERVAL_MS);
    is_taken_at_every_offset = ask_a_start_at_the_alarm_read_age(bench, oldest_age_ms) && is_taken_at_every_offset;
  }
  return is_taken_at_every_offset;
}

// The limits the bench's master read; ends the test when it read none.
template<typename StandIn> ceza_modbus::StoveLimits read_bench_limits(const Bench<StandIn> &bench) {
  const std::optional<ceza_modbus::StoveLimits> read = ceza_modbus::read_stove_limits(bench.bus, bench.stove.table());
  if (!read.has_value()) {
    std::fprintf(stderr, "the master read no limits\n");
    std::exit(1);
  }
  return *read;
}

// The range of `code` in `limits`, for a test to change; ends the test when `code` is not one of LIMIT_CODES.
inline ceza_modbus::LimitRange &range_of(ceza_modbus::StoveLimits &limits, const char *code) {
  for (size_t index = 0; index < ceza_modbus::LIMIT_CODES.size(); index++) {
    if (std::strcmp(ceza_modbus::LIMIT_CODES[index], code) == 0) {
      return limits.ranges[index];
    }
  }
  std::fprintf(stderr, "%s is not a code of LIMIT_CODES\n", code);
  std::exit(1);
}

}  // namespace test_support
