// The functions a Ceza stove controller adds to Modbus RTU: the limits of its settings (0x41), clear alarm
// (0x42) and commands (0x43): the pellet feeder run (pellet loading), the fumes extractor run (burner cleaning),
// the clock write and the chrono programs.
// Platform-independent C++. Every frame here was read from the link between a Ceza Wi-Fi board and its stove.
//
//   0x41  01 41 <first register, 2> <count, 2>     -> 01 41 <byte count> then 5 bytes per register:
//                                                     minimum (2), maximum (2), step (1)
//   0x42  01 42                                    -> the same 4 bytes back
//   0x43  01 43 05 <01 on, 00 off> 00 00 00 00     pellet feeder run (pellet loading)
//         01 43 06 <01 on, 00 off> 00 00 00 00     fumes extractor run (burner cleaning)
//         01 43 13 0A <Unix time, 4>               clock write            -> 01 43 13 0A
//         01 43 13 09 00                           read the six programs  -> 01 43 13 09, six records, one byte
//         01 43 13 05 <record, 7>                  write one program      -> 01 43 13 05 <index>
//         01 43 13 02 00                           read one byte, meaning not known
//   The stove answers a 0x43 request it does not take with the short frame 01 43.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "modbus-rtu.h"

namespace ceza_modbus {

namespace functions {
constexpr uint8_t LIMITS = 0x41;
constexpr uint8_t CLEAR_ALARM = 0x42;
constexpr uint8_t COMMAND = 0x43;
}  // namespace functions

// The byte after function 0x43.
namespace command_groups {
constexpr uint8_t PELLET_FEEDER = 0x05;
constexpr uint8_t FUMES_EXTRACTOR = 0x06;
constexpr uint8_t CLOCK_AND_CHRONO = 0x13;
}  // namespace command_groups

// The byte after command_groups::CLOCK_AND_CHRONO.
namespace chrono_operations {
constexpr uint8_t READ_STATE = 0x02;
constexpr uint8_t WRITE_PROGRAM = 0x05;
constexpr uint8_t READ_PROGRAMS = 0x09;
constexpr uint8_t SET_CLOCK = 0x0A;
}  // namespace chrono_operations

constexpr size_t LIMITS_BYTES_PER_REGISTER = 5;
// One limits answer holds at most this many registers: its byte count is one byte.
constexpr uint16_t LIMITS_REGISTERS_MAX = 48;
constexpr size_t CHRONO_PROGRAM_COUNT = 6;
constexpr size_t CHRONO_RECORD_SIZE = 7;
// Address and function echoed back, then CRC.
constexpr size_t CLEAR_ALARM_ANSWER_SIZE = 4;
// Address, function, command group and operation that start a clock or chrono answer.
constexpr size_t CHRONO_ANSWER_HEADER_SIZE = 4;

// LIMITS

// The range the stove accepts for one holding register.
struct RegisterLimits {
  int32_t minimum = 0;
  int32_t maximum = 0;
  uint8_t step = 0;

  // The whole 16-bit range: the register is a set of on/off bits or a counter, not a ranged setting.
  bool is_whole_range() const { return minimum == 0 && maximum == 0xFFFF; }
  bool allows(int32_t value) const { return value >= minimum && value <= maximum; }
};

inline Frame build_limits_request(uint8_t address, uint16_t first_register, uint16_t count) {
  Frame frame = {address, functions::LIMITS};
  append_register(frame, first_register);
  append_register(frame, count);
  append_crc(frame);
  return frame;
}

// The whole size of a limits answer once its byte count arrived, 0 before: laid out like a read answer.
inline size_t limits_answer_size(const Frame &partial) { return read_answer_size(partial); }

// Reads the limits of `count` registers into `limits`. The minimum is signed. The maximum is signed only
// when the minimum is below zero: a setting from 0 can reach 50000.
inline bool parse_limits_answer(const Frame &answer, uint8_t address, uint16_t count,
                                std::vector<RegisterLimits> &limits) {
  const size_t data_size = static_cast<size_t>(count) * LIMITS_BYTES_PER_REGISTER;
  const bool is_expected = answer.size() == READ_ANSWER_HEADER_SIZE + data_size + CRC_SIZE && has_valid_crc(answer) &&
                           answer[0] == address &&
                           answer[1] == functions::LIMITS && answer[2] == data_size;
  if (!is_expected) {
    return false;
  }
  limits.clear();
  limits.reserve(count);
  for (size_t index = 0; index < count; index++) {
    const uint8_t *entry = &answer[READ_ANSWER_HEADER_SIZE + index * LIMITS_BYTES_PER_REGISTER];
    const uint16_t raw_minimum = static_cast<uint16_t>(entry[0] << 8 | entry[1]);
    const uint16_t raw_maximum = static_cast<uint16_t>(entry[2] << 8 | entry[3]);
    RegisterLimits register_limits;
    register_limits.minimum = static_cast<int16_t>(raw_minimum);
    register_limits.maximum = register_limits.minimum < 0 ? static_cast<int16_t>(raw_maximum) : raw_maximum;
    register_limits.step = entry[4];
    limits.push_back(register_limits);
  }
  return true;
}

// CLEAR ALARM

inline Frame build_clear_alarm_request(uint8_t address) {
  Frame frame = {address, functions::CLEAR_ALARM};
  append_crc(frame);
  return frame;
}

inline bool is_clear_alarm_answer(const Frame &answer, uint8_t address) {
  return answer.size() == CLEAR_ALARM_ANSWER_SIZE && has_valid_crc(answer) && answer[0] == address &&
         answer[1] == functions::CLEAR_ALARM;
}

// COMMANDS

// True for any valid answer to a 0x43 request, the short one included. The short answer 01 43 came for a
// chrono program the stove refused, and for "pellet loading off", which it carried out all the same.
inline bool is_command_answer(const Frame &answer, uint8_t address) {
  return has_valid_crc(answer) && answer[0] == address && answer[1] == functions::COMMAND;
}

// Starts or stops a motor run: `group` is command_groups::PELLET_FEEDER or FUMES_EXTRACTOR.
inline Frame build_motor_request(uint8_t address, uint8_t group, bool is_on) {
  Frame frame = {address, functions::COMMAND, group, static_cast<uint8_t>(is_on ? 1 : 0), 0, 0, 0, 0};
  append_crc(frame);
  return frame;
}

// The clock write of `time`, a Unix timestamp shifted to local time, as a Ceza Wi-Fi board sends it. Which clock
// it sets is not found.
inline Frame build_set_clock_request(uint8_t address, uint32_t time) {
  Frame frame = {address, functions::COMMAND, command_groups::CLOCK_AND_CHRONO, chrono_operations::SET_CLOCK,
                 static_cast<uint8_t>(time >> 24), static_cast<uint8_t>(time >> 16),
                 static_cast<uint8_t>(time >> 8), static_cast<uint8_t>(time)};
  append_crc(frame);
  return frame;
}

inline bool is_set_clock_answer(const Frame &answer, uint8_t address) {
  return answer.size() == CHRONO_ANSWER_HEADER_SIZE + CRC_SIZE && is_command_answer(answer, address) &&
         answer[2] == command_groups::CLOCK_AND_CHRONO && answer[3] == chrono_operations::SET_CLOCK;
}

// CHRONO

// One of the stove's six chrono programs, as it travels: 7 bytes in this order.
struct ChronoProgram {
  uint8_t index = 0;                // 0 to 5
  uint8_t start_quarter_hours = 0;  // from 00:00; 26 is 06:30
  uint8_t stop_quarter_hours = 0;
  uint8_t room_temperature = 0;     // °C
  uint8_t heating_temperature = 0;  // °C, for a stove that heats water
  uint8_t power_level = 0;
  uint8_t days = 0;                 // bit 0 Sunday to bit 6 Saturday

