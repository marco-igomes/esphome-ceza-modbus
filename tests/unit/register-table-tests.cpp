// Host tests of ceza-register-table.h and of the table in ceza-ph2-registers.h: the shape
// of every row, finding a code, and the conversions between a code's value and its registers.
#include "test-runner.h"
#include "test-support.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include CEZA_TABLE_HEADER
#include "ceza-register-table.h"

using namespace ceza_modbus;

static CodeRow number_row(ValueType type, uint16_t scale) {
  return {"X000", ValueLocation::HOLDING_REGISTER, 0x0000, 1, NO_BIT, scale, type, WriteMethod::REGISTER};
}

static CodeRow wide_row(ValueType type, uint8_t count) {
  return {"X000", ValueLocation::INPUT_REGISTER, 0x0000, count, NO_BIT, 0, type, WriteMethod::NONE};
}

static bool is_numeric(const CodeRow &row) {
  return row.type == ValueType::UNSIGNED || row.type == ValueType::SIGNED || row.type == ValueType::BIT ||
         row.type == ValueType::UNSIGNED_32 || row.type == ValueType::QUARTER_HOURS;
}

static bool is_inside(const RegisterBlock &block, RegisterKind kind, uint16_t address) {
  return block.kind == kind && address >= block.first_register && address < block.first_register + block.count;
}

// THE TABLE

TEST(the_rows_are_sorted_by_code_with_no_code_twice) {
  const CodeTable &table = code_table();
  CHECK(table.row_count > 0u);
  for (size_t index = 1; index < table.row_count; index++) {
    CHECK(std::strcmp(table.rows[index - 1].code, table.rows[index].code) < 0);
  }
}

TEST(every_code_is_a_letter_and_three_digits) {
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    const char *code = table.rows[index].code;
    CHECK_EQUAL(std::strlen(code), 4u);
    CHECK(code[0] >= 'A' && code[0] <= 'Z');
    for (size_t digit = 1; digit < 4; digit++) {
      CHECK(code[digit] >= '0' && code[digit] <= '9');
    }
  }
}

TEST(every_code_is_found_and_an_unknown_code_is_not) {
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    CHECK(find_code(table, table.rows[index].code) == &table.rows[index]);
  }
  CHECK(find_code(table, "A000") == nullptr);
  CHECK(find_code(table, "Z999") == nullptr);
  CHECK(find_code(table, "E0015") == nullptr);
  CHECK(find_code(table, "") == nullptr);
}

TEST(every_row_has_the_fields_its_type_needs) {
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    const bool is_scaled = row.type == ValueType::UNSIGNED || row.type == ValueType::SIGNED;
    CHECK((row.type == ValueType::BIT) == (row.bit != NO_BIT));
    CHECK(is_scaled == (row.scale != 0));
    CHECK(row.count >= 1 && row.count <= ROW_REGISTERS_MAX);
    if (row.location == ValueLocation::CHRONO) {
      CHECK(row.address < CHRONO_PROGRAM_COUNT);
      CHECK(row.count < CHRONO_RECORD_SIZE);
      CHECK(row.bit == NO_BIT || row.bit < 8);
      CHECK(row.write == WriteMethod::CHRONO);
    } else {
      CHECK(row.bit == NO_BIT || row.bit < 16);
      CHECK(row.write != WriteMethod::CHRONO);
      if (row.type == ValueType::UNSIGNED_32 || row.type == ValueType::IP_ADDRESS) {
        CHECK_EQUAL(row.count, 2);
      }
      if (row.type == ValueType::VERSION) {
        CHECK_EQUAL(row.count, 4);
      }
      if (is_scaled || row.type == ValueType::BIT) {
        CHECK_EQUAL(row.count, 1);
      }
    }
  }
}

TEST(every_register_of_every_row_is_inside_a_poll_block) {
  const CodeTable &table = code_table();
  const BusProfile &profile = bus_profile();
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    if (row.location == ValueLocation::CHRONO) {
      continue;
    }
    const RegisterKind kind = row.location == ValueLocation::HOLDING_REGISTER ? RegisterKind::HOLDING_REGISTER : RegisterKind::INPUT_REGISTER;
    for (uint16_t offset = 0; offset < row.count; offset++) {
      bool is_polled = false;
      for (size_t block = 0; block < profile.poll_block_count; block++) {
        is_polled = is_polled || is_inside(profile.poll_blocks[block], kind, static_cast<uint16_t>(row.address + offset));
      }
      CHECK(is_polled);
    }
  }
}

