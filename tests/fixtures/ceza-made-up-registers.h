// A test table of no real controller; E001 sits in another register than in the Ph2 table. Data only.
// Row: code, where, first register, registers, bit, scale, type, how it is written. Sorted by code.
// clang-format off
#pragma once

#include "ceza-bus.h"
#include "ceza-register-table.h"
#include "ceza-stove.h"

namespace ceza_modbus {
namespace made_up {

inline constexpr RegisterBlock POLL_BLOCKS[] = {
    {RegisterKind::HOLDING_REGISTER, 0x0100, 8},
    {RegisterKind::INPUT_REGISTER, 0x0000, 16},
};

inline constexpr RegisterBlock LIMIT_BLOCKS[] = {
    {RegisterKind::HOLDING_REGISTER, 0x0100, 8},
};

inline constexpr BusProfile BUS_PROFILE = {
    .address = 1,
    .poll_blocks = POLL_BLOCKS,
    .poll_block_count = sizeof(POLL_BLOCKS) / sizeof(POLL_BLOCKS[0]),
    .limit_blocks = LIMIT_BLOCKS,
    .limit_block_count = sizeof(LIMIT_BLOCKS) / sizeof(LIMIT_BLOCKS[0]),
    .board_info = {
        .state_register = 0x0200,
        .state_value = 0x0011,
        .signal_register = 0x0201,
        .ip_address_register = 0x0202,
        .ssid_register = 0x0204,
        .ssid_register_count = 4,
    },
    .password_registers = {RegisterKind::INPUT_REGISTER, 0x000E, 2},
    .polls_chrono = false,
    .stove_clock_registers = {RegisterKind::INPUT_REGISTER, 0x0000, 0},
    .stove_clock_note = "",
};

inline constexpr CodeRow ROWS[] = {
    {"D002", ValueLocation::INPUT_REGISTER, 0x0000, 4, NO_BIT, 0, ValueType::VERSION, WriteMethod::NONE},
    {"D006", ValueLocation::INPUT_REGISTER, 0x0004, 1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::NONE},
    {"D009", ValueLocation::INPUT_REGISTER, 0x0005, 1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::NONE},
    {"D012", ValueLocation::INPUT_REGISTER, 0x0006, 1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::CLEAR_ALARM},
    {"D100", ValueLocation::INPUT_REGISTER, 0x0007, 1, 5, 0, ValueType::BIT, WriteMethod::PELLET_LOADING},
    {"D104", ValueLocation::INPUT_REGISTER, 0x0007, 1, 1, 0, ValueType::BIT, WriteMethod::BURNER_CLEANING},
    {"D508", ValueLocation::INPUT_REGISTER, 0x0008, 1, NO_BIT, 2, ValueType::UNSIGNED, WriteMethod::NONE},
    {"E001", ValueLocation::HOLDING_REGISTER, 0x0100, 1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::REGISTER},
    {"E600", ValueLocation::HOLDING_REGISTER, 0x0101, 1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::REGISTER},
    {"E601", ValueLocation::HOLDING_REGISTER, 0x0102, 1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::REGISTER},
    {"F000", ValueLocation::HOLDING_REGISTER, 0x0103, 1, 0, 0, ValueType::BIT, WriteMethod::REGISTER},
    {"F001", ValueLocation::HOLDING_REGISTER, 0x0104, 1, 0, 0, ValueType::BIT, WriteMethod::REGISTER},
    {"F003", ValueLocation::HOLDING_REGISTER, 0x0105, 1, 2, 0, ValueType::BIT, WriteMethod::REGISTER},
    {"F004", ValueLocation::HOLDING_REGISTER, 0x0104, 1, 1, 0, ValueType::BIT, WriteMethod::REGISTER},
};

inline constexpr const char *FIRMWARE_CODES[] = {"000000_00"};

inline constexpr CodeTable CODE_TABLE = {
    "Made-up",
    FIRMWARE_CODES,
    sizeof(FIRMWARE_CODES) / sizeof(FIRMWARE_CODES[0]),
    ROWS,
    sizeof(ROWS) / sizeof(ROWS[0]),
};

inline constexpr AlarmText ALARM_TEXTS[] = {
    {1, "Made-up alarm"},
};

inline constexpr StoveProfile STOVE_PROFILE = {
    .state_off = 0,
    .state_igniting = 6,
    .state_on = 7,
    .state_extinguishing = 8,
    .state_failure = 9,
    .motor_run_logic_state = 20,
    .alarm_texts = ALARM_TEXTS,
    .alarm_text_count = sizeof(ALARM_TEXTS) / sizeof(ALARM_TEXTS[0]),
};

}  // namespace made_up

inline const BusProfile &bus_profile() { return made_up::BUS_PROFILE; }
inline const CodeTable &code_table() { return made_up::CODE_TABLE; }
inline const StoveProfile &stove_profile() { return made_up::STOVE_PROFILE; }

}  // namespace ceza_modbus
