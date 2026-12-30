// Host tests of modbus-rtu.h: checksums, and the frames of functions 0x03, 0x04 and 0x10.
#include "test-runner.h"
#include "test-support.h"

#include "modbus-rtu.h"

using namespace ceza_modbus;
using test_support::from_hex;
using test_support::to_hex;
using test_support::with_crc;

TEST(the_checksum_of_a_recorded_request_is_valid) {
  CHECK(has_valid_crc(from_hex("01030006007225ee")));
  CHECK(has_valid_crc(from_hex("010400000074f02d")));
  CHECK(has_valid_crc(from_hex("01428011")));
}

TEST(a_changed_byte_makes_the_checksum_invalid) {
  CHECK(!has_valid_crc(from_hex("01030007007225ee")));
  CHECK(!has_valid_crc(from_hex("01030006007225ef")));
}

TEST(a_frame_too_short_for_a_checksum_is_invalid) {
  CHECK(!has_valid_crc(from_hex("")));
  CHECK(!has_valid_crc(from_hex("0103")));
  CHECK(!has_valid_crc(from_hex("010380")));
}

TEST(the_checksum_is_appended_low_byte_first) {
  Frame frame = from_hex("010300060072");
  append_crc(frame);
  CHECK_TEXT(to_hex(frame), "01030006007225ee");
}

TEST(a_read_request_equals_each_request_of_a_recorded_poll_round) {
  CHECK_TEXT(to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x0006, 114)), "01030006007225ee");
  CHECK_TEXT(to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x0078, 120)), "010300780078c5f1");
  CHECK_TEXT(to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x00F0, 89)), "010300f0005985c3");
  CHECK_TEXT(to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x0400, 68)), "01030400004444c9");
  CHECK_TEXT(to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x2002, 20)), "010320020014efc5");
  CHECK_TEXT(to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x2056, 49)), "0103205600316fce");
  CHECK_TEXT(to_hex(build_read_request(1, functions::READ_INPUT_REGISTERS, 0x0000, 116)), "010400000074f02d");
}

TEST(a_write_request_equals_the_recorded_write_of_one_register) {
  const Frame request = build_write_request(1, 0x0430, {2});
  CHECK(has_valid_crc(request));
  CHECK_TEXT(to_hex(request), to_hex(with_crc("011004300001020002")));
}

TEST(a_write_request_holds_a_negative_value_as_twos_complement) {
  const Frame request = build_write_request(1, 0x001D, {static_cast<uint16_t>(-7)});
  CHECK_TEXT(to_hex(request), to_hex(with_crc("0110001d000102fff9")));
}

TEST(a_write_request_of_two_registers_equals_the_recorded_one) {
  const Frame request = build_write_request(1, 0x013D, {0x0000, 0x2168});
  CHECK_TEXT(to_hex(request), to_hex(with_crc("0110013d00020400002168")));
  CHECK(has_valid_crc(request));
}

TEST(a_read_answer_gives_its_registers_high_byte_first) {
  Frame answer = from_hex("0103040011ffcd");
  append_crc(answer);
  std::vector<uint16_t> values;
  CHECK(parse_read_answer(answer, 1, functions::READ_HOLDING_REGISTERS, 2, values));
  CHECK_EQUAL(values.size(), 2u);
  CHECK_EQUAL(values[0], 0x0011);
  CHECK_EQUAL(values[1], 0xFFCD);
}

TEST(a_read_answer_from_another_address_function_or_count_is_not_parsed) {
  Frame answer = from_hex("0103040011ffcd");
  append_crc(answer);
  std::vector<uint16_t> values;
  CHECK(!parse_read_answer(answer, 2, functions::READ_HOLDING_REGISTERS, 2, values));
  CHECK(!parse_read_answer(answer, 1, functions::READ_INPUT_REGISTERS, 2, values));
  CHECK(!parse_read_answer(answer, 1, functions::READ_HOLDING_REGISTERS, 3, values));
}

TEST(a_read_answer_with_an_invalid_checksum_is_not_parsed) {
  Frame answer = from_hex("0103040011ffcd");
  append_crc(answer);
  answer.back() ^= 0x01;
  std::vector<uint16_t> values;
  CHECK(!parse_read_answer(answer, 1, functions::READ_HOLDING_REGISTERS, 2, values));
}

TEST(a_write_answer_is_recognised_by_its_register_and_count) {
  const Frame answer = from_hex("01100430000100f6");
  CHECK(is_write_answer(answer, 1, 0x0430, 1));
  CHECK(!is_write_answer(answer, 1, 0x0431, 1));
  CHECK(!is_write_answer(answer, 1, 0x0430, 2));
  CHECK(!is_write_answer(answer, 2, 0x0430, 1));
}

TEST(an_exception_answer_is_recognised) {
  Frame answer = from_hex("019003");
  append_crc(answer);
  CHECK(is_exception_answer(answer));
  CHECK(!is_exception_answer(from_hex("01100430000100f6")));
}

TEST(the_size_of_a_read_answer_is_known_from_its_byte_count) {
  CHECK_EQUAL(read_answer_size(from_hex("01")), 0u);
  CHECK_EQUAL(read_answer_size(from_hex("0103")), 0u);
  CHECK_EQUAL(read_answer_size(from_hex("0103e4")), 5u + 0xE4u);
  CHECK_EQUAL(read_answer_size(from_hex("0104e8")), 5u + 0xE8u);
}

TEST(an_exception_answer_carries_its_code) {
  Frame answer = from_hex("019003");
  append_crc(answer);
  CHECK_EQUAL(exception_code(answer), 3);
  CHECK_EQUAL(answer.size(), EXCEPTION_ANSWER_SIZE);
}

TEST(a_frame_too_short_for_an_exception_code_is_no_exception_answer) {
  const Frame answer = from_hex("0190");
  CHECK(!is_exception_answer(answer));
  CHECK_EQUAL(exception_code(answer), 0);
}

TEST(a_read_answer_whose_byte_count_is_not_its_register_count_is_not_parsed) {
  const Frame answer = with_crc("0103030011ffcd");
  std::vector<uint16_t> values;
  CHECK(!parse_read_answer(answer, 1, functions::READ_HOLDING_REGISTERS, 2, values));
  CHECK(values.empty());
}

TEST(a_write_answer_of_another_size_function_or_checksum_is_not_recognised) {
  CHECK(!is_write_answer(with_crc("01100430000100"), 1, 0x0430, 1));
  CHECK(!is_write_answer(from_hex("01100430000100f7"), 1, 0x0430, 1));
  CHECK(!is_write_answer(with_crc("010304300001"), 1, 0x0430, 1));
}
