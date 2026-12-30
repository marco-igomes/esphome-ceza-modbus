// Host tests of ceza-functions.h: limits (0x41), clear alarm (0x42) and the commands of 0x43.
#include "test-runner.h"
#include "test-support.h"

#include "ceza-functions.h"

using namespace ceza_modbus;
using test_support::from_hex;
using test_support::to_hex;
using test_support::with_crc;

// LIMITS

TEST(a_limits_request_equals_each_recorded_one) {
  CHECK_TEXT(to_hex(build_limits_request(1, 0x0000, 48)), "0141000000303dd1");
  CHECK_TEXT(to_hex(build_limits_request(1, 0x0120, 41)), "014101200029fc2d");
  CHECK_TEXT(to_hex(build_limits_request(1, 0x0430, 20)), "0141043000143cf5");
}

TEST(the_size_of_a_limits_answer_is_known_from_its_byte_count) {
  CHECK_EQUAL(limits_answer_size(from_hex("0141")), 0u);
  CHECK_EQUAL(limits_answer_size(from_hex("014164")), 105u);
}

TEST(a_limits_answer_gives_minimum_maximum_and_step_of_each_register) {
  const Frame answer = with_crc("01410f" "0001000501" "0001000601" "0000ffff01");
  std::vector<RegisterLimits> limits;
  CHECK(parse_limits_answer(answer, 1, 3, limits));
  CHECK_EQUAL(limits.size(), 3u);
  CHECK_EQUAL(limits[0].minimum, 1);
  CHECK_EQUAL(limits[0].maximum, 5);
  CHECK_EQUAL(limits[0].step, 1);
  CHECK_EQUAL(limits[1].maximum, 6);
  CHECK(!limits[0].is_whole_range());
  CHECK(limits[2].is_whole_range());
}

TEST(a_limits_answer_with_a_negative_minimum_has_a_signed_maximum) {
  const Frame answer = with_crc("014105" "fff6000a01");
  std::vector<RegisterLimits> limits;
  CHECK(parse_limits_answer(answer, 1, 1, limits));
  CHECK_EQUAL(limits[0].minimum, -10);
  CHECK_EQUAL(limits[0].maximum, 10);
  CHECK(limits[0].allows(-10));
  CHECK(limits[0].allows(10));
  CHECK(!limits[0].allows(-11));
  CHECK(!limits[0].allows(11));
}

TEST(a_limits_answer_with_a_negative_minimum_has_a_maximum_below_zero) {
  const Frame answer = with_crc("014105" "fff6fffb01");
  std::vector<RegisterLimits> limits;
  CHECK(parse_limits_answer(answer, 1, 1, limits));
  CHECK_EQUAL(limits[0].minimum, -10);
  CHECK_EQUAL(limits[0].maximum, -5);
}

TEST(a_limits_answer_with_a_minimum_from_zero_has_an_unsigned_maximum) {
  const Frame answer = with_crc("014105" "0000c35001");
  std::vector<RegisterLimits> limits;
  CHECK(parse_limits_answer(answer, 1, 1, limits));
  CHECK_EQUAL(limits[0].maximum, 50000);
}

TEST(a_limits_answer_of_another_count_or_with_an_invalid_checksum_is_not_parsed) {
  Frame answer = with_crc("014105" "0001000501");
  std::vector<RegisterLimits> limits;
  CHECK(!parse_limits_answer(answer, 1, 2, limits));
  CHECK(!parse_limits_answer(answer, 2, 1, limits));
  answer.back() ^= 0x01;
  CHECK(!parse_limits_answer(answer, 1, 1, limits));
}

TEST(a_limits_answer_of_another_function_or_byte_count_is_not_parsed) {
  std::vector<RegisterLimits> limits;
  CHECK(!parse_limits_answer(with_crc("014305" "0001000501"), 1, 1, limits));
  CHECK(!parse_limits_answer(with_crc("014104" "0001000501"), 1, 1, limits));
  CHECK(limits.empty());
}

TEST(every_recorded_limits_answer_is_parsed) {
  for (const test_support::Exchange &exchange : test_support::load_exchanges("limits.txt")) {
    const uint16_t count = static_cast<uint16_t>(exchange.request[4] << 8 | exchange.request[5]);
    std::vector<RegisterLimits> limits;
    CHECK(parse_limits_answer(exchange.answer, 1, count, limits));
    CHECK_EQUAL(limits.size(), static_cast<size_t>(count));
    CHECK_EQUAL(limits_answer_size(exchange.answer), exchange.answer.size());
  }
}