TEST(every_setting_written_as_a_number_is_inside_a_limit_block) {
  const CodeTable &table = code_table();
  const BusProfile &profile = bus_profile();
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    if (row.write != WriteMethod::REGISTER || row.type == ValueType::BIT) {
      continue;
    }
    bool has_limits = false;
    for (size_t block = 0; block < profile.limit_block_count; block++) {
      has_limits = has_limits || is_inside(profile.limit_blocks[block], RegisterKind::HOLDING_REGISTER, row.address);
    }
    CHECK(has_limits);
  }
}

TEST(only_holding_registers_are_written_as_registers) {
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    if (row.write == WriteMethod::REGISTER) {
      CHECK(row.location == ValueLocation::HOLDING_REGISTER);
      CHECK(is_numeric(row));
    }
  }
}

TEST(the_values_a_ceza_wifi_board_writes_about_itself_are_read_only) {
  const CodeTable &table = code_table();
  const uint16_t board_registers_from = 0x2000;
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    if (row.location == ValueLocation::HOLDING_REGISTER && row.address >= board_registers_from) {
      CHECK(row.write == WriteMethod::NONE);
    }
  }
}

// The board info is written with none of the start checks
TEST(the_board_info_registers_hold_no_start_type_code_and_no_written_row) {
  const BoardInfoRegisters &board_info = bus_profile().board_info;
  // 0 in a table file that leaves .board_info out
  CHECK(board_info.ssid_register_count > 0u);
  const HoldingBits blocks[] = {
      {board_info.state_register, 1, UINT16_MAX},
      {board_info.signal_register, 1, UINT16_MAX},
      {board_info.ip_address_register, IP_ADDRESS_REGISTER_COUNT, UINT16_MAX},
      {board_info.ssid_register, board_info.ssid_register_count, UINT16_MAX},
  };
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    if (!is_start_code(row.code) && row.write == WriteMethod::NONE) {
      continue;
    }
    for (const HoldingBits &block : blocks) {
      const bool is_in_board_info = share_a_bit(holding_bits(row), block);
      if (is_in_board_info) {
        std::fprintf(stderr, "%s: the board info is written to this row's registers\n", row.code);
      }
      CHECK(!is_in_board_info);
    }
  }
}

// The firmware does not refuse a chrono write over a start-type code kept in a chrono program
TEST(no_start_type_code_is_in_a_chrono_program) {
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    const bool is_in_chrono_program = row.location == ValueLocation::CHRONO || row.write == WriteMethod::CHRONO;
    if (is_start_code(row.code) && is_in_chrono_program) {
      std::fprintf(stderr, "%s: a start-type code in a chrono program\n", row.code);
    }
    CHECK(!is_start_code(row.code) || !is_in_chrono_program);
  }
}

TEST(the_technical_menu_password_is_not_in_the_table) {
  CHECK(find_code(code_table(), "C102") == nullptr);
  CHECK(find_code(code_table(), "C103") == nullptr);
  // Where a recording of the stove holds the password, by place, whatever a row is called
  const uint16_t password_registers[] = {0x003E, 0x003F};
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    for (const uint16_t address : password_registers) {
      const bool reads_password = row.location == ValueLocation::INPUT_REGISTER && address >= row.address &&
                                  address < row.address + row.count;
      CHECK(!reads_password);
    }
  }
  // The bus profile keeps each of them out of the logs
  for (const uint16_t address : password_registers) {
    CHECK(overlaps_private_registers(bus_profile(), RegisterKind::INPUT_REGISTER, address, 1));
  }
}

TEST(the_table_lists_its_firmware_codes) {
  const CodeTable &table = code_table();
  CHECK(table.firmware_code_count > 0u);
  CHECK(is_known_firmware(table, "480611_06"));
  CHECK(!is_known_firmware(table, "480611_07"));
  CHECK(!is_known_firmware(table, ""));
}

TEST(a_chrono_row_names_its_program_and_its_byte) {
  const CodeRow *row = find_code(code_table(), "Z352");
  CHECK(row != nullptr);
  CHECK_EQUAL(chrono_program_index(*row), 2);
  CHECK_EQUAL(chrono_byte_index(*row), 2);
}

TEST(the_three_codes_sent_with_their_own_function_are_marked) {
  CHECK(find_code(code_table(), "D012")->write == WriteMethod::CLEAR_ALARM);
  CHECK(find_code(code_table(), "D100")->write == WriteMethod::PELLET_LOADING);
  CHECK(find_code(code_table(), "D104")->write == WriteMethod::BURNER_CLEANING);
}

