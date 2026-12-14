// Modbus RTU frames: the checksum, the requests a master sends and the answers it gets, for the functions a
// Ceza stove controller uses (0x03, 0x04, 0x10). Platform-independent C++, so it also builds and runs on a host.
//
// Frame: address, function, data, then a 2-byte CRC-16, low byte first. A register is 16 bits, high byte first.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ceza_modbus {

using Frame = std::vector<uint8_t>;

namespace functions {
constexpr uint8_t READ_HOLDING_REGISTERS = 0x03;
constexpr uint8_t READ_INPUT_REGISTERS = 0x04;
constexpr uint8_t WRITE_REGISTERS = 0x10;
}  // namespace functions

// Set in the function byte of an answer that refuses the request; one exception code follows.
constexpr uint8_t EXCEPTION_FLAG = 0x80;
// Address, function and CRC: no frame is shorter.
constexpr size_t FRAME_MIN_SIZE = 4;
constexpr size_t CRC_SIZE = 2;
// Address, function and the byte count that starts a read answer.
constexpr size_t READ_ANSWER_HEADER_SIZE = 3;
// Address, function, first register, count and CRC.
constexpr size_t WRITE_ANSWER_SIZE = 8;
// Address, function with EXCEPTION_FLAG, exception code and CRC.
constexpr size_t EXCEPTION_ANSWER_SIZE = 5;
// The most registers one read request may carry.
constexpr uint16_t READ_REGISTERS_MAX = 125;

inline uint16_t crc16(const uint8_t *data, size_t size) {
  uint16_t crc = 0xFFFF;
  for (size_t index = 0; index < size; index++) {
    crc ^= data[index];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
  }
  return crc;
}

inline void append_crc(Frame &frame) {
  const uint16_t crc = crc16(frame.data(), frame.size());
  frame.push_back(static_cast<uint8_t>(crc & 0xFF));
  frame.push_back(static_cast<uint8_t>(crc >> 8));
}

inline bool has_valid_crc(const Frame &frame) {
  if (frame.size() < FRAME_MIN_SIZE) {
    return false;
  }
  const size_t data_size = frame.size() - CRC_SIZE;
  const uint16_t received = frame[data_size] | (frame[data_size + 1] << 8);
  return crc16(frame.data(), data_size) == received;
}

inline void append_register(Frame &frame, uint16_t value) {
  frame.push_back(static_cast<uint8_t>(value >> 8));
  frame.push_back(static_cast<uint8_t>(value & 0xFF));
}

// REQUESTS

// A read of `count` registers from `first_register`; `function` is READ_HOLDING_REGISTERS or READ_INPUT_REGISTERS.
inline Frame build_read_request(uint8_t address, uint8_t function, uint16_t first_register, uint16_t count) {
  Frame frame = {address, function};
  append_register(frame, first_register);
  append_register(frame, count);
  append_crc(frame);
  return frame;
}

// A write of `values` to the holding registers from `first_register`.
inline Frame build_write_request(uint8_t address, uint16_t first_register, const std::vector<uint16_t> &values) {
  Frame frame = {address, functions::WRITE_REGISTERS};
  append_register(frame, first_register);
  append_register(frame, static_cast<uint16_t>(values.size()));
  frame.push_back(static_cast<uint8_t>(values.size() * 2));
  for (const uint16_t value : values) {
    append_register(frame, value);
  }
  append_crc(frame);
  return frame;
}

// ANSWERS

// True for an answer that refuses the request: the function byte carries EXCEPTION_FLAG.
inline bool is_exception_answer(const Frame &answer) {
  return answer.size() >= FRAME_MIN_SIZE && (answer[1] & EXCEPTION_FLAG) != 0;
}

// The exception code of an exception answer.
inline uint8_t exception_code(const Frame &answer) { return answer.size() >= FRAME_MIN_SIZE ? answer[2] : 0; }

// The whole size of a read answer once its byte count arrived, 0 before.
inline size_t read_answer_size(const Frame &partial) {
  return partial.size() >= READ_ANSWER_HEADER_SIZE ? READ_ANSWER_HEADER_SIZE + partial[2] + CRC_SIZE : 0;
}

// Reads the registers of a read answer into `values`. False when the answer is not a valid answer to a read
// of `count` registers with `function` from the device at `address`.
inline bool parse_read_answer(const Frame &answer, uint8_t address, uint8_t function, uint16_t count,
                              std::vector<uint16_t> &values) {
  const size_t expected_size = READ_ANSWER_HEADER_SIZE + static_cast<size_t>(count) * 2 + CRC_SIZE;
  const bool is_expected = answer.size() == expected_size && has_valid_crc(answer) && answer[0] == address &&
                           answer[1] == function && answer[2] == count * 2;
  if (!is_expected) {
    return false;
  }
  values.clear();
  values.reserve(count);
  for (size_t index = 0; index < count; index++) {
    const size_t high = READ_ANSWER_HEADER_SIZE + index * 2;
    values.push_back(static_cast<uint16_t>(answer[high] << 8 | answer[high + 1]));
  }
  return true;
}

// True when the answer acknowledges a write of `count` registers from `first_register`.
inline bool is_write_answer(const Frame &answer, uint8_t address, uint16_t first_register, uint16_t count) {
  return answer.size() == WRITE_ANSWER_SIZE && has_valid_crc(answer) && answer[0] == address &&
         answer[1] == functions::WRITE_REGISTERS && (answer[2] << 8 | answer[3]) == first_register &&
         (answer[4] << 8 | answer[5]) == count;
}

}  // namespace ceza_modbus