// CLEAR ALARM

TEST(the_clear_alarm_request_equals_the_recorded_one) {
  CHECK_TEXT(to_hex(build_clear_alarm_request(1)), "01428011");
}

TEST(the_clear_alarm_answer_is_the_request_echoed) {
  CHECK(is_clear_alarm_answer(from_hex("01428011"), 1));
  CHECK(!is_clear_alarm_answer(from_hex("014341d1"), 1));
  CHECK(!is_clear_alarm_answer(from_hex("01428011"), 2));
}

TEST(a_clear_alarm_answer_of_another_size_or_checksum_is_no_echo) {
  CHECK(!is_clear_alarm_answer(with_crc("014200"), 1));
  CHECK(!is_clear_alarm_answer(from_hex("01428012"), 1));
}

// COMMANDS

TEST(the_motor_requests_equal_the_recorded_ones) {
  CHECK_TEXT(to_hex(build_motor_request(1, command_groups::PELLET_FEEDER, true)),
             to_hex(with_crc("0143050100000000")));
  CHECK_TEXT(to_hex(build_motor_request(1, command_groups::PELLET_FEEDER, false)),
             to_hex(with_crc("0143050000000000")));
  CHECK_TEXT(to_hex(build_motor_request(1, command_groups::FUMES_EXTRACTOR, true)),
             to_hex(with_crc("0143060100000000")));
  CHECK_TEXT(to_hex(build_motor_request(1, command_groups::FUMES_EXTRACTOR, false)),
             to_hex(with_crc("0143060000000000")));
  CHECK(has_valid_crc(build_motor_request(1, command_groups::PELLET_FEEDER, true)));
}

TEST(every_recorded_answer_to_a_motor_request_is_a_command_answer) {
  CHECK(is_command_answer(from_hex("01430500001c45"), 1));
  CHECK(is_command_answer(from_hex("0143069132"), 1));
  CHECK(is_command_answer(from_hex("014341d1"), 1));
  CHECK(!is_command_answer(from_hex("01428011"), 1));
  CHECK(!is_command_answer(from_hex("014341d0"), 1));
  CHECK(!is_command_answer(with_crc("0243"), 1));
}

TEST(the_set_clock_request_equals_the_recorded_one) {
  const Frame request = build_set_clock_request(1, 0x6B1DFC22);
  CHECK_TEXT(to_hex(request), to_hex(with_crc("0143130a6b1dfc22")));
  CHECK(has_valid_crc(request));
  CHECK(is_set_clock_answer(from_hex("0143130a7d3b"), 1));
  CHECK(!is_set_clock_answer(from_hex("014341d1"), 1));
}

TEST(a_clock_answer_of_another_group_operation_checksum_or_length_is_no_confirmation) {
  CHECK(!is_set_clock_answer(from_hex("0143130a7d3c"), 1));
  CHECK(!is_set_clock_answer(with_crc("0143140a"), 1));
  CHECK(!is_set_clock_answer(with_crc("01431309"), 1));
  // The right bytes with one data byte more
  CHECK(!is_set_clock_answer(with_crc("0143130a00"), 1));
}

// CHRONO

TEST(the_chrono_read_requests_equal_the_recorded_ones) {
  CHECK_TEXT(to_hex(build_read_chrono_request(1)), "0143130900fbd1");
  CHECK_TEXT(to_hex(build_read_chrono_state_request(1)), "0143130200fce1");
}

TEST(a_recorded_chrono_answer_gives_the_six_programs) {
  const Frame answer = from_hex("01431309" "000001123c0100" "010001123c0100" "020001123c0100" "030001123c0100"
                                "040001123c0100" "050001123c0100" "00" "f60f");
  ChronoPrograms programs;
  CHECK(parse_chrono_answer(answer, 1, programs));
  for (uint8_t index = 0; index < CHRONO_PROGRAM_COUNT; index++) {
    CHECK_EQUAL(programs[index].index, index);
    CHECK_EQUAL(programs[index].start_quarter_hours, 0);
    CHECK_EQUAL(programs[index].stop_quarter_hours, 1);
    CHECK_EQUAL(programs[index].room_temperature, 18);
    CHECK_EQUAL(programs[index].heating_temperature, 60);
    CHECK_EQUAL(programs[index].power_level, 1);
    CHECK_EQUAL(programs[index].days, 0);
  }
}