// The start checks are tied to these three codes, so the firmware refuses another code with their write method
TEST(no_other_code_is_sent_with_the_function_of_the_three) {
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    for (const OwnFunctionCode &own : OWN_FUNCTION_CODES) {
      CHECK(row.write != own.write || std::strcmp(row.code, own.code) == 0);
    }
  }
}

// A stove stop drops a waiting stove start only as a bit write of the same register
TEST(the_stove_power_code_is_one_bit_written_as_a_register) {
  const CodeRow *row = find_code(code_table(), codes::STOVE_POWER);
  CHECK(row != nullptr);
  CHECK(row->type == ValueType::BIT);
  CHECK(row->location == ValueLocation::HOLDING_REGISTER && row->bit != NO_BIT);
  CHECK(row->write == WriteMethod::REGISTER);
}

// The firmware refuses a row that writes a start-type code other than as that code
TEST(the_stove_writes_every_written_row_of_the_table) {
  const CodeTable &table = code_table();
  size_t written_rows = 0;
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    if (row.write == WriteMethod::NONE) {
      continue;
    }
    written_rows += 1;
    const bool is_written =
        is_written_with_the_function_of_its_code(row) && !writes_bits_of_another_start_code(table, row);
    if (!is_written) {
      std::fprintf(stderr, "%s: the firmware refuses to write this row\n", row.code);
    }
    CHECK(is_written);
  }
  CHECK(written_rows > 0);
}

TEST(the_poll_blocks_and_limit_blocks_fit_one_request_each) {
  const BusProfile &profile = bus_profile();
  for (size_t block = 0; block < profile.poll_block_count; block++) {
    CHECK(profile.poll_blocks[block].count <= READ_REGISTERS_MAX);
  }
  for (size_t block = 0; block < profile.limit_block_count; block++) {
    CHECK(profile.limit_blocks[block].count <= LIMITS_REGISTERS_MAX);
    CHECK(profile.limit_blocks[block].kind == RegisterKind::HOLDING_REGISTER);
  }
}

// The profile's first poll block of input registers; none when it has no such block.
static const RegisterBlock *first_input_block(const BusProfile &profile) {
  for (size_t block = 0; block < profile.poll_block_count; block++) {
    if (profile.poll_blocks[block].kind == RegisterKind::INPUT_REGISTER) {
      return &profile.poll_blocks[block];
    }
  }
  return nullptr;
}

TEST(the_first_input_block_holds_the_firmware_code_and_the_codes_a_start_reads) {
  const RegisterBlock *input_block = first_input_block(bus_profile());
  CHECK(input_block != nullptr);
  for (const char *code : {codes::FIRMWARE, codes::LOGIC_STATE, codes::STATE, codes::ALARM, codes::PELLET_LOADING}) {
    const CodeRow *row = find_code(code_table(), code);
    CHECK(row != nullptr);
    for (uint16_t offset = 0; offset < row->count; offset++) {
      CHECK(is_inside(*input_block, register_kind(row->location), static_cast<uint16_t>(row->address + offset)));
    }
  }
}

// A read answer carries no address, so an answer of another input block of the same count would pass for the first's
TEST(no_other_input_block_has_the_count_of_the_first) {
  const BusProfile &profile = bus_profile();
  const RegisterBlock *input_block = first_input_block(profile);
  CHECK(input_block != nullptr);
  for (size_t block = 0; block < profile.poll_block_count; block++) {
    const RegisterBlock &other = profile.poll_blocks[block];
    CHECK(&other == input_block || other.kind != RegisterKind::INPUT_REGISTER || other.count != input_block->count);
  }
}

// The firmware code (D002) enters the register image only from a poll answer
TEST(the_firmware_code_is_an_input_register_or_no_row_writes_it) {
  const CodeTable &table = code_table();
  const CodeRow *firmware = find_code(table, codes::FIRMWARE);
  CHECK(firmware != nullptr);
  bool is_written = false;
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &row = table.rows[index];
    const bool overlaps_firmware = row.location == firmware->location &&
                                   row.address < firmware->address + firmware->count &&
                                   firmware->address < row.address + row.count;
    is_written = is_written || (row.write != WriteMethod::NONE && overlaps_firmware);
  }
  CHECK(firmware->location == ValueLocation::INPUT_REGISTER || !is_written);
}

// DECODING