  // The stove refuses a program whose start is not before its stop.
  bool has_valid_times() const { return start_quarter_hours < stop_quarter_hours; }

  bool operator==(const ChronoProgram &other) const {
    return index == other.index && start_quarter_hours == other.start_quarter_hours &&
           stop_quarter_hours == other.stop_quarter_hours && room_temperature == other.room_temperature &&
           heating_temperature == other.heating_temperature && power_level == other.power_level &&
           days == other.days;
  }
};

using ChronoPrograms = std::array<ChronoProgram, CHRONO_PROGRAM_COUNT>;

inline Frame build_read_chrono_request(uint8_t address) {
  Frame frame = {address, functions::COMMAND, command_groups::CLOCK_AND_CHRONO, chrono_operations::READ_PROGRAMS,
                 0};
  append_crc(frame);
  return frame;
}

inline Frame build_read_chrono_state_request(uint8_t address) {
  Frame frame = {address, functions::COMMAND, command_groups::CLOCK_AND_CHRONO, chrono_operations::READ_STATE, 0};
  append_crc(frame);
  return frame;
}

inline bool parse_chrono_answer(const Frame &answer, uint8_t address, ChronoPrograms &programs) {
  // One byte follows the six records; its meaning is not known.
  const size_t expected_size = CHRONO_ANSWER_HEADER_SIZE + CHRONO_PROGRAM_COUNT * CHRONO_RECORD_SIZE + 1 + CRC_SIZE;
  const bool is_expected = answer.size() == expected_size && is_command_answer(answer, address) &&
                           answer[2] == command_groups::CLOCK_AND_CHRONO &&
                           answer[3] == chrono_operations::READ_PROGRAMS;
  if (!is_expected) {
    return false;
  }
  for (size_t slot = 0; slot < CHRONO_PROGRAM_COUNT; slot++) {
    const uint8_t *record = &answer[CHRONO_ANSWER_HEADER_SIZE + slot * CHRONO_RECORD_SIZE];
    programs[slot] = {record[0], record[1], record[2], record[3], record[4], record[5], record[6]};
  }
  return true;
}

inline Frame build_write_chrono_request(uint8_t address, const ChronoProgram &program) {
  Frame frame = {address,
                 functions::COMMAND,
                 command_groups::CLOCK_AND_CHRONO,
                 chrono_operations::WRITE_PROGRAM,
                 program.index,
                 program.start_quarter_hours,
                 program.stop_quarter_hours,
                 program.room_temperature,
                 program.heating_temperature,
                 program.power_level,
                 program.days};
  append_crc(frame);
  return frame;
}

inline bool is_write_chrono_answer(const Frame &answer, uint8_t address, uint8_t index) {
  return answer.size() == CHRONO_ANSWER_HEADER_SIZE + 1 + CRC_SIZE && is_command_answer(answer, address) &&
         answer[2] == command_groups::CLOCK_AND_CHRONO && answer[3] == chrono_operations::WRITE_PROGRAM &&
         answer[4] == index;
}

}  // namespace ceza_modbus
