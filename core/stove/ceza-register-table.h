// What a register table is: one row per Ceza code, saying where the stove keeps the code's value and how to
// read and write it. The tables themselves are data, one file per controller family, in tables/. This file
// holds the row format and the conversions between a code's value and its registers. Platform-independent C++.
//
// A Ceza code is a letter and three digits, such as E001. Scale: register value = code value x scale.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ceza_modbus {

// Where a code's value is kept.
enum class ValueLocation : uint8_t {
  HOLDING,  // holding registers: settings
  INPUT,    // input registers: readings
  CHRONO,   // one of the six chrono programs
};

enum class ValueType : uint8_t {
  UNSIGNED,       // one register, 0 to 65535; for CHRONO one byte
  SIGNED,         // one register, two's complement
  BIT,            // one bit of a register; for CHRONO one bit of the days byte
  UNSIGNED_32,    // two registers, high word first
  TEXT,           // two characters per register, low byte first
  VERSION,        // four registers, one number each: 48, 6, 11, 6 reads "480611_06"
  HEX,            // each register as four hex digits: 0x3030, 0x0001 reads "30300001"
  IP_ADDRESS,     // two registers, the four numbers with the low byte first
  QUARTER_HOURS,  // a time of day in quarter hours from 00:00; the code's value is in minutes
};

// How a code is written.
enum class WriteMethod : uint8_t {
  NONE,             // read only
  REGISTER,         // function 0x10 on its holding register, or on one bit of it
  CLEAR_ALARM,      // function 0x42
  PELLET_LOADING,   // function 0x43, group 0x05
  FUMES_EXTRACTOR,  // function 0x43, group 0x06
  CHRONO,           // function 0x43, group 0x13: the whole program is written
};

// How sure the row is. Every row was measured on one stove.
enum class Certainty : uint8_t {
  CONFIRMED,      // seen changing with the code, or one register only fits its value and limits
  LIKELY,         // fits by value or time, not proven
  ORDER_ASSUMED,  // a group of codes fits a group of registers; the order inside the group is assumed
};

constexpr uint8_t NO_BIT = 0xFF;
// The most registers one row spans.
constexpr size_t ROW_REGISTERS_MAX = 8;

struct CodeRow {
  const char *code;
  ValueLocation location;
  uint16_t address;  // the first register; for CHRONO the program, 0 to 5
  uint8_t count;     // registers; for CHRONO the byte of the program's record, 1 to 6
  uint8_t bit;       // for BIT, else NO_BIT
  uint16_t scale;    // for UNSIGNED and SIGNED, else 0
  ValueType type;
  WriteMethod write;
  Certainty certainty;
};

// The rows of one controller family, sorted by code.
struct CodeTable {
  const char *family;
  const CodeRow *rows;
  size_t row_count;
};

// The table in use. Defined by the table file the device includes, from tables/.
inline const CodeTable &code_table();