TEST(an_unsigned_register_is_divided_by_its_scale) {
  const uint16_t registers[] = {42};
  CHECK_EQUAL(decode_number(number_row(ValueType::UNSIGNED, 2), registers), 21.0f);
  CHECK_TEXT(decode_text(number_row(ValueType::UNSIGNED, 2), registers), "21.0");
  CHECK_TEXT(decode_text(number_row(ValueType::UNSIGNED, 1), registers), "42");
  CHECK_TEXT(decode_text(number_row(ValueType::UNSIGNED, 20), registers), "2.10");
}

TEST(an_unsigned_register_above_32767_stays_positive) {
  const uint16_t registers[] = {50000};
  CHECK_EQUAL(decode_number(number_row(ValueType::UNSIGNED, 1), registers), 50000.0f);
}

TEST(a_signed_register_is_read_as_twos_complement) {
  const uint16_t registers[] = {0xFFF8};
  CHECK_EQUAL(decode_number(number_row(ValueType::SIGNED, 1), registers), -8.0f);
  CHECK_TEXT(decode_text(number_row(ValueType::SIGNED, 1), registers), "-8");
}

TEST(a_bit_reads_one_bit_of_its_register) {
  CodeRow row = number_row(ValueType::BIT, 0);
  row.bit = 5;
  const uint16_t set[] = {0x2163};
  const uint16_t clear[] = {0x2143};
  CHECK_EQUAL(decode_number(row, set), 1.0f);
  CHECK_EQUAL(decode_number(row, clear), 0.0f);
  CHECK_TEXT(decode_text(row, set), "1");
}

TEST(two_registers_read_as_one_number_high_word_first) {
  const uint16_t registers[] = {0x0001, 0x2168};
  CHECK_EQUAL(decode_number(wide_row(ValueType::UNSIGNED_32, 2), registers), 65536.0f + 8552.0f);
  CHECK_TEXT(decode_text(wide_row(ValueType::UNSIGNED_32, 2), registers), "74088");
}

TEST(text_reads_two_characters_per_register_low_byte_first_and_is_trimmed) {
  const uint16_t registers[] = {0x2020, 0x2020, 0x4220, 0x4152, 0x444E, 0x2020, 0x2020, 0x2020};
  CHECK_TEXT(decode_text(wide_row(ValueType::TEXT, 8), registers), "BRAND");
  const uint16_t padded[] = {0x4241, 0x0043, 0x4444};
  CHECK_TEXT(decode_text(wide_row(ValueType::TEXT, 3), padded), "ABC");
  const uint16_t blank[] = {0x2020, 0x2020};
  CHECK_TEXT(decode_text(wide_row(ValueType::TEXT, 2), blank), "");
}

TEST(a_version_reads_four_numbers) {
  const uint16_t registers[] = {48, 6, 11, 6};
  CHECK_TEXT(decode_text(wide_row(ValueType::VERSION, 4), registers), "480611_06");
}

TEST(hex_reads_each_register_as_four_digits) {
  const uint16_t registers[] = {0x3030, 0x0001};
  CHECK_TEXT(decode_text(wide_row(ValueType::HEX, 2), registers), "30300001");
}

TEST(an_ip_address_reads_its_four_numbers_low_byte_first) {
  const uint16_t registers[] = {0x00C0, 0x0A02};
  CHECK_TEXT(decode_text(wide_row(ValueType::IP_ADDRESS, 2), registers), "192.0.2.10");
}

TEST(quarter_hours_read_as_minutes_and_as_a_time_of_day) {
  CodeRow row = number_row(ValueType::QUARTER_HOURS, 0);
  const uint16_t registers[] = {26};
  CHECK_EQUAL(decode_number(row, registers), 390.0f);
  CHECK_TEXT(decode_text(row, registers), "06:30");
}

TEST(a_row_that_is_not_a_number_decodes_to_not_a_number) {
  const uint16_t registers[] = {48, 6, 11, 6};
  CHECK(std::isnan(decode_number(wide_row(ValueType::VERSION, 4), registers)));
  CHECK(std::isnan(decode_number(wide_row(ValueType::TEXT, 4), registers)));
  CHECK(!is_numeric(wide_row(ValueType::TEXT, 4)));
  CHECK(is_numeric(number_row(ValueType::SIGNED, 1)));
}