TEST(a_chrono_answer_of_another_size_is_not_parsed) {
  ChronoPrograms programs;
  CHECK(!parse_chrono_answer(from_hex("014341d1"), 1, programs));
  CHECK(!parse_chrono_answer(from_hex("0143130200fce1"), 1, programs));
}

// The six records and the unread byte of the recorded chrono answer.
static const std::string CHRONO_RECORDS_HEX =
    "000001123c0100" "010001123c0100" "020001123c0100" "030001123c0100" "040001123c0100" "050001123c0100" "00";

TEST(a_chrono_answer_of_another_group_operation_or_checksum_is_not_parsed) {
  ChronoPrograms programs;
  programs[0].power_level = 9;
  CHECK(!parse_chrono_answer(from_hex("01431309" + CHRONO_RECORDS_HEX + "f610"), 1, programs));
  CHECK(!parse_chrono_answer(with_crc("01431409" + CHRONO_RECORDS_HEX), 1, programs));
  CHECK(!parse_chrono_answer(with_crc("01431305" + CHRONO_RECORDS_HEX), 1, programs));
  CHECK_EQUAL(programs[0].power_level, 9);
  CHECK(parse_chrono_answer(with_crc("01431309" + CHRONO_RECORDS_HEX), 1, programs));
  CHECK_EQUAL(programs[0].power_level, 1);
}

TEST(a_chrono_write_request_equals_the_recorded_one) {
  ChronoProgram program;
  program.index = 0;
  program.start_quarter_hours = 0x1A;
  program.stop_quarter_hours = 0x1F;
  program.room_temperature = 18;
  program.heating_temperature = 60;
  program.power_level = 1;
  program.days = 0;
  const Frame request = build_write_chrono_request(1, program);
  CHECK_TEXT(to_hex(request), to_hex(with_crc("01431305001a1f123c0100")));
  CHECK(has_valid_crc(request));
}

TEST(a_chrono_write_answer_names_the_program_written) {
  CHECK(is_write_chrono_answer(from_hex("0143130500fed1"), 1, 0));
  CHECK(is_write_chrono_answer(from_hex("01431305053ed2"), 1, 5));
  CHECK(!is_write_chrono_answer(from_hex("01431305053ed2"), 1, 0));
  CHECK(!is_write_chrono_answer(from_hex("014341d1"), 1, 0));
}

TEST(a_chrono_write_answer_of_another_group_operation_checksum_or_length_is_no_confirmation) {
  CHECK(!is_write_chrono_answer(from_hex("0143130500fed2"), 1, 0));
  CHECK(!is_write_chrono_answer(with_crc("0143140500"), 1, 0));
  CHECK(!is_write_chrono_answer(with_crc("0143130900"), 1, 0));
  // The right bytes with one data byte more
  CHECK(!is_write_chrono_answer(with_crc("014313050000"), 1, 0));
}

TEST(two_programs_that_differ_in_one_field_are_not_the_same) {
  const ChronoProgram program = {0, 0x1A, 0x1F, 18, 60, 1, 0x05};
  CHECK(program == program);
  for (size_t field = 0; field < CHRONO_RECORD_SIZE; field++) {
    ChronoProgram changed = program;
    uint8_t *const fields[CHRONO_RECORD_SIZE] = {&changed.index,           &changed.start_quarter_hours,
                                                 &changed.stop_quarter_hours, &changed.room_temperature,
                                                 &changed.heating_temperature, &changed.power_level,
                                                 &changed.days};
    *fields[field] += 1;
    CHECK(!(changed == program));
  }
}

TEST(a_program_whose_start_is_not_before_its_stop_has_invalid_times) {
  ChronoProgram program;
  program.start_quarter_hours = 0x1A;
  program.stop_quarter_hours = 0x01;
  CHECK(!program.has_valid_times());
  program.stop_quarter_hours = 0x1A;
  CHECK(!program.has_valid_times());
  program.stop_quarter_hours = 0x1B;
  CHECK(program.has_valid_times());
}