// The row of a code, or nullptr.
inline const CodeRow *find_code(const CodeTable &table, const char *code) {
  size_t low = 0;
  size_t high = table.row_count;
  while (low < high) {
    const size_t middle = low + (high - low) / 2;
    const int order = std::strcmp(table.rows[middle].code, code);
    if (order == 0) {
      return &table.rows[middle];
    }
    if (order < 0) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  return nullptr;
}

inline bool is_numeric(const CodeRow &row) {
  return row.type == ValueType::UNSIGNED || row.type == ValueType::SIGNED || row.type == ValueType::BIT ||
         row.type == ValueType::UNSIGNED_32 || row.type == ValueType::QUARTER_HOURS;
}

constexpr float MINUTES_PER_QUARTER_HOUR = 15.0f;

// The fewest decimals that show every step of a scale: 0 for 1, 1 for 2 and 10, 2 for 20.
inline int decimals_of_scale(uint16_t scale) {
  int decimals = 0;
  uint32_t power_of_ten = 1;
  while (scale != 0 && power_of_ten % scale != 0 && decimals < 3) {
    power_of_ten *= 10;
    decimals += 1;
  }
  return decimals;
}

// Formats a number with the given decimals.
inline std::string format_number(float number, int decimals) {
  char text[24];
  std::snprintf(text, sizeof(text), "%.*f", decimals, static_cast<double>(number));
  return text;
}

// DECODING
// `registers` holds the row's registers as read, row.count of them; for CHRONO one value, the row's byte.

// The code's value as a number. NAN for a row that is not numeric.
inline float decode_number(const CodeRow &row, const uint16_t *registers) {
  switch (row.type) {
    case ValueType::UNSIGNED:
      return static_cast<float>(registers[0]) / static_cast<float>(row.scale);
    case ValueType::SIGNED:
      return static_cast<float>(static_cast<int16_t>(registers[0])) / static_cast<float>(row.scale);
    case ValueType::BIT:
      return (registers[0] >> row.bit) & 1 ? 1.0f : 0.0f;
    case ValueType::UNSIGNED_32:
      return static_cast<float>(static_cast<uint32_t>(registers[0]) << 16 | registers[1]);
    case ValueType::QUARTER_HOURS:
      return static_cast<float>(registers[0]) * MINUTES_PER_QUARTER_HOUR;
    default:
      return NAN;
  }
}

// The code's value as text: a number with the decimals of its scale, a time as HH:MM, or the row's text.
inline std::string decode_text(const CodeRow &row, const uint16_t *registers) {
  char text[2 * ROW_REGISTERS_MAX * 2 + 1];
  switch (row.type) {
    case ValueType::UNSIGNED:
    case ValueType::SIGNED:
      return format_number(decode_number(row, registers), decimals_of_scale(row.scale));
    case ValueType::BIT:
    case ValueType::UNSIGNED_32:
      return format_number(decode_number(row, registers), 0);
    case ValueType::QUARTER_HOURS:
      std::snprintf(text, sizeof(text), "%02u:%02u", registers[0] / 4u, registers[0] % 4u * 15u);
      return text;
    case ValueType::TEXT: {
      std::string characters;
      for (size_t index = 0; index < row.count; index++) {
        characters += static_cast<char>(registers[index] & 0xFF);
        characters += static_cast<char>(registers[index] >> 8);
      }
      const size_t end = characters.find('\0');
      if (end != std::string::npos) {
        characters.resize(end);
      }
      const size_t last = characters.find_last_not_of(' ');
      characters.resize(last == std::string::npos ? 0 : last + 1);
      const size_t first = characters.find_first_not_of(' ');
      return first == std::string::npos ? std::string() : characters.substr(first);
    }
    case ValueType::VERSION:
      std::snprintf(text, sizeof(text), "%02u%02u%02u_%02u", registers[0], registers[1], registers[2], registers[3]);
      return text;
    case ValueType::HEX: {
      std::string digits;
      for (size_t index = 0; index < row.count; index++) {
        std::snprintf(text, sizeof(text), "%04x", registers[index]);
        digits += text;
      }
      return digits;
    }
    case ValueType::IP_ADDRESS:
      std::snprintf(text, sizeof(text), "%u.%u.%u.%u", registers[0] & 0xFFu, registers[0] >> 8, registers[1] & 0xFFu,
                    registers[1] >> 8);
      return text;
  }
  return std::string();
}

// ENCODING

// The registers that hold `value` for a row of whole registers, rounded to the nearest step of its scale.
// False for a row that is not a number of whole registers, or a value its registers cannot hold.
inline bool encode_number(const CodeRow &row, float value, std::vector<uint16_t> &registers) {
  if (std::isnan(value)) {
    return false;
  }
  registers.clear();
  if (row.type == ValueType::UNSIGNED_32) {
    if (value < 0.0f || value > 4294967040.0f) {
      return false;
    }
    const uint32_t whole = static_cast<uint32_t>(std::llround(value));
    registers.push_back(static_cast<uint16_t>(whole >> 16));
    registers.push_back(static_cast<uint16_t>(whole & 0xFFFF));
    return true;
  }
  if (row.type == ValueType::QUARTER_HOURS) {
    const long quarter_hours = std::lround(value / MINUTES_PER_QUARTER_HOUR);
    if (quarter_hours < 0 || quarter_hours > 96) {
      return false;
    }
    registers.push_back(static_cast<uint16_t>(quarter_hours));
    return true;
  }
  if (row.type != ValueType::UNSIGNED && row.type != ValueType::SIGNED) {
    return false;
  }
  const long raw = std::lround(value * static_cast<float>(row.scale));
  const bool is_signed = row.type == ValueType::SIGNED;
  if (raw < (is_signed ? -32768 : 0) || raw > (is_signed ? 32767 : 65535)) {
    return false;
  }
  registers.push_back(static_cast<uint16_t>(raw));
  return true;
}

// A register's value as the number its limits are compared with: signed for a SIGNED row.
inline int32_t limit_value(const CodeRow &row, uint16_t raw) {
  return row.type == ValueType::SIGNED ? static_cast<int16_t>(raw) : raw;
}

}  // namespace ceza_modbus