TEST(the_decimals_of_a_scale_show_every_step) {
  CHECK_EQUAL(decimals_of_scale(1), 0);
  CHECK_EQUAL(decimals_of_scale(2), 1);
  CHECK_EQUAL(decimals_of_scale(10), 1);
  CHECK_EQUAL(decimals_of_scale(20), 2);
  CHECK_EQUAL(decimals_of_scale(100), 2);
  CHECK_EQUAL(decimals_of_scale(0), 0);
}

TEST(a_scale_that_divides_no_power_of_ten_shows_three_decimals) {
  CHECK_EQUAL(decimals_of_scale(3), 3);
  CHECK_EQUAL(decimals_of_scale(7), 3);
  CHECK_TEXT(format_number(1.0f / 3.0f, decimals_of_scale(3)), "0.333");
}

// A value with no name in ValueType, as a table row with a type the decoders do not handle holds it.
constexpr ValueType UNHANDLED_VALUE_TYPE = static_cast<ValueType>(0xFE);

TEST(a_row_of_a_type_the_decoders_do_not_handle_reads_as_no_number_and_no_text) {
  const uint16_t registers[] = {21, 0, 0, 0};
  const CodeRow row = number_row(UNHANDLED_VALUE_TYPE, 1);
  CHECK(std::isnan(decode_number(row, registers)));
  CHECK_TEXT(decode_text(row, registers), "");
  std::vector<uint16_t> encoded;
  CHECK(!encode_number(row, 21.0f, encoded));
}

TEST(a_text_or_hex_row_of_more_registers_than_a_row_may_span_decodes_only_the_first_eight) {
  const uint8_t too_many = ROW_REGISTERS_MAX + 1;
  // The ninth value would show as "ZZ" or "5a5a" if it were read
  const uint16_t text_with_ninth[] = {0x4241, 0x4443, 0x4645, 0x4847, 0x4A49, 0x4C4B, 0x4E4D, 0x504F, 0x5A5A};
  CHECK_TEXT(decode_text(wide_row(ValueType::TEXT, too_many), text_with_ninth), "ABCDEFGHIJKLMNOP");
  const uint16_t hex_with_ninth[] = {1, 2, 3, 4, 5, 6, 7, 8, 0x5A5A};
  CHECK_TEXT(decode_text(wide_row(ValueType::HEX, too_many), hex_with_ninth), "00010002000300040005000600070008");
  // A buffer of exactly ROW_REGISTERS_MAX, the size the callers pass
  uint16_t buffer[ROW_REGISTERS_MAX];
  std::copy(text_with_ninth, text_with_ninth + ROW_REGISTERS_MAX, buffer);
  CHECK_TEXT(decode_text(wide_row(ValueType::TEXT, too_many), buffer), "ABCDEFGHIJKLMNOP");
  std::copy(hex_with_ninth, hex_with_ninth + ROW_REGISTERS_MAX, buffer);
  CHECK_TEXT(decode_text(wide_row(ValueType::HEX, too_many), buffer), "00010002000300040005000600070008");
}

// ENCODING

TEST(a_number_is_multiplied_by_its_scale) {
  std::vector<uint16_t> registers;
  CHECK(encode_number(number_row(ValueType::UNSIGNED, 2), 21.5f, registers));
  CHECK_EQUAL(registers.size(), 1u);
  CHECK_EQUAL(registers[0], 43);
  CHECK(encode_number(number_row(ValueType::UNSIGNED, 10), 21.3f, registers));
  CHECK_EQUAL(registers[0], 213);
}

TEST(a_number_between_two_steps_of_its_scale_is_not_encoded) {
  std::vector<uint16_t> registers;
  CHECK(!encode_number(number_row(ValueType::UNSIGNED, 1), 21.5f, registers));
  CHECK(!encode_number(number_row(ValueType::UNSIGNED, 1), 21.6f, registers));
  CHECK(!encode_number(number_row(ValueType::SIGNED, 1), -2.5f, registers));
  CHECK(!encode_number(number_row(ValueType::UNSIGNED, 2), 21.25f, registers));
  CHECK(!encode_number(wide_row(ValueType::UNSIGNED_32, 2), 8552.5f, registers));
}

TEST(a_negative_number_is_encoded_as_twos_complement) {
  std::vector<uint16_t> registers;
  CHECK(encode_number(number_row(ValueType::SIGNED, 1), -7.0f, registers));
  CHECK_EQUAL(registers[0], 0xFFF9);
}

