// What the test programs and the integration tests' fake stove share: hex text, the fixture files, and two
// stand-ins for the stove: RecordedStove gives the answer a fixture recorded, byte for byte; SimulatedStove keeps
// registers, limits and chrono programs, takes writes and commands, and checks no request's address or checksum.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The component's frame and checksum: from its folder in a test program, from the ESPHome build in the fake stove
#if __has_include("esphome/components/ceza_modbus/modbus-rtu.h")
#include "esphome/components/ceza_modbus/modbus-rtu.h"
#else
#include "modbus-rtu.h"
#endif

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

}  // namespace test_support