TEST(a_number_its_register_cannot_hold_is_not_encoded) {
  std::vector<uint16_t> registers;
  CHECK(!encode_number(number_row(ValueType::UNSIGNED, 1), -1.0f, registers));
  CHECK(!encode_number(number_row(ValueType::UNSIGNED, 1), 65536.0f, registers));
  CHECK(!encode_number(number_row(ValueType::UNSIGNED, 20), 4000.0f, registers));
  CHECK(!encode_number(number_row(ValueType::SIGNED, 1), 40000.0f, registers));
  CHECK(!encode_number(number_row(ValueType::SIGNED, 1), -40000.0f, registers));
  CHECK(!encode_number(number_row(ValueType::UNSIGNED, 1), NAN, registers));
  CHECK(encode_number(number_row(ValueType::UNSIGNED, 1), 65535.0f, registers));
}

TEST(infinity_and_a_value_past_any_register_are_not_encoded) {
  std::vector<uint16_t> registers;
  const ValueType types[] = {ValueType::UNSIGNED, ValueType::SIGNED, ValueType::UNSIGNED_32, ValueType::QUARTER_HOURS};
  for (const ValueType type : types) {
    const CodeRow row = type == ValueType::UNSIGNED_32 ? wide_row(type, 2) : number_row(type, 1);
    CHECK(!encode_number(row, INFINITY, registers));
    CHECK(!encode_number(row, -INFINITY, registers));
    CHECK(!encode_number(row, 1e30f, registers));
    CHECK(!encode_number(row, -1e30f, registers));
  }
}

TEST(a_two_register_number_is_split_high_word_first) {
  std::vector<uint16_t> registers;
  CHECK(encode_number(wide_row(ValueType::UNSIGNED_32, 2), 8552.0f, registers));
  CHECK_EQUAL(registers.size(), 2u);
  CHECK_EQUAL(registers[0], 0x0000);
  CHECK_EQUAL(registers[1], 0x2168);
  CHECK(encode_number(wide_row(ValueType::UNSIGNED_32, 2), 74088.0f, registers));
  CHECK_EQUAL(registers[0], 0x0001);
  CHECK_EQUAL(registers[1], 0x2168);
  CHECK(!encode_number(wide_row(ValueType::UNSIGNED_32, 2), -1.0f, registers));
}

TEST(a_value_whose_scaled_form_is_past_any_float_is_not_encoded) {
  std::vector<uint16_t> registers;
  CHECK(!encode_number(number_row(ValueType::UNSIGNED, 10), 3e38f, registers));
  CHECK(!encode_number(number_row(ValueType::SIGNED, 10), -3e38f, registers));
}

TEST(minutes_that_round_to_a_quarter_hour_outside_the_day_are_not_encoded) {
  std::vector<uint16_t> registers;
  CHECK(!encode_number(number_row(ValueType::QUARTER_HOURS, 0), -10.0f, registers));
  CHECK(!encode_number(number_row(ValueType::QUARTER_HOURS, 0), 1450.0f, registers));
  CHECK(encode_number(number_row(ValueType::QUARTER_HOURS, 0), -5.0f, registers));
  CHECK_EQUAL(registers[0], 0);
}

TEST(minutes_are_encoded_as_quarter_hours) {
  std::vector<uint16_t> registers;
  CHECK(encode_number(number_row(ValueType::QUARTER_HOURS, 0), 390.0f, registers));
  CHECK_EQUAL(registers[0], 26);
  CHECK(encode_number(number_row(ValueType::QUARTER_HOURS, 0), 1440.0f, registers));
  CHECK_EQUAL(registers[0], 96);
  CHECK(!encode_number(number_row(ValueType::QUARTER_HOURS, 0), 1500.0f, registers));
  CHECK(!encode_number(number_row(ValueType::QUARTER_HOURS, 0), -15.0f, registers));
}

TEST(text_and_bits_are_not_encoded_as_numbers) {
  std::vector<uint16_t> registers;
  CodeRow bit_row = number_row(ValueType::BIT, 0);
  bit_row.bit = 0;
  CHECK(!encode_number(bit_row, 1.0f, registers));
  CHECK(!encode_number(wide_row(ValueType::TEXT, 4), 1.0f, registers));
  CHECK(!encode_number(wide_row(ValueType::VERSION, 4), 1.0f, registers));
}

TEST(a_limit_is_compared_with_a_signed_value_for_a_signed_row) {
  CHECK_EQUAL(limit_value(number_row(ValueType::SIGNED, 1), 0xFFF6), -10);
  CHECK_EQUAL(limit_value(number_row(ValueType::UNSIGNED, 1), 0xFFF6), 0xFFF6);
}
