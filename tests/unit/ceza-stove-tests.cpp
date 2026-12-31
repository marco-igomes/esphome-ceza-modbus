// Unit tests of ceza-stove.h: reading a code, and each kind of command with its result, its source
// and the safety rules. The stove is a stand-in from simulated-stove.h, loaded with a recorded round.
#include "test-runner.h"
#include "test-support.h"

#include <algorithm>
#include <cmath>
#include <span>

#include CEZA_TABLE_HEADER
#include "ceza-stove-limits.h"
#include "ceza-stove.h"

using namespace ceza_modbus;
using test_support::alarm_read_age_ms;
using test_support::ask_a_start_at_the_alarm_read_age;
using test_support::ask_a_start_where_the_alarm_read_is_oldest;
using test_support::BOARD_BUS_LOOP_INTERVAL_MS;
using test_support::BOARD_INFO_WRITE_PREFIX_HEX;
using test_support::BOARD_STOVE_LOOP_INTERVAL_MS;
using test_support::CLIENT_COMMAND_AFTER_BUS_LOOP_MS;
using test_support::INPUT_POLL_PREFIX_HEX;
using test_support::MODE_MASK;
using test_support::MODE_REGISTER;
using test_support::POLL_ROUND_WAIT_MS;
using test_support::POWER_MASK;
using test_support::POWER_REGISTER;
using test_support::power_writes;
using test_support::RESULT_WAIT_STEPS_MAX;
using test_support::START_STATE_MAX_AGE_MS;
using test_support::STATE_NOT_READ_TEXT;
using test_support::STATE_REGISTER;
using test_support::STOVE_ANSWER_DELAYS_MS;
using test_support::TARGET_WRITE_PREFIX_HEX;
using test_support::to_hex;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// A bench whose stand-in stove holds a recorded round and the recorded limits, read by the master.
static void start(SimulatedBench &bench, const char *round) {
  bench.wire.load(round);
  bench.wire.load("limits.txt");
  bench.run_until_ready();
}

// How long a slow stand-in stove takes to answer: several bus loops, inside the answer timeout.
constexpr uint32_t SLOW_ANSWER_MS = 300;
// How far before the end of a wait a test checks that the wait still holds.
constexpr uint32_t JUST_BEFORE_END_MS = 100;
// How far after the end of a wait a test checks that the wait is over.
constexpr uint32_t JUST_AFTER_END_MS = 100;
// A start's rate limit shorter than the wait a test reads, so only that wait holds the stove busy.
constexpr uint32_t SHORT_START_RATE_LIMIT_MS = 100;

// Runs until a read of the input registers has just gone out.
static void run_until_an_input_read_is_out(SimulatedBench &bench) {
  const size_t sent_before = bench.sent.size();
  const auto is_input_read_out = [&bench, sent_before]() {
    return bench.sent.size() > sent_before && bench.sent.back()[1] == functions::READ_INPUT_REGISTERS;
  };
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !is_input_read_out(); steps++) {
    bench.step();
  }
  CHECK(is_input_read_out());
}

// Runs until a result after the first `results_before` is in.
static void run_until_result(SimulatedBench &bench, size_t results_before) {
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.results.size() == results_before; steps++) {
    bench.step();
  }
}

// Sends one value to a pair of settings and runs until its result is in.
static std::string send_pair(SimulatedBench &bench, const char *first_code, const char *second_code, float value) {
  const size_t results_before = bench.results.size();
  bench.stove.send_command_pair(first_code, second_code, value, bench.now_ms, "test");
  run_until_result(bench, results_before);
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  return bench.last_result();
}

// Sends a command and runs until its result is in.
static std::string send(SimulatedBench &bench, const char *code, float value) {
  const size_t results_before = bench.results.size();
  bench.stove.send_command(code, value, bench.now_ms, "test");
  run_until_result(bench, results_before);
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  return bench.last_result();
}

// Wraps `on_command_result`: on the next result, sends `value` to `code` once.
static void send_once_from_the_next_result(SimulatedBench &bench, const char *code, float value) {
  const auto record_result = bench.stove.on_command_result;
  bench.stove.on_command_result = [&bench, record_result, code, value, has_asked = false](
                                      const std::string &result, const std::string &source,
                                      const std::string &detail) mutable {
    record_result(result, source, detail);
    if (!has_asked) {
      has_asked = true;
      bench.stove.send_command(code, value, bench.now_ms, "test");
    }
  };
}

// The source of a press of "Clear alarm".
static const char *const CLEAR_ALARM_SOURCE = "button Clear alarm";

// Presses "Clear alarm" and runs until its result is in.
static std::string clear_alarm(SimulatedBench &bench) {
  const size_t results_before = bench.results.size();
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  run_until_result(bench, results_before);
  CHECK(bench.results.size() > results_before);
  return bench.result(results_before);
}

// The read of the F000 register alone, which begins every F000 command.
static const std::string POWER_READ_HEX = "010300070001";
// The value of D009 for "extinguishing".
constexpr uint16_t STATE_EXTINGUISHING = 4;

// Clears the power bit the stand-in stove holds, so a start writes it.
static void turn_power_bit_off(SimulatedBench &bench) {
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_MASK);
}

// The registers of eco stop (F004) and the room thermostat (F003), and the masks of their bits.
constexpr uint16_t ECO_STOP_REGISTER = 0x0006;
constexpr uint16_t ECO_STOP_MASK = 1u << 1;
constexpr uint16_t ROOM_THERMOSTAT_REGISTER = 0x0131;
constexpr uint16_t ROOM_THERMOSTAT_MASK = 1u << 2;

// Sets the eco stop and the room thermostat bits on the stand-in stove, so their "off" writes.
static void turn_eco_stop_and_room_thermostat_on(SimulatedBench &bench) {
  bench.wire.holding[ECO_STOP_REGISTER] |= ECO_STOP_MASK;
  bench.wire.holding[ROOM_THERMOSTAT_REGISTER] |= ROOM_THERMOSTAT_MASK;
}

// Sets the stand-in stove to automatic mode, so manual (F001 = 0) writes.
static void turn_automatic_mode_on(SimulatedBench &bench) { bench.wire.holding[MODE_REGISTER] |= MODE_MASK; }

// As start(), with the power bit off.
static void start_with_the_power_bit_off(SimulatedBench &bench, const char *round) {
  bench.wire.load(round);
  bench.wire.load("limits.txt");
  turn_power_bit_off(bench);
  bench.run_until_ready();
}

// Asks for each command that can start or relight the stove with no alarm: F000 = 1 on both its paths,
// F004 = 0, F003 = 0 and F001 = 0. Each must end with `result_text` at once, and none may go on the wire.
static void check_no_stove_start_is_sent(SimulatedBench &bench, const std::string &result_text) {
  const size_t sent_before = bench.sent.size();
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  const uint32_t commands_taken_before = bench.stove.commands_taken_count;
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 " + result_text);
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 " + result_text);
  CHECK(!bench.stove.send_command(codes::ECO_STOP, 0.0f, bench.now_ms, "switch Eco stop"));
  CHECK_TEXT(bench.last_result(), "F004=0 " + result_text);
  CHECK(!bench.stove.send_command(codes::ROOM_THERMOSTAT, 0.0f, bench.now_ms, "switch Room thermostat"));
  CHECK_TEXT(bench.last_result(), "F003=0 " + result_text);
  CHECK(!bench.stove.send_command(codes::MODE, 0.0f, bench.now_ms, "select Stove mode"));
  CHECK_TEXT(bench.last_result(), "F001=0 " + result_text);
  bench.run(300);
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
  CHECK_EQUAL(bench.stove.commands_taken_count, commands_taken_before);
}

// VALUES

TEST(a_code_reads_nothing_before_the_stove_was_read) {
  SimulatedBench bench;
  CHECK(!bench.stove.has_value("D508"));
  CHECK(std::isnan(bench.stove.get_number("D508")));
  CHECK_TEXT(bench.stove.get_string("D508"), "");
  CHECK(!bench.stove.is_on("F000"));
  CHECK(!bench.stove.has_alarm());
}

TEST(a_code_reads_its_value_once_the_stove_was_read) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(bench.stove.has_value("D508"));
  CHECK_EQUAL(bench.stove.get_number("D508"), 21.0f);
  CHECK_TEXT(bench.stove.get_string("D508"), "21.0");
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), static_cast<float>(stove_profile().state_on));
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  CHECK_TEXT(bench.stove.get_string("D002"), "480611_06");
  CHECK(std::isnan(bench.stove.get_number("D002")));
}

TEST(a_code_the_table_does_not_hold_reads_nothing) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(!bench.stove.has_value("Q123"));
  CHECK(std::isnan(bench.stove.get_number("Q123")));
  CHECK_TEXT(bench.stove.get_string("Q123"), "");
}

TEST(a_chrono_code_reads_its_field_of_its_program) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK_TEXT(bench.stove.get_string("Z312"), "00:15");
  CHECK_EQUAL(bench.stove.get_number("Z312"), 15.0f);
  CHECK_EQUAL(bench.stove.get_number("Z313"), 18.0f);
}

TEST(an_alarm_is_reported_while_the_alarm_code_is_above_zero) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  CHECK(bench.stove.has_alarm());
  CHECK_EQUAL(bench.stove.get_number(codes::ALARM), 5.0f);
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), static_cast<float>(stove_profile().state_failure));
}

TEST(the_readers_for_entities_show_unknown_while_disconnected_or_unread) {
  SimulatedBench bench;
  CHECK(std::isnan(bench.stove.get_number_if_connected("D508", bench.now_ms)));
  CHECK(!bench.stove.has_value_if_connected("D012", bench.now_ms));
  CHECK_TEXT(bench.stove.get_text_if_connected("D009", bench.now_ms, state_to_string), "unknown");
  start(bench, "poll-round-alarm.txt");
  CHECK_EQUAL(bench.stove.get_number_if_connected("D508", bench.now_ms), bench.stove.get_number("D508"));
  CHECK(bench.stove.has_value_if_connected("D012", bench.now_ms));
  CHECK_TEXT(bench.stove.get_text_if_connected("D009", bench.now_ms, state_to_string), "failure");
  CHECK_TEXT(bench.stove.get_text_if_connected("D012", bench.now_ms, alarm_to_string), "Fumes pressure switch");
  CHECK_TEXT(bench.stove.get_text_if_connected("D002", bench.now_ms), "480611_06");
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(std::isnan(bench.stove.get_number_if_connected("D508", bench.now_ms)));
  CHECK(!bench.stove.has_value_if_connected("D012", bench.now_ms));
  CHECK_TEXT(bench.stove.get_text_if_connected("D009", bench.now_ms, state_to_string), "unknown");
  CHECK_TEXT(bench.stove.get_text_if_connected("D002", bench.now_ms), "unknown");
}

// The bus forgets its values only in its next loop; the readers must not wait for it
TEST(the_readers_for_entities_show_unknown_as_soon_as_the_link_times_out) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  const uint32_t timed_out_ms = bench.now_ms + bench.bus.connection_timeout_ms;
  CHECK(!bench.bus.is_connected(timed_out_ms));
  CHECK(std::isnan(bench.stove.get_number_if_connected("D508", timed_out_ms)));
  CHECK(!bench.stove.has_value_if_connected("D012", timed_out_ms));
  CHECK_TEXT(bench.stove.get_text_if_connected("D009", timed_out_ms, state_to_string), "unknown");
}

TEST(a_text_reads_unknown_while_its_block_is_unread_and_the_link_is_up) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run_until_connected();
  bench.run(1500);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_TEXT(bench.stove.get_text_if_connected("D009", bench.now_ms, state_to_string), "unknown");
  CHECK_TEXT(bench.stove.get_text_if_connected("D006", bench.now_ms), "unknown");
}

TEST(the_rows_kept_out_of_the_value_log_are_the_private_ones) {
  const CodeTable &table = code_table();
  std::vector<std::string> private_codes;
  for (size_t index = 0; index < table.row_count; index++) {
    if (is_private_row(bus_profile(), table.rows[index])) {
      private_codes.push_back(table.rows[index].code);
    }
  }
  // C203 holds the board's IP address; the Wi-Fi name and the password have no row
  CHECK_EQUAL(private_codes.size(), 1u);
  CHECK_TEXT(private_codes[0], "C203");
  CHECK(!is_private_row(bus_profile(), *find_code(table, "C202")));
  CHECK(!is_private_row(bus_profile(), *find_code(table, "L420")));
}

// SETTINGS

TEST(a_setting_is_written_to_its_register_read_back_and_confirmed) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 confirmed");
  CHECK(bench.has_sent("011004300001020002", sent_before));
  CHECK(bench.has_sent("010304300001", sent_before));
  CHECK_EQUAL(bench.stove.get_number("E600"), 2.0f);
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
  CHECK_EQUAL(bench.stove.command_result_count, 1u);
  CHECK_TEXT(bench.stove.last_command_result, "E600=2 confirmed");
}

TEST(a_negative_setting_is_written_as_twos_complement) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, "E618", -7.0f), "E618=-7 confirmed");
  CHECK(bench.has_sent("0110001e000102fff9", sent_before));
  CHECK_EQUAL(bench.stove.get_number("E618"), -7.0f);
}

TEST(a_setting_the_stove_already_holds_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "E001", 22.0f), "E001=22 confirmed: already set");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_setting_outside_the_limits_of_the_stove_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "E600", 6.0f), "E600=6 not sent: outside the stove's limits");
  CHECK_TEXT(send(bench, "E600", 0.0f), "E600=0 not sent: outside the stove's limits");
  CHECK_TEXT(send(bench, "E001", 41.0f), "E001=41 not sent: outside the stove's limits");
  CHECK_TEXT(send(bench, "E618", -11.0f), "E618=-11 not sent: outside the stove's limits");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_setting_at_each_end_of_the_limits_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "E001", 5.0f), "E001=5 confirmed");
  CHECK_TEXT(send(bench, "E001", 40.0f), "E001=40 confirmed");
  CHECK_TEXT(send(bench, "E618", -10.0f), "E618=-10 confirmed");
  CHECK_TEXT(send(bench, "E618", 10.0f), "E618=10 confirmed");
}

TEST(a_setting_is_not_sent_before_the_limits_were_read) {
  SimulatedBench bench;
  // The firmware code is read later in the round than the first answer
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // Until the first answer the link is down; right after it the limits are still on their way
  bench.run_until_connected();
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 not sent: the stove's limits are not read yet");
}

TEST(a_value_its_register_cannot_hold_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "D005", -1.0f), "D005=-1 not sent: not a valid value");
  CHECK_TEXT(send(bench, "D005", 70000.0f), "D005=70000 not sent: not a valid value");
}

TEST(a_value_between_two_steps_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "E001", 21.5f), "E001=21.50 not sent: not a valid value");
  CHECK_TEXT(send_pair(bench, "E617", "E618", 2.5f), "E617+E618=2.50 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_setting_of_two_registers_is_written_in_one_request) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, "D004", 8552.0f), "D004=8552 confirmed");
  CHECK(bench.has_sent("0110013d00020400002168", sent_before));
  CHECK(bench.has_sent("0103013d0002", sent_before));
}

TEST(a_setting_the_stove_does_not_keep_is_reported_as_not_kept) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.keeps_writes = false;
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 not kept by the stove");
  CHECK_EQUAL(bench.stove.get_number("E600"), 1.0f);
}

TEST(a_setting_the_stove_refuses_is_reported_as_refused) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.refuses_writes = true;
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 refused by the stove (exception 3)");
}

TEST(a_setting_with_no_answer_is_reported_and_not_sent_again) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.is_silent = true;
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 no answer from the stove");
  bench.run(3000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
}

// Runs until a write (function 0x10) went out, from the frame with this index on.
static void run_until_a_write_is_sent(SimulatedBench &bench, size_t first_index) {
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent("0110", first_index); steps++) {
    bench.step();
  }
  CHECK(bench.has_sent("0110", first_index));
}

TEST(a_setting_whose_read_back_is_lost_is_reported_as_not_confirmed) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_command("E600", 2.0f, bench.now_ms, "test");
  run_until_a_write_is_sent(bench, sent_before);
  // The stand-in stove took the write; from here it answers no read of a holding register
  bench.wire.silent_function = functions::READ_HOLDING_REGISTERS;
  run_until_result(bench, results_before);
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(bench.last_result(), "E600=2 not confirmed (read-back lost)");
  CHECK_EQUAL(bench.wire.holding[0x0430], 2);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
}

// ON/OFF SETTINGS

TEST(the_stove_is_turned_on_by_one_bit_and_the_other_bits_stay) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK(bench.has_sent("011000070001020009", sent_before));
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
}

TEST(the_stove_is_turned_off_by_the_same_bit) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK(bench.has_sent("011000070001020008", sent_before));
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
}

TEST(an_on_off_setting_already_held_is_not_written) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed: already set");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(two_on_off_settings_of_one_register_keep_each_other) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // F001 is bit 0 and F004 bit 1 of the same register
  bench.stove.send_command("F001", 1.0f, bench.now_ms, "test");
  bench.stove.send_command("F004", 1.0f, bench.now_ms, "test");
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "F001=1 confirmed");
  CHECK_TEXT(bench.result(1), "F004=1 confirmed");
  CHECK_EQUAL(bench.wire.holding[0x0006], 0x0003);
}

TEST(the_room_thermostat_bit_equals_the_recorded_write) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, "F003", 1.0f), "F003=1 confirmed");
  CHECK(bench.has_sent("011001310001025024", sent_before));
}

// CLEAR ALARM

TEST(the_alarm_code_is_not_sent_as_a_plain_command) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(bench, codes::ALARM, 0.0f), "D012=0 not sent: the code cannot be written");
  CHECK_TEXT(send(bench, codes::ALARM, 1.0f), "D012=1 not sent: the code cannot be written");
  CHECK_TEXT(send(bench, codes::ALARM, 3.0f), "D012=3 not sent: the code cannot be written");
  bench.run(1500);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK(bench.stove.has_alarm());
}

TEST(clear_alarm_is_confirmed_when_the_stove_reports_no_alarm) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  CHECK_TEXT(clear_alarm(bench), "D012=0 confirmed");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
  CHECK(!bench.stove.has_alarm());
}

TEST(clear_alarm_is_not_confirmed_when_the_stove_keeps_the_alarm) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  const uint32_t sent_at_ms = bench.now_ms;
  CHECK_TEXT(clear_alarm(bench), "D012=0 not confirmed by the stove");
  CHECK(bench.now_ms - sent_at_ms >= bench.stove.confirmation_timeout_ms);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
}

TEST(a_command_the_stove_does_not_report_waits_for_its_confirmation_to_the_millisecond) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  const size_t results_before = bench.results.size();
  const uint32_t asked_ms = bench.now_ms;
  CHECK(bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE));
  while (bench.now_ms - asked_ms < bench.stove.confirmation_timeout_ms) {
    bench.step();
  }
  CHECK_EQUAL(bench.now_ms - asked_ms, bench.stove.confirmation_timeout_ms);
  CHECK_EQUAL(bench.results.size(), results_before);
  bench.step();
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(bench.last_result(), "D012=0 not confirmed by the stove");
}

// MOTOR RUNS

TEST(pellet_loading_starts_with_the_stove_off_and_is_confirmed_by_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK(bench.has_sent("0143050100000000", sent_before));
  CHECK(bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK(!bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
}

TEST(pellet_loading_stops_and_is_confirmed_by_the_end_of_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  send(bench, codes::PELLET_LOADING, 1.0f);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.has_sent("0143050000000000", sent_before));
  CHECK(!bench.stove.is_motor_run_on(codes::PELLET_LOADING));
}

TEST(burner_cleaning_starts_with_the_stove_off_and_is_confirmed_by_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  CHECK(bench.has_sent("0143060100000000", sent_before));
  CHECK(bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
  CHECK(bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
  CHECK(!bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed");
}

TEST(a_motor_run_is_not_started_while_the_stove_is_not_off) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: the stove is not off");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: the stove is not off");
  CHECK(!bench.has_sent("01430501"));
  CHECK(!bench.has_sent("01430601"));
}

TEST(a_motor_run_is_not_started_while_the_stove_is_in_failure) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: the stove is not off");
}

TEST(a_motor_run_stop_is_not_sent_while_the_stove_burns) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed: already set");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed: already set");
  bench.run(300);
  CHECK(!bench.has_sent("01430500"));
  CHECK(!bench.has_sent("01430600"));
}

TEST(a_motor_run_stop_is_not_sent_while_the_run_is_unread) {
  SimulatedBench bench;
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // D006, D009 and D100 are input registers: none is read
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run_until_connected();
  bench.run(1500);
  CHECK(!bench.stove.has_value(codes::LOGIC_STATE));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 not sent: the stove's state is not read yet");
  CHECK(!bench.has_sent("01430500"));
  CHECK(!bench.has_sent("01430600"));
}

TEST(a_motor_run_is_not_started_while_the_stove_state_is_unread) {
  SimulatedBench bench;
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run_until_connected();
  bench.run(1500);
  CHECK(!bench.stove.has_value(codes::STATE));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: the stove's state is not read yet");
  CHECK_TEXT(bench.last_detail(), "unread: D009");
  CHECK(!bench.has_sent("01430501"));
  CHECK(!bench.has_sent("01430601"));
}

TEST(a_motor_run_stop_is_not_sent_while_no_run_is_on) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed: already set");
  CHECK(!bench.has_sent("01430600"));
}

TEST(the_motors_of_a_burning_stove_are_not_a_motor_run) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(bench.stove.is_on(codes::PELLET_LOADING));
  CHECK(bench.stove.is_on(codes::BURNER_CLEANING));
  CHECK(!bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK(!bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
}

TEST(a_motor_run_the_stove_does_not_show_is_not_confirmed_and_not_sent_again) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.ignores_motor_runs = true;
  const uint32_t start_sent_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not confirmed by the stove");
  CHECK(bench.now_ms - start_sent_ms >= bench.stove.confirmation_timeout_ms);
  // The run shows on, by the stove's own doing; the stop is answered and ignored
  bench.wire.input[test_support::LOGIC_STATE_REGISTER] = test_support::LOGIC_STATE_MOTOR_RUN;
  bench.run(1500);
  CHECK(bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 not confirmed by the stove");
  bench.run(3000);
  size_t burner_cleaning_frames = 0;
  for (const std::string &hex : bench.sent_hex()) {
    burner_cleaning_frames += hex.rfind("014306", 0) == 0 ? 1 : 0;
  }
  CHECK_EQUAL(burner_cleaning_frames, 2u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 2u);
}

TEST(a_stop_sent_from_the_result_of_a_motor_run_not_confirmed_ends_already_set) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.ignores_motor_runs = true;
  send_once_from_the_next_result(bench, codes::BURNER_CLEANING, 0.0f);
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, bench.now_ms, "test");
  run_until_result(bench, results_before);
  CHECK_EQUAL(bench.results.size(), results_before + 2);
  CHECK_TEXT(bench.result(results_before), "D104=1 not confirmed by the stove");
  CHECK_TEXT(bench.result(results_before + 1), "D104=0 confirmed: already set");
  CHECK_TEXT(bench.stove.last_command_result, "D104=0 confirmed: already set");
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
}

TEST(burner_cleaning_is_not_started_during_pellet_loading_and_pellet_loading_still_stops) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: pellet loading or burner cleaning is on");
  bench.run(300);
  CHECK(!bench.has_sent("014306", sent_before));
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
  CHECK(bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.has_sent("0143050000000000", sent_before));
}

TEST(pellet_loading_is_not_started_during_burner_cleaning_and_burner_cleaning_still_stops) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: pellet loading or burner cleaning is on");
  bench.run(300);
  CHECK(!bench.has_sent("014305", sent_before));
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
  CHECK(bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed");
  CHECK(bench.has_sent("0143060000000000", sent_before));
}

TEST(a_motor_run_refused_during_the_other_is_sent_once_the_other_ended_and_its_wait_passed) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  send(bench, codes::PELLET_LOADING, 1.0f);
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: pellet loading or burner cleaning is on");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.stove.get_number(codes::LOGIC_STATE) != stove_profile().motor_run_logic_state);
  bench.run(bench.stove.start_after_motor_run_start_ms);
  // The refused start was not sent, so it does not count toward the rate limit
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  CHECK(bench.has_sent("0143060100000000", sent_before));
}

TEST(a_stop_of_the_other_motor_run_is_not_sent_while_a_motor_run_is_on) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed: already set");
  bench.run(300);
  CHECK(!bench.has_sent("014306"));
  CHECK(bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  bench.run(bench.stove.start_after_motor_run_start_ms);
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed: already set");
  bench.run(300);
  CHECK(!bench.has_sent("014305", sent_before));
  CHECK(bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
}

// The table's poll blocks with one register in a block of its own, so the stand-in stove can leave it unread
// while the rest of its block reads.
static std::vector<RegisterBlock> poll_blocks_with_own_block_for_register(RegisterKind kind, uint16_t address) {
  const BusProfile &profile = bus_profile();
  std::vector<RegisterBlock> poll_blocks;
  for (size_t index = 0; index < profile.poll_block_count; index++) {
    const RegisterBlock &block = profile.poll_blocks[index];
    const uint16_t end = static_cast<uint16_t>(block.first_register + block.count);
    const bool holds_register = block.kind == kind && block.first_register <= address && address < end;
    if (!holds_register) {
      poll_blocks.push_back(block);
      continue;
    }
    if (address > block.first_register) {
      poll_blocks.push_back({kind, block.first_register, static_cast<uint16_t>(address - block.first_register)});
    }
    poll_blocks.push_back({kind, address, 1});
    if (address + 1 < end) {
      const uint16_t count_after_register = static_cast<uint16_t>(end - address - 1);
      poll_blocks.push_back({kind, static_cast<uint16_t>(address + 1), count_after_register});
    }
  }
  return poll_blocks;
}

// The table's poll blocks with the register of `code` in a block of its own.
static std::vector<RegisterBlock> poll_blocks_with_own_block_for(const char *code) {
  const CodeRow *row = find_code(code_table(), code);
  return poll_blocks_with_own_block_for_register(register_kind(row->location), row->address);
}

TEST(a_motor_run_is_not_started_while_the_logic_state_is_unread) {
  const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(codes::LOGIC_STATE);
  BusProfile profile = bus_profile();
  profile.poll_blocks = poll_blocks.data();
  profile.poll_block_count = poll_blocks.size();
  SimulatedBench bench(0, profile);
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // A read of a register the stand-in stove does not hold is answered with an exception
  bench.wire.input.erase(test_support::LOGIC_STATE_REGISTER);
  bench.run_until_connected();
  bench.run(1500);
  CHECK(bench.stove.has_value(codes::STATE));
  CHECK(bench.stove.is_firmware_known());
  CHECK(!bench.stove.has_value(codes::LOGIC_STATE));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: the stove's state is not read yet");
  CHECK_TEXT(bench.last_detail(), "unread: D006");
  CHECK(!bench.has_sent("01430501"));
  CHECK(!bench.has_sent("01430601"));
}

TEST(a_motor_run_stop_is_not_sent_while_the_feeder_bit_is_unread) {
  const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(codes::PELLET_LOADING);
  BusProfile profile = bus_profile();
  profile.poll_blocks = poll_blocks.data();
  profile.poll_block_count = poll_blocks.size();
  SimulatedBench bench(0, profile);
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // A read of a register the stand-in stove does not hold is answered with an exception
  bench.wire.input.erase(test_support::MOTORS_REGISTER);
  bench.run_until_connected();
  bench.run(1500);
  CHECK(bench.stove.is_firmware_known());
  CHECK(bench.stove.has_value(codes::LOGIC_STATE));
  CHECK(!bench.stove.has_value(codes::PELLET_LOADING));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 not sent: the stove's state is not read yet");
  CHECK_TEXT(bench.last_detail(), "unread: D100");
  CHECK(!bench.has_sent("01430500"));
  CHECK(!bench.has_sent("01430600"));
}

// Sends a motor-run start and runs until the stand-in stove answered it, with the input registers unanswered, so
// no poll shows the run yet. `frame_hex`: the start's frame.
static void start_motor_run_not_yet_read(SimulatedBench &bench, const char *code, const std::string &frame_hex) {
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  const size_t sent_before = bench.sent.size();
  bench.stove.send_command(code, 1.0f, bench.now_ms, "test");
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent(frame_hex, sent_before); steps++) {
    bench.step();
  }
  bench.run(50);
  CHECK(bench.has_sent(frame_hex, sent_before));
  CHECK(!bench.stove.is_motor_run_on(code));
}

TEST(burner_cleaning_is_not_started_while_a_pellet_loading_start_waits_on_the_bus) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: pellet loading or burner cleaning is on");
  run_until_result(bench, results_before + 1);
  CHECK_TEXT(bench.result(results_before + 1), "D100=1 confirmed");
  bench.run(1500);
  CHECK(!bench.has_sent("014306", sent_before));
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
}

TEST(pellet_loading_and_a_stove_start_are_not_sent_while_a_burner_cleaning_start_waits_on_the_bus) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, bench.now_ms, "test");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: pellet loading or burner cleaning is on");
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: pellet loading or burner cleaning is on");
  run_until_result(bench, results_before + 2);
  CHECK_TEXT(bench.result(results_before + 2), "D104=1 confirmed");
  bench.run(1500);
  CHECK(!bench.has_sent("014305", sent_before));
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
}

TEST(pellet_loading_is_not_started_while_a_burner_cleaning_start_waits_for_the_stove_to_show_it) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  start_motor_run_not_yet_read(bench, codes::BURNER_CLEANING, "0143060100000000");
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: pellet loading or burner cleaning is on");
  bench.wire.silent_function = 0;
  run_until_result(bench, results_before + 1);
  CHECK_TEXT(bench.result(results_before + 1), "D104=1 confirmed");
  bench.run(1500);
  CHECK(!bench.has_sent("014305", sent_before));
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
}

TEST(a_pellet_loading_stop_asked_for_while_its_start_waits_on_the_bus_is_sent_and_ends_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test");
  bench.stove.send_command(codes::PELLET_LOADING, 0.0f, bench.now_ms, "test");
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  size_t start_index = bench.sent.size();
  for (size_t index = sent_before; index < bench.sent.size() && start_index == bench.sent.size(); index++) {
    start_index = to_hex(bench.sent[index]).rfind("0143050100000000", 0) == 0 ? index : start_index;
  }
  CHECK(start_index < bench.sent.size());
  CHECK(bench.has_sent("0143050000000000", start_index));
  // The stop was sent before any read showed the start, so it is confirmed only once the start ended
  CHECK_TEXT(bench.result(results_before), "D100=1 not confirmed by the stove");
  CHECK_TEXT(bench.result(results_before + 1), "D100=0 confirmed");
  bench.run(1500);
  CHECK(!bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_OFF);
  CHECK_EQUAL(bench.stove.commands_taken_count, 2u);
}

TEST(a_burner_cleaning_stop_asked_for_while_its_start_waits_for_the_stove_to_show_it_is_sent_and_ends_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  start_motor_run_not_yet_read(bench, codes::BURNER_CLEANING, "0143060100000000");
  const size_t sent_before = bench.sent.size();
  bench.stove.send_command(codes::BURNER_CLEANING, 0.0f, bench.now_ms, "test");
  bench.wire.silent_function = 0;
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  CHECK(bench.has_sent("0143060000000000", sent_before));
  CHECK_TEXT(bench.result(results_before), "D104=1 not confirmed by the stove");
  CHECK_TEXT(bench.result(results_before + 1), "D104=0 confirmed");
  bench.run(1500);
  CHECK(!bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_OFF);
  CHECK_EQUAL(bench.stove.commands_taken_count, 2u);
}

TEST(a_stop_asked_for_while_its_start_waits_is_not_sent_once_the_stove_is_not_off) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.ignores_motor_runs = true;
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test");
  // Started on the stove's panel before the stove showed the run
  bench.wire.input[STATE_REGISTER] = static_cast<uint16_t>(stove_profile().state_igniting);
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), results_before);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 not sent: the stove is not off");
  bench.run(300);
  CHECK(!bench.has_sent("01430500", sent_before));
}

TEST(a_stop_asked_for_while_its_start_waits_is_not_sent_while_the_stove_state_is_unread) {
  const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(codes::STATE);
  BusProfile profile = bus_profile();
  profile.poll_blocks = poll_blocks.data();
  profile.poll_block_count = poll_blocks.size();
  SimulatedBench bench(0, profile);
  start(bench, "poll-round-off.txt");
  bench.wire.ignores_motor_runs = true;
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, bench.now_ms, "test");
  // A read of a register the stand-in stove does not hold is answered with an exception
  bench.wire.input.erase(STATE_REGISTER);
  bench.run(bench.bus.stale_block_ms + 500);
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK(!bench.stove.has_value(codes::STATE));
  CHECK(bench.stove.is_motor_run_read());
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 not sent: the stove's state is not read yet");
  bench.run(300);
  CHECK(!bench.has_sent("01430600", sent_before));
}

TEST(a_stop_of_the_other_motor_run_is_not_sent_while_a_motor_run_start_waits) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // The stand-in stove answers the start and shows no run: the start waits
  bench.wire.ignores_motor_runs = true;
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed: already set");
  bench.run(300);
  CHECK(bench.has_sent("0143050100000000"));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed: already set");
  bench.run(300);
  CHECK(!bench.has_sent("014306"));
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
}

// Sends a motor-run start and runs until its exchange ended with no valid answer; no poll shows the run yet. The
// caller sets what breaks the answer. `frame_hex`: the start's frame.
static void start_motor_run_with_no_valid_answer(SimulatedBench &bench, const char *code,
                                                 const std::string &frame_hex) {
  start_motor_run_not_yet_read(bench, code, frame_hex);
  bench.run(bench.bus.answer_timeout_ms);
}

// The frames sent that start or stop a motor run.
static size_t motor_run_frames(const SimulatedBench &bench) {
  size_t count = 0;
  for (const std::string &hex : bench.sent_hex()) {
    count += hex.rfind("014305", 0) == 0 || hex.rfind("014306", 0) == 0 ? 1 : 0;
  }
  return count;
}

TEST(a_pellet_loading_stop_asked_for_after_its_start_got_a_broken_answer_is_sent_and_ends_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  bench.wire.corrupts_answers = true;
  start_motor_run_with_no_valid_answer(bench, codes::PELLET_LOADING, "0143050100000000");
  bench.wire.corrupts_answers = false;
  // The stand-in stove runs the start all the same
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_MOTOR_RUN);
  const size_t sent_before = bench.sent.size();
  bench.stove.send_command(codes::PELLET_LOADING, 0.0f, bench.now_ms, "test");
  bench.wire.silent_function = 0;
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  CHECK(bench.has_sent("0143050000000000", sent_before));
  // After the request with no valid answer the input block's poll goes before the stop, and shows the run
  CHECK_TEXT(bench.result(results_before), "D100=1 confirmed");
  CHECK_TEXT(bench.result(results_before + 1), "D100=0 confirmed");
  bench.run(1500);
  CHECK(!bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_OFF);
  CHECK_EQUAL(bench.stove.commands_taken_count, 2u);
}

TEST(a_burner_cleaning_stop_asked_for_after_its_start_was_answered_late_is_sent_and_ends_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  bench.answer_delay_ms = bench.bus.answer_timeout_ms + 100;
  start_motor_run_with_no_valid_answer(bench, codes::BURNER_CLEANING, "0143060100000000");
  bench.answer_delay_ms = 0;
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_MOTOR_RUN);
  const size_t sent_before = bench.sent.size();
  bench.stove.send_command(codes::BURNER_CLEANING, 0.0f, bench.now_ms, "test");
  bench.wire.silent_function = 0;
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  CHECK(bench.has_sent("0143060000000000", sent_before));
  // After the request with no valid answer the input block's poll goes before the stop, and shows the run
  CHECK_TEXT(bench.result(results_before), "D104=1 confirmed");
  CHECK_TEXT(bench.result(results_before + 1), "D104=0 confirmed");
  bench.run(1500);
  CHECK(!bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_OFF);
  CHECK_EQUAL(bench.stove.commands_taken_count, 2u);
}

TEST(a_motor_run_start_with_a_broken_answer_is_confirmed_once_a_poll_shows_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  bench.wire.corrupts_answers = true;
  start_motor_run_with_no_valid_answer(bench, codes::PELLET_LOADING, "0143050100000000");
  bench.wire.corrupts_answers = false;
  CHECK_EQUAL(bench.results.size(), results_before);
  bench.wire.silent_function = 0;
  run_until_result(bench, results_before);
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(bench.last_result(), "D100=1 confirmed");
  CHECK(bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_EQUAL(motor_run_frames(bench), 1u);
}

TEST(a_motor_run_start_with_no_answer_holds_other_starts_and_ends_not_confirmed_when_no_run_shows) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  const uint32_t start_asked_ms = bench.now_ms;
  // The start does not reach the stand-in stove
  bench.wire.is_silent = true;
  start_motor_run_with_no_valid_answer(bench, codes::PELLET_LOADING, "0143050100000000");
  bench.wire.is_silent = false;
  bench.wire.silent_function = 0;
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: pellet loading or burner cleaning is on");
  run_until_result(bench, results_before + 1);
  CHECK_TEXT(bench.last_result(), "D100=1 not confirmed by the stove");
  CHECK(bench.now_ms - start_asked_ms >= bench.stove.confirmation_timeout_ms);
  // Once it ended it holds nothing, and it was not sent again
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed: already set");
  bench.run(1500);
  CHECK_EQUAL(motor_run_frames(bench), 1u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
}

TEST(a_burner_cleaning_stop_asked_for_after_the_stove_answered_its_start_with_an_exception_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  bench.wire.refuses_motor_runs = true;
  start_motor_run_not_yet_read(bench, codes::BURNER_CLEANING, "0143060100000000");
  bench.wire.refuses_motor_runs = false;
  CHECK_EQUAL(bench.results.size(), results_before);
  const size_t sent_before = bench.sent.size();
  bench.stove.send_command(codes::BURNER_CLEANING, 0.0f, bench.now_ms, "test");
  bench.wire.silent_function = 0;
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  CHECK(bench.has_sent("0143060000000000", sent_before));
  CHECK_TEXT(bench.result(results_before), "D104=1 not confirmed by the stove");
  CHECK_TEXT(bench.result(results_before + 1), "D104=0 confirmed");
  CHECK_EQUAL(bench.stove.commands_taken_count, 2u);
}

TEST(a_motor_run_start_the_bus_did_not_take_leaves_no_start_unfinished) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  CHECK(!bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "D100=1 not sent: too many commands waiting");
  bench.run(3000);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed: already set");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  CHECK(!bench.has_sent("014305"));
  CHECK(bench.has_sent("0143060100000000", sent_before));
}

TEST(a_motor_run_start_dropped_before_it_was_sent_ends_at_once_and_leaves_no_start_unfinished) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // The stove stops answering: the start waits behind the request in flight, longer than its age allows
  bench.wire.is_silent = true;
  const uint32_t command_max_age_ms = bench.bus.command_max_age_ms;
  bench.bus.command_max_age_ms = bench.bus.answer_timeout_ms / 2;
  bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  bench.step();
  CHECK(bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test"));
  bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms + 100);
  CHECK_TEXT(bench.last_result(), "D100=1 not sent in time");
  bench.wire.is_silent = false;
  bench.bus.command_max_age_ms = command_max_age_ms;
  bench.run(1500);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed: already set");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  CHECK(!bench.has_sent("014305"));
  CHECK(bench.has_sent("0143060100000000", sent_before));
}

TEST(a_motor_run_start_waiting_when_the_link_goes_down_ends_not_confirmed_and_holds_starts_for_the_wait_after_it) {
  SimulatedBench bench;
  // The link times out well within the confirmation time
  bench.bus.connection_timeout_ms = 3000;
  start(bench, "poll-round-off.txt");
  bench.wire.ignores_motor_runs = true;
  const size_t results_before = bench.results.size();
  const uint32_t start_asked_ms = bench.now_ms;
  bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, bench.now_ms, "test");
  bench.run(300);
  CHECK_EQUAL(bench.results.size(), results_before);
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(bench.last_result(), "D104=1 not confirmed by the stove");
  CHECK(bench.now_ms - start_asked_ms < bench.stove.confirmation_timeout_ms);
  bench.wire.is_silent = false;
  bench.wire.ignores_motor_runs = false;
  bench.run_until_ready();
  CHECK(bench.now_ms - start_asked_ms < bench.stove.start_after_motor_run_start_ms);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed: already set");
  // The frame of the start went out less than the wait ago: the link loss does not end the wait
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: pellet loading or burner cleaning is on");
  check_no_stove_start_is_sent(bench, "not sent: pellet loading or burner cleaning is on");
  bench.run(bench.stove.start_after_motor_run_start_ms);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK(!bench.has_sent("014306", sent_before));
  CHECK(bench.has_sent("0143050100000000", sent_before));
}

TEST(a_clear_is_refused_for_the_wait_after_a_motor_run_start_whose_frame_went_out_before_a_link_loss) {
  SimulatedBench bench;
  // The link times out well within the wait
  bench.bus.connection_timeout_ms = 3000;
  start(bench, "poll-round-off.txt");
  // An alarm comes up while the stove state still reads off
  bench.wire.input[test_support::ALARM_REGISTER] = 5;
  bench.run(1500);
  CHECK(bench.stove.has_alarm());
  bench.wire.ignores_motor_runs = true;
  const uint32_t start_asked_ms = bench.now_ms;
  CHECK(bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test"));
  bench.run(300);
  CHECK(bench.has_sent("01430501"));
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK_TEXT(bench.last_result(), "D100=1 not confirmed by the stove");
  bench.wire.is_silent = false;
  bench.run_until_ready();
  CHECK(bench.now_ms - start_asked_ms < bench.stove.start_after_motor_run_start_ms);
  CHECK(bench.stove.get_number(codes::LOGIC_STATE) != stove_profile().motor_run_logic_state);
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: pellet loading or burner cleaning is on");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  bench.run(bench.stove.start_after_motor_run_start_ms);
  CHECK_TEXT(clear_alarm(bench), "D012=0 confirmed");
}

TEST(a_motor_run_on_across_a_link_loss_is_stopped_only_once_it_is_read_again) {
  SimulatedBench bench;
  bench.bus.connection_timeout_ms = 3000;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 not sent: no link to the stove");
  // The link comes back before the input registers are read again
  bench.wire.is_silent = false;
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run_until_connected();
  CHECK(!bench.stove.is_motor_run_read());
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 not sent: the stove's state is not read yet");
  bench.wire.silent_function = 0;
  bench.run_until_ready();
  CHECK(!bench.has_sent("01430500"));
  CHECK(bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.has_sent("0143050000000000"));
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_OFF);
}

// How long before the logic state leaves the run the feeder bit goes off.
constexpr uint32_t FEEDER_OFF_BEFORE_MOTOR_RUN_END_MS = 1300;

// Starts pellet loading and stops it the way the stove ends it: the feeder bit (D100) goes off, which confirms
// the stop, and the logic state stays at the motor run until the test changes it.
static void stop_pellet_loading_feeder_first(SimulatedBench &bench) {
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  bench.run(1500);
  CHECK(bench.stove.is_motor_run_shown_on(codes::PELLET_LOADING, bench.now_ms));
  bench.wire.ignores_motor_runs = true;
  bench.wire.input[test_support::MOTORS_REGISTER] &= static_cast<uint16_t>(~(1u << test_support::FEEDER_MOTOR_BIT));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  bench.wire.ignores_motor_runs = false;
}

TEST(burner_cleaning_never_shows_on_while_pellet_loading_ends) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  stop_pellet_loading_feeder_first(bench);
  const uint32_t feeder_off_ms = bench.now_ms;
  bool is_run_with_feeder_off_read = false;
  bool is_burner_cleaning_shown = false;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX &&
                      bench.stove.get_number(codes::LOGIC_STATE) == stove_profile().motor_run_logic_state;
       steps++) {
    if (bench.now_ms - feeder_off_ms >= FEEDER_OFF_BEFORE_MOTOR_RUN_END_MS) {
      bench.wire.input[test_support::LOGIC_STATE_REGISTER] = test_support::LOGIC_STATE_OFF;
    }
    bench.step();
    is_run_with_feeder_off_read = is_run_with_feeder_off_read || bench.stove.is_motor_run_on(codes::BURNER_CLEANING);
    is_burner_cleaning_shown =
        is_burner_cleaning_shown || bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms);
  }
  CHECK(bench.stove.get_number(codes::LOGIC_STATE) != stove_profile().motor_run_logic_state);
  CHECK(is_run_with_feeder_off_read);
  CHECK(!is_burner_cleaning_shown);
  CHECK(!bench.stove.is_motor_run_shown_on(codes::PELLET_LOADING, bench.now_ms));
}

TEST(a_motor_run_that_goes_on_after_pellet_loading_shows_as_burner_cleaning_once_the_wait_is_over) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  stop_pellet_loading_feeder_first(bench);
  const uint32_t feeder_off_ms = bench.now_ms;
  const uint32_t wait_ms = bench.stove.feeder_off_before_motor_run_end_ms;
  // How far before and after the end of the wait the test looks
  constexpr uint32_t WAIT_MARGIN_MS = 100;
  bool is_burner_cleaning_shown = false;
  while (bench.now_ms - feeder_off_ms + WAIT_MARGIN_MS < wait_ms) {
    bench.step();
    is_burner_cleaning_shown =
        is_burner_cleaning_shown || bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms);
  }
  CHECK(!is_burner_cleaning_shown);
  bench.run(2 * WAIT_MARGIN_MS);
  CHECK(bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed");
  CHECK(!bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
}

TEST(burner_cleaning_started_just_after_pellet_loading_shows_on_at_once) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  // Burner cleaning starts only once the frame of pellet loading's start is past the wait after it
  bench.run(bench.stove.start_after_motor_run_start_ms);
  // The stand-in stove ends the run at once: the feeder bit and the logic state change in one read
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  const uint32_t feeder_off_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  CHECK(bench.now_ms - feeder_off_ms < bench.stove.feeder_off_before_motor_run_end_ms);
  CHECK(bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
  CHECK(!bench.stove.is_motor_run_shown_on(codes::PELLET_LOADING, bench.now_ms));
}

TEST(burner_cleaning_stays_hidden_after_pellet_loading_when_the_input_registers_come_back_from_stale) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(bench.bus.stale_block_ms + 500);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.stove.has_value(codes::LOGIC_STATE));
  // The feeder bit went off while the reads were not answered; the logic state stays at the motor run
  bench.wire.input[test_support::MOTORS_REGISTER] &= static_cast<uint16_t>(~(1u << test_support::FEEDER_MOTOR_BIT));
  bench.wire.silent_function = 0;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.stove.has_value(codes::LOGIC_STATE); steps++) {
    bench.step();
  }
  CHECK(bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
  CHECK(!bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
  bench.run(bench.stove.feeder_off_before_motor_run_end_ms);
  CHECK(bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
}

TEST(burner_cleaning_stays_hidden_after_pellet_loading_when_the_input_registers_come_back_after_a_long_gap) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  // The reads stay unanswered for longer than the wait itself
  bench.run(bench.bus.stale_block_ms + bench.stove.feeder_off_before_motor_run_end_ms + 1000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.stove.has_value(codes::LOGIC_STATE));
  // The feeder bit goes off just before the reads come back; the logic state stays at the motor run
  bench.wire.input[test_support::MOTORS_REGISTER] &= static_cast<uint16_t>(~(1u << test_support::FEEDER_MOTOR_BIT));
  bench.wire.silent_function = 0;
  const uint32_t reads_back_ms = bench.now_ms;
  bool is_burner_cleaning_shown = false;
  while (bench.now_ms - reads_back_ms < FEEDER_OFF_BEFORE_MOTOR_RUN_END_MS) {
    bench.step();
    is_burner_cleaning_shown =
        is_burner_cleaning_shown || bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms);
  }
  CHECK(bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
  CHECK(!is_burner_cleaning_shown);
  bench.run(bench.stove.feeder_off_before_motor_run_end_ms);
  CHECK(bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
}

// Pellet loading turned off before a poll showed it, and how long the polls then read the run with the feeder
// bit off.
constexpr uint32_t PELLET_LOADING_OFF_AFTER_ON_MS = 350;
constexpr uint32_t MOTOR_RUN_WITH_FEEDER_OFF_MS = 1200;

// Turns pellet loading on and off again before a poll showed it, then shows the motor run with the feeder bit
// off, as the stove does, and runs until a poll read it. The stand-in stove shows only what the test sets.
static void turn_pellet_loading_off_before_a_poll_showed_it(SimulatedBench &bench) {
  bench.wire.ignores_motor_runs = true;
  const size_t sent_before = bench.sent.size();
  CHECK(bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "switch Pellet loading"));
  bench.run(PELLET_LOADING_OFF_AFTER_ON_MS);
  CHECK(bench.stove.send_command(codes::PELLET_LOADING, 0.0f, bench.now_ms, "switch Pellet loading"));
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent("0143050000000000", sent_before); steps++) {
    bench.step();
  }
  CHECK(bench.has_sent("0143050000000000", sent_before));
  bench.wire.input[test_support::LOGIC_STATE_REGISTER] = test_support::LOGIC_STATE_MOTOR_RUN;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.stove.is_motor_run_on(codes::BURNER_CLEANING); steps++) {
    bench.step();
    CHECK(!bench.stove.is_motor_run_shown_on(codes::PELLET_LOADING, bench.now_ms));
  }
  CHECK(bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
}

TEST(burner_cleaning_never_shows_on_after_pellet_loading_was_turned_off_before_a_poll_showed_it) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  turn_pellet_loading_off_before_a_poll_showed_it(bench);
  CHECK(!bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
  const uint32_t motor_run_read_ms = bench.now_ms;
  bool is_burner_cleaning_shown = false;
  bool is_pellet_loading_shown = false;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.results.size() < results_before + 2; steps++) {
    if (bench.now_ms - motor_run_read_ms >= MOTOR_RUN_WITH_FEEDER_OFF_MS) {
      bench.wire.input[test_support::LOGIC_STATE_REGISTER] = test_support::LOGIC_STATE_OFF;
    }
    bench.step();
    is_burner_cleaning_shown =
        is_burner_cleaning_shown || bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms);
    is_pellet_loading_shown =
        is_pellet_loading_shown || bench.stove.is_motor_run_shown_on(codes::PELLET_LOADING, bench.now_ms);
  }
  CHECK(!is_burner_cleaning_shown);
  CHECK(!is_pellet_loading_shown);
  CHECK_TEXT(bench.result(results_before), "D100=1 not confirmed by the stove");
  CHECK_TEXT(bench.result(results_before + 1), "D100=0 confirmed");
  bench.run(bench.stove.feeder_off_before_motor_run_end_ms + 1000);
  CHECK(!bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
}

TEST(a_motor_run_that_stays_on_after_such_a_pellet_loading_shows_as_burner_cleaning_once_the_wait_is_over) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  turn_pellet_loading_off_before_a_poll_showed_it(bench);
  // The motor run stays on with the feeder bit off: a burner cleaning. The start ends unconfirmed, then the wait
  bool is_burner_cleaning_shown = false;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.results.size() < results_before + 2; steps++) {
    bench.step();
    is_burner_cleaning_shown =
        is_burner_cleaning_shown || bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms);
  }
  CHECK_TEXT(bench.result(results_before), "D100=1 not confirmed by the stove");
  CHECK(!is_burner_cleaning_shown);
  bench.run(bench.stove.feeder_off_before_motor_run_end_ms + 100);
  CHECK(bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
  bench.wire.ignores_motor_runs = false;
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed");
  CHECK(!bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
}

TEST(a_burner_cleaning_off_is_sent_while_burner_cleaning_stays_hidden_after_such_a_pellet_loading) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  turn_pellet_loading_off_before_a_poll_showed_it(bench);
  CHECK(!bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
  bench.wire.ignores_motor_runs = false;
  const size_t sent_before = bench.sent.size();
  CHECK(bench.stove.send_command(codes::BURNER_CLEANING, 0.0f, bench.now_ms, "switch Burner cleaning"));
  bench.run(1500);
  CHECK(bench.has_sent("0143060000000000", sent_before));
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_OFF);
}

// CHRONO

TEST(a_chrono_field_is_changed_by_writing_its_whole_program) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, "Z312", 120.0f), "Z312=120 confirmed");
  CHECK(bench.has_sent("01431305000008123c0100", sent_before));
  CHECK_TEXT(bench.stove.get_string("Z312"), "02:00");
}

TEST(a_chrono_program_whose_start_would_not_be_before_its_stop_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "Z311", 60.0f), "Z311=60 not sent: not a valid value");
  CHECK(!bench.has_sent("01431305"));
}

TEST(a_chrono_field_already_held_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "Z313", 18.0f), "Z313=18 confirmed: already set");
  CHECK(!bench.has_sent("01431305"));
}

// NOT SENT

TEST(a_read_only_code_or_an_unknown_code_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  CHECK_TEXT(send(bench, "D508", 20.0f), "D508=20 not sent: the code cannot be written");
  CHECK_TEXT(send(bench, "C202", -40.0f), "C202=-40 not sent: the code cannot be written");
  CHECK_TEXT(send(bench, "Q123", 1.0f), "Q123=1 not sent: the code cannot be written");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), sent_before);
}

TEST(no_command_is_sent_while_the_link_is_down) {
  SimulatedBench bench;
  bench.wire.is_silent = true;
  bench.run(1000);
  CHECK(!bench.stove.send_command("E600", 2.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.stove.last_command_result, "E600=2 not sent: no link to the stove");
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  CHECK(!bench.stove.send_command(codes::ALARM, 0.0f, bench.now_ms, "test"));
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_read_only_board_sends_no_command) {
  SimulatedBench bench;
  bench.bus.read_only = true;
  start(bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 not sent: the board is set to read only");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: the board is set to read only");
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: the board is set to read only");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 not sent: the board is set to read only");
  CHECK_TEXT(send(bench, "Z312", 120.0f), "Z312=120 not sent: the board is set to read only");
  bench.run(2000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_value_with_decimals_shows_them_in_its_result) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "D508", 20.5f), "D508=20.50 not sent: the code cannot be written");
}

TEST(an_on_off_setting_takes_only_0_or_1) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 7.0f), "F000=7 not sent: not a valid value");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, NAN), "F000=nan not sent: not a valid value");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, -1.0f), "F000=-1 not sent: not a valid value");
  CHECK_TEXT(send(bench, "F004", 0.5f), "F004=0.50 not sent: not a valid value");
  bench.run(1500);
  CHECK(!bench.has_sent("0110", sent_before));
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  // The refused values did not count as a start: the next one is not limited
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_motor_run_takes_only_0_or_1) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 2.0f), "D100=2 not sent: not a valid value");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, NAN), "D104=nan not sent: not a valid value");
  bench.run(1500);
  CHECK_EQUAL(motor_run_frames(bench), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_chrono_value_over_255_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // Z313: byte 3 of the first program
  CHECK_TEXT(send(bench, "Z313", 256.0f), "Z313=256 not sent: not a valid value");
  bench.run(1500);
  CHECK(!bench.has_sent("01431305"));
}

TEST(a_chrono_day_takes_only_0_or_1) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // Z320: the first day bit of the first program
  CHECK_TEXT(send(bench, "Z320", 2.0f), "Z320=2 not sent: not a valid value");
  bench.run(1500);
  CHECK(!bench.has_sent("01431305"));
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

// PAIRED SETTINGS

TEST(two_settings_of_adjacent_registers_are_written_in_one_request) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed");
  CHECK(bench.has_sent("0110001d00020400030003", sent_before));
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  CHECK_EQUAL(bench.stove.get_number("E617"), 3.0f);
  CHECK_EQUAL(bench.stove.get_number("E618"), 3.0f);
}

TEST(a_pair_is_already_set_only_when_both_hold_the_value) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed");
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed: already set");
  bench.wire.holding[0x001D] = 0;
  bench.run(1500);
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed");
  // The second register alone holds another value
  bench.wire.holding[0x001E] = 0;
  bench.run(1500);
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before + 1);
  CHECK_EQUAL(bench.wire.holding[0x001E], 3);
}

TEST(a_pair_outside_the_limits_of_either_setting_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send_pair(bench, "E617", "E618", 11.0f), "E617+E618=11 not sent: outside the stove's limits");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_pair_of_registers_that_are_not_adjacent_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send_pair(bench, "E600", "E618", 1.0f), "E600+E618=1 not sent: the code cannot be written");
}

TEST(a_pair_never_writes_the_start_or_the_alarm) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  turn_power_bit_off(bench);
  bench.run(1500);
  // F000 (0x0007) and E001 (0x0008) are adjacent: only the bit row keeps the pair out
  CHECK_TEXT(send_pair(bench, "F000", "E001", 1.0f), "F000+E001=1 not sent: the code cannot be written");
  CHECK_TEXT(send_pair(bench, "D012", "E001", 0.0f), "D012+E001=0 not sent: the code cannot be written");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(a_pair_outside_the_narrower_limits_of_its_first_setting_is_not_sent) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // E617 takes 0 to 2, E618 keeps its recorded limits
  bench.wire.limits[0x001D] = {0x00, 0x00, 0x00, 0x02, 0x01};
  bench.run_until_ready();
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 not sent: outside the stove's limits");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_pair_outside_the_narrower_limits_of_its_second_setting_is_not_sent) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // E618 takes 0 to 2, E617 keeps its recorded limits
  bench.wire.limits[0x001E] = {0x00, 0x00, 0x00, 0x02, 0x01};
  bench.run_until_ready();
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 not sent: outside the stove's limits");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_value_queued_behind_another_write_of_its_register_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // E600 holds 1: the second command is not "already set" while the first one waits
  bench.stove.send_command("E600", 2.0f, bench.now_ms, "test");
  bench.stove.send_command("E600", 1.0f, bench.now_ms, "test");
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=2 confirmed");
  CHECK_TEXT(bench.result(1), "E600=1 confirmed");
  CHECK_EQUAL(bench.stove.get_number("E600"), 1.0f);
}

TEST(a_pair_queued_behind_another_write_of_its_registers_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed");
  // E617 and E618 hold 3: the pair is not "already set" while the write of E617 waits
  bench.stove.send_command("E617", 4.0f, bench.now_ms, "test");
  bench.stove.send_command_pair("E617", "E618", 3.0f, bench.now_ms, "test");
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), 3u);
  CHECK_TEXT(bench.result(1), "E617=4 confirmed");
  CHECK_TEXT(bench.result(2), "E617+E618=3 confirmed");
  CHECK_EQUAL(bench.stove.get_number("E617"), 3.0f);
}

// SOURCE

TEST(a_command_logs_its_source_when_taken_and_with_its_result) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.stove.send_command("E600", 2.0f, bench.now_ms, "number Power level");
  bench.run(1500);
  CHECK_EQUAL(bench.taken_lines.size(), 1u);
  CHECK_TEXT(bench.taken_lines[0], "E600=2 from number Power level: taken");
  CHECK_TEXT(bench.sources.back(), "number Power level");
}

// RATE LIMIT

TEST(a_start_repeated_within_the_rate_limit_is_refused) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: repeated too soon");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
  bench.run(bench.stove.start_rate_limit_ms);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_start_is_refused_until_the_rate_limit_has_passed_to_the_millisecond) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const uint32_t start_taken_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  while (bench.now_ms - start_taken_ms < bench.stove.start_rate_limit_ms - test_support::STEP_MS) {
    bench.step();
  }
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: repeated too soon");
  // No stove loop in this step: the check of the command alone decides, not the loop that ends the limit
  bench.runs_stove_loop = false;
  bench.step();
  CHECK_EQUAL(bench.now_ms - start_taken_ms, bench.stove.start_rate_limit_ms);
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  bench.runs_stove_loop = true;
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "F000=1 confirmed");
}

TEST(a_start_asked_one_millisecond_before_the_rate_limit_ends_is_refused) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const uint32_t start_taken_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  while (bench.now_ms - start_taken_ms < bench.stove.start_rate_limit_ms - test_support::STEP_MS) {
    bench.step();
  }
  const uint32_t asked_ms = start_taken_ms + bench.stove.start_rate_limit_ms - 1;
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, asked_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: repeated too soon");
}

TEST(the_rate_limit_does_not_read_the_wait_before_a_motor_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.stove.motor_run_after_stove_start_ms = 2 * bench.stove.start_rate_limit_ms;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  bench.run(bench.stove.start_rate_limit_ms);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_value_other_than_0_or_1_for_the_stove_within_the_rate_limit_is_not_a_valid_value) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 7.0f), "F000=7 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
}

TEST(a_start_while_the_stove_is_extinguishing_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // D009 = 4: extinguishing. The start does not read the stove state's value
  bench.wire.input[STATE_REGISTER] = STATE_EXTINGUISHING;
  bench.run(1500);
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), 4.0f);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_start_while_the_stove_state_is_outside_1_to_5_is_not_sent) {
  const uint16_t outside_states[] = {0, 6, 0xFFFF};
  for (const uint16_t state : outside_states) {
    SimulatedBench bench;
    start(bench, "poll-round-off.txt");
    const size_t sent_before = bench.sent.size();
    bench.wire.input[STATE_REGISTER] = state;
    bench.run(1500);
    CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the stove's state is not read yet");
    CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
  }
}

TEST(a_start_while_the_stove_resets_after_a_power_cut_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  // The stove reads logic state 0 (Reset) and stove state 0 while it resets: for about 21 s, from 11 to 12 s
  // after its power comes back
  bench.wire.input[test_support::LOGIC_STATE_REGISTER] = 0;
  bench.wire.input[STATE_REGISTER] = 0;
  bench.run(1500);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the stove's state is not read yet");
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
}

TEST(manual_mode_while_the_stove_state_is_outside_1_to_5_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.input[STATE_REGISTER] = 0;
  bench.run(1500);
  CHECK_TEXT(send(bench, "F001", 0.0f), "F001=0 not sent: the stove's state is not read yet");
}

TEST(a_start_with_the_logic_state_0_and_a_known_stove_state_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.input[test_support::LOGIC_STATE_REGISTER] = 0;
  bench.run(1500);
  CHECK_EQUAL(bench.stove.get_number(codes::LOGIC_STATE), 0.0f);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_clear_while_the_stove_state_is_outside_1_to_5_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.wire.input[STATE_REGISTER] = 0;
  bench.run(1500);
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: the stove's state is not read yet");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(a_stop_is_sent_while_max_waiting_writes_wait) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "test"));
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "F000=0 confirmed");
}

TEST(a_stop_is_refused_once_twice_max_waiting_writes_wait) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  // The stove stop below takes the last place
  for (size_t index = 1; index < bench.bus.max_waiting_writes; index++) {
    CHECK(bench.bus.run_motor(command_groups::PELLET_FEEDER, false, bench.now_ms, [](WriteResult) {}));
  }
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "test"));
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=0 not sent: too many commands waiting");
}

TEST(a_clear_repeated_within_the_rate_limit_is_refused) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(1000);
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: repeated too soon");
  bench.run(bench.stove.confirmation_timeout_ms);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
}

TEST(a_start_refused_before_it_was_sent_does_not_count_toward_the_rate_limit) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  CHECK(!bench.stove.send_start(bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: alarm present, clear it first");
  // The alarm clears at the stove
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(1500);
  bench.stove.send_start(bench.now_ms, "test");
  bench.run(1500);
  CHECK_TEXT(bench.last_result(), "F000=1 confirmed");
}

TEST(a_start_the_bus_did_not_take_does_not_count_toward_the_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: too many commands waiting");
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  CHECK(bench.taken_lines.empty());
  bench.run(3000);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_start_already_set_does_not_count_toward_the_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed: already set");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_start_asked_for_again_from_the_result_of_one_already_set_also_ends_already_set) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  send_once_from_the_next_result(bench, codes::STOVE_POWER, 1.0f);
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test");
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  CHECK_EQUAL(bench.results.size(), results_before + 2);
  CHECK_TEXT(bench.result(results_before), "F000=1 confirmed: already set");
  CHECK_TEXT(bench.result(results_before + 1), "F000=1 confirmed: already set");
  CHECK_EQUAL(bench.stove.commands_taken_count, 2u);
}

TEST(a_start_already_set_leaves_the_rate_limit_of_a_later_start_of_its_code) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  const uint32_t start_rate_limit_ms = bench.stove.start_rate_limit_ms;
  const size_t first_start_result_index = bench.results.size();
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  // No limit while the second start is asked for: both are on the bus at once
  bench.stove.start_rate_limit_ms = 0;
  // 1 ms later, so the first start's "already set" end leaves this start's taken time
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms + 1, "test"));
  bench.stove.start_rate_limit_ms = start_rate_limit_ms;
  run_until_result(bench, first_start_result_index);
  CHECK_EQUAL(bench.results.size(), first_start_result_index + 1);
  CHECK_TEXT(bench.result(first_start_result_index), "F000=1 confirmed: already set");
  // A third start, refused at once, ends before the second
  const size_t third_start_result_index = bench.results.size();
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.result(third_start_result_index), "F000=1 not sent: repeated too soon");
  const size_t second_start_result_index = third_start_result_index + 1;
  run_until_result(bench, second_start_result_index);
  CHECK_EQUAL(bench.results.size(), second_start_result_index + 1);
  CHECK_TEXT(bench.result(second_start_result_index), "F000=1 confirmed: already set");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed: already set");
}

TEST(the_rate_limit_holds_across_the_millisecond_wrap) {
  SimulatedBench bench(UINT32_MAX - 20000);
  start(bench, "poll-round-off.txt");
  // The start goes out just before the wrap, the repeat after it
  bench.run(UINT32_MAX - bench.now_ms - 1000);
  CHECK(bench.now_ms > UINT32_MAX - 2000);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  bench.run(1500);
  CHECK(bench.now_ms < bench.stove.start_rate_limit_ms);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: repeated too soon");
  bench.run(bench.stove.start_rate_limit_ms);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(no_start_is_refused_when_the_millisecond_clock_reads_the_time_of_the_last_stove_start_again) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const uint32_t start_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  bench.run(bench.stove.start_rate_limit_ms + 1000);
  // 49.7 days after that start the 32-bit clock reads its time again; the link comes back after the jump
  bench.jump(start_ms - bench.now_ms);
  bench.run_until_ready();
  CHECK(bench.now_ms - start_ms < bench.stove.start_rate_limit_ms);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  bench.run(bench.stove.start_after_motor_run_start_ms);
  CHECK(bench.now_ms - start_ms < bench.stove.start_rate_limit_ms);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_stop_is_never_rate_limited) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: repeated too soon");
  bench.run(bench.stove.start_after_motor_run_start_ms);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
}

TEST(each_code_has_its_own_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  bench.run(bench.stove.start_after_motor_run_start_ms);
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
}

TEST(a_motor_run_start_within_the_rate_limit_is_refused_before_its_other_checks) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK(bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  const size_t frames_before = motor_run_frames(bench);
  // The run shows, which also refuses a start: the rate limit is named first
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: repeated too soon");
  CHECK_EQUAL(motor_run_frames(bench), frames_before);
}

TEST(a_clear_takes_nothing_from_the_rate_limit_of_a_stove_start) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  CHECK_TEXT(clear_alarm(bench), "D012=0 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(eco_stop_off_and_room_thermostat_off_each_have_their_own_rate_limit_and_on_has_none) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  turn_eco_stop_and_room_thermostat_on(bench);
  bench.run_until_ready();
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 confirmed");
  CHECK_TEXT(send(bench, codes::ROOM_THERMOSTAT, 0.0f), "F003=0 confirmed");
  CHECK_TEXT(send(bench, codes::ECO_STOP, 1.0f), "F004=1 confirmed");
  CHECK_TEXT(send(bench, codes::ROOM_THERMOSTAT, 1.0f), "F003=1 confirmed");
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 not sent: repeated too soon");
  CHECK_TEXT(send(bench, codes::ROOM_THERMOSTAT, 0.0f), "F003=0 not sent: repeated too soon");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  bench.run(bench.stove.start_rate_limit_ms);
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 confirmed");
}

TEST(manual_mode_has_its_own_rate_limit_and_automatic_has_none) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  turn_eco_stop_and_room_thermostat_on(bench);
  turn_automatic_mode_on(bench);
  bench.run_until_ready();
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 confirmed");
  CHECK_TEXT(send(bench, codes::MODE, 1.0f), "F001=1 confirmed");
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 not sent: repeated too soon");
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 confirmed");
  CHECK_TEXT(send(bench, codes::ROOM_THERMOSTAT, 0.0f), "F003=0 confirmed");
  bench.run(bench.stove.start_rate_limit_ms);
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 confirmed");
}

TEST(manual_mode_is_refused_until_its_rate_limit_has_passed_to_the_millisecond) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  turn_automatic_mode_on(bench);
  bench.run_until_ready();
  const uint32_t start_taken_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 confirmed");
  CHECK_TEXT(send(bench, codes::MODE, 1.0f), "F001=1 confirmed");
  while (bench.now_ms - start_taken_ms < bench.stove.start_rate_limit_ms - test_support::STEP_MS) {
    bench.step();
  }
  CHECK(!bench.stove.send_command(codes::MODE, 0.0f, start_taken_ms + bench.stove.start_rate_limit_ms - 1, "test"));
  CHECK_TEXT(bench.last_result(), "F001=0 not sent: repeated too soon");
  // No stove loop in this step: the check of the command alone decides, not the loop that ends the limit
  bench.runs_stove_loop = false;
  bench.step();
  CHECK_EQUAL(bench.now_ms - start_taken_ms, bench.stove.start_rate_limit_ms);
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::MODE, 0.0f, bench.now_ms, "test"));
  bench.runs_stove_loop = true;
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "F001=0 confirmed");
}

TEST(manual_mode_already_set_does_not_count_toward_the_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 confirmed: already set");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 confirmed: already set");
  CHECK_TEXT(send(bench, codes::MODE, 1.0f), "F001=1 confirmed");
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 confirmed");
}

TEST(manual_mode_is_sent_while_the_stove_burns_and_after_an_eco_stop) {
  SimulatedBench burning_bench;
  burning_bench.wire.load("poll-round-on.txt");
  burning_bench.wire.load("limits.txt");
  turn_automatic_mode_on(burning_bench);
  burning_bench.run_until_ready();
  CHECK_TEXT(send(burning_bench, codes::MODE, 0.0f), "F001=0 confirmed");

  // Eco stop in automatic: the stove off, F000 and F004 on
  SimulatedBench eco_stop_bench;
  eco_stop_bench.wire.load("poll-round-off.txt");
  eco_stop_bench.wire.load("limits.txt");
  eco_stop_bench.wire.holding[POWER_REGISTER] |= POWER_MASK;
  eco_stop_bench.wire.holding[ECO_STOP_REGISTER] |= ECO_STOP_MASK;
  turn_automatic_mode_on(eco_stop_bench);
  eco_stop_bench.run_until_ready();
  CHECK_EQUAL(eco_stop_bench.stove.get_number(codes::STATE), static_cast<float>(stove_profile().state_off));
  CHECK_TEXT(send(eco_stop_bench, codes::MODE, 0.0f), "F001=0 confirmed");
  CHECK_TEXT(send(eco_stop_bench, codes::MODE, 1.0f), "F001=1 confirmed");
  CHECK_TEXT(send(eco_stop_bench, codes::MODE, 0.0f), "F001=0 not sent: repeated too soon");
}

TEST(eco_stop_off_and_room_thermostat_off_already_set_do_not_count_toward_the_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.holding[ECO_STOP_REGISTER] &= static_cast<uint16_t>(~ECO_STOP_MASK);
  bench.run(1500);
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 confirmed: already set");
  CHECK_TEXT(send(bench, codes::ECO_STOP, 1.0f), "F004=1 confirmed");
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 confirmed");
}

// STARTS AND ALARMS

TEST(a_start_is_refused_while_an_alarm_is_present) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.stove.send_start(bench.now_ms, "thermostat");
  bench.run(1500);
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: alarm present, clear it first");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(a_start_is_refused_while_the_alarm_is_unread) {
  SimulatedBench bench;
  // The firmware code is read in the same block as the alarm
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  bench.run_until_connected();
  bench.stove.send_start(bench.now_ms, "thermostat");
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: the alarm is not read yet");
  bench.run(300);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(a_start_with_no_alarm_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.stove.send_start(bench.now_ms, "switch Stove");
  bench.run(1500);
  CHECK_TEXT(bench.last_result(), "F000=1 confirmed");
}

TEST(a_clear_is_not_sent_while_the_alarm_is_unread) {
  SimulatedBench bench;
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  bench.run_until_connected();
  bench.stove.send_clear_alarm(bench.now_ms, "test");
  CHECK_TEXT(bench.last_result(), "D012=0 not sent: the alarm is not read yet");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(a_clear_with_the_power_bit_on_writes_nothing_after_it) {
  SimulatedBench bench;
  // The recorded stove keeps F000 on during its alarm
  start(bench, "poll-round-alarm.txt");
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "D012=0 confirmed");
  CHECK_TEXT(bench.sources[0], CLEAR_ALARM_SOURCE);
  CHECK(!bench.has_sent(POWER_READ_HEX));
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK(!bench.stove.has_alarm());
}

TEST(a_clear_with_the_power_bit_off_sends_no_start) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  const size_t sent_before = bench.sent.size();
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "D012=0 confirmed");
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
}

TEST(a_clear_the_stove_reports_late_is_confirmed_and_sends_no_start) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  const size_t sent_before = bench.sent.size();
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  // The stove clears its alarm 6 s after the press: past the age a command may wait, within the confirmation
  bench.run(6000);
  CHECK_EQUAL(bench.results.size(), 0u);
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "D012=0 confirmed");
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
}

TEST(a_clear_pressed_twice_is_sent_once) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "D012=0 not sent: repeated too soon");
  CHECK_TEXT(bench.result(1), "D012=0 confirmed");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
  CHECK_EQUAL(power_writes(bench, true), 0u);
}

TEST(a_stove_that_does_not_relight_after_a_clear_is_started_with_the_stove_switch) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  CHECK_TEXT(clear_alarm(bench), "D012=0 confirmed");
  bench.run(1500);
  const size_t sent_before = bench.sent.size();
  CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
  bench.run(1500);
  CHECK_TEXT(bench.last_result(), "F000=1 confirmed");
  CHECK_EQUAL(power_writes(bench, true, sent_before), 1u);
}

TEST(a_stove_stop_while_the_clear_waits_is_written_and_the_clear_ends_alone) {
  SimulatedBench bench;
  // The recorded stove keeps F000 on during its alarm: the stop is a real write
  start(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(1000);
  CHECK_EQUAL(bench.results.size(), 0u);
  bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove");
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "F000=0 confirmed");
  CHECK_TEXT(bench.result(1), "D012=0 confirmed");
  CHECK_EQUAL(power_writes(bench, false), 1u);
  CHECK_EQUAL(power_writes(bench, true), 0u);
}

TEST(eco_stop_off_and_room_thermostat_off_are_refused_while_an_alarm_is_present_and_on_is_sent) {
  SimulatedBench bench;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  turn_eco_stop_and_room_thermostat_on(bench);
  bench.run_until_ready();
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 not sent: alarm present, clear it first");
  CHECK_TEXT(send(bench, codes::ROOM_THERMOSTAT, 0.0f), "F003=0 not sent: alarm present, clear it first");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_TEXT(send(bench, codes::ECO_STOP, 1.0f), "F004=1 confirmed: already set");
  // Refused ones do not count: once the alarm is cleared both go out
  CHECK_TEXT(clear_alarm(bench), "D012=0 confirmed");
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 confirmed");
  CHECK_TEXT(send(bench, codes::ROOM_THERMOSTAT, 0.0f), "F003=0 confirmed");
}

TEST(manual_mode_is_refused_while_an_alarm_is_present_also_when_already_set_and_automatic_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, 0);
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 not sent: alarm present, clear it first");
  CHECK_TEXT(send(bench, codes::MODE, 1.0f), "F001=1 confirmed");
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 not sent: alarm present, clear it first");
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
  // Refused ones do not count: once the alarm is cleared it goes out
  CHECK_TEXT(clear_alarm(bench), "D012=0 confirmed");
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 confirmed");
}

TEST(a_start_sent_as_a_plain_command_is_refused_while_an_alarm_is_present) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: alarm present, clear it first");
  bench.run(1500);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(both_start_paths_send_nothing_on_a_read_only_board) {
  SimulatedBench bench;
  bench.bus.read_only = true;
  start(bench, "poll-round-alarm.txt");
  CHECK(!bench.stove.send_start(bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: the board is set to read only");
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: the board is set to read only");
  bench.run(1500);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(both_start_paths_send_nothing_on_a_firmware_the_table_does_not_list) {
  SimulatedBench bench;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  bench.wire.input[0x0003] = 7;
  bench.run_until_ready();
  CHECK(!bench.stove.send_start(bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: unknown controller firmware");
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: unknown controller firmware");
  bench.run(1500);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(both_start_paths_send_nothing_while_the_link_is_down_and_nothing_once_it_is_back) {
  SimulatedBench bench;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  turn_power_bit_off(bench);
  bench.wire.is_silent = true;
  bench.run(1000);
  CHECK(!bench.stove.send_start(bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: no link to the stove");
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: no link to the stove");
  const size_t results_before = bench.results.size();
  // The link comes back and the stove clears its alarm by itself
  bench.wire.is_silent = false;
  bench.run_until_ready();
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(bench.stove.confirmation_timeout_ms + 2000);
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  CHECK_EQUAL(power_writes(bench, true), 0u);
}

TEST(a_clear_with_no_alarm_sends_nothing) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "D012=0 confirmed: already set");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_clear_the_stove_does_not_report_ends_not_confirmed) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(bench.stove.confirmation_timeout_ms + 2000);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "D012=0 not confirmed by the stove");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_clear_the_stove_refuses_ends_refused) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  bench.wire.refuses_clear_alarm = true;
  CHECK_TEXT(clear_alarm(bench), "D012=0 refused by the stove (exception 1)");
  bench.run(bench.stove.confirmation_timeout_ms + 2000);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_clear_whose_answer_is_lost_ends_with_no_answer) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  // The stand-in stove clears its alarm and its answer does not arrive
  bench.wire.unanswered_function = functions::CLEAR_ALARM;
  CHECK_TEXT(clear_alarm(bench), "D012=0 no answer from the stove");
  bench.run(bench.stove.confirmation_timeout_ms + 2000);
  CHECK(!bench.stove.has_alarm());
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

// THE AGE OF THE ALARM AND THE STOVE STATE

static void check_no_motor_run_is_started(SimulatedBench &bench, const std::string &result_text);
static void let_the_input_registers_go_stale(SimulatedBench &bench);

// The detail for the log of a start refused one step past START_STATE_MAX_AGE_MS.
static const std::string READ_TOO_LONG_AGO_DETAIL = "read 1.6 s ago: D012";

// Leaves the input registers unanswered and runs until their last good read is `age_ms` old.
static void run_until_the_input_registers_were_read_ms_ago(SimulatedBench &bench, uint32_t age_ms) {
  // A read of the input registers sent in this step gets its answer first
  const auto is_input_read_sent_now = [&bench]() {
    return bench.sent.back()[1] == functions::READ_INPUT_REGISTERS && bench.sent_at_ms.back() == bench.now_ms;
  };
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && is_input_read_sent_now(); steps++) {
    bench.step();
  }
  CHECK(!is_input_read_sent_now());
  uint32_t input_read_ms = 0;
  for (size_t index = 0; index < bench.sent.size(); index++) {
    if (bench.sent[index][1] == functions::READ_INPUT_REGISTERS) {
      input_read_ms = bench.sent_at_ms[index];
    }
  }
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  while (bench.now_ms - input_read_ms < age_ms) {
    bench.step();
  }
  CHECK_EQUAL(bench.now_ms - input_read_ms, age_ms);
  uint32_t read_ms = 0;
  CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, STATE_REGISTER, read_ms));
  CHECK_EQUAL(read_ms, input_read_ms);
  CHECK(bench.stove.has_value(codes::ALARM));
  CHECK(bench.stove.has_value(codes::STATE));
}

TEST(every_start_type_command_is_refused_when_the_alarm_and_the_state_were_read_too_long_ago) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  turn_eco_stop_and_room_thermostat_on(bench);
  bench.run_until_ready();
  run_until_the_input_registers_were_read_ms_ago(bench, START_STATE_MAX_AGE_MS + test_support::STEP_MS);
  check_no_stove_start_is_sent(bench, STATE_NOT_READ_TEXT);
  CHECK_TEXT(bench.last_detail(), READ_TOO_LONG_AGO_DETAIL);
  check_no_motor_run_is_started(bench, STATE_NOT_READ_TEXT);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_start_is_taken_with_the_alarm_and_the_state_read_exactly_the_age_ago_and_refused_one_step_later) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  run_until_the_input_registers_were_read_ms_ago(bench, START_STATE_MAX_AGE_MS);
  CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.taken_lines.back(), "F000=1 from switch Stove: taken");

  SimulatedBench later_bench;
  start_with_the_power_bit_off(later_bench, "poll-round-off.txt");
  run_until_the_input_registers_were_read_ms_ago(later_bench, START_STATE_MAX_AGE_MS + test_support::STEP_MS);
  CHECK(!later_bench.stove.send_start(later_bench.now_ms, "switch Stove"));
  CHECK_TEXT(later_bench.last_result(), "F000=1 " + STATE_NOT_READ_TEXT);
  CHECK_TEXT(later_bench.last_detail(), READ_TOO_LONG_AGO_DETAIL);
  CHECK_TEXT(later_bench.stove.last_command_result, "F000=1 " + STATE_NOT_READ_TEXT);
}

TEST(a_start_is_refused_when_only_the_stove_state_was_read_too_long_ago) {
  const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(codes::STATE);
  BusProfile profile = bus_profile();
  profile.poll_blocks = poll_blocks.data();
  profile.poll_block_count = poll_blocks.size();
  SimulatedBench bench(0, profile);
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  turn_power_bit_off(bench);
  bench.run_until_ready();
  bench.run(1500);
  // A read of a register the stand-in stove does not hold is answered with an exception
  bench.wire.input.erase(STATE_REGISTER);
  uint32_t state_read_ms = 0;
  CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, STATE_REGISTER, state_read_ms));
  while (bench.now_ms - state_read_ms <= START_STATE_MAX_AGE_MS + 100) {
    bench.step();
  }
  uint32_t alarm_read_ms = 0;
  CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, test_support::ALARM_REGISTER, alarm_read_ms));
  CHECK(bench.now_ms - alarm_read_ms <= START_STATE_MAX_AGE_MS);
  CHECK(bench.stove.has_value(codes::STATE));
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 " + STATE_NOT_READ_TEXT);
  CHECK_TEXT(bench.last_detail().substr(0, 5), "read ");
  CHECK_TEXT(bench.last_detail().substr(bench.last_detail().size() - 4), "D009");
}

TEST(a_start_asked_for_with_a_time_before_the_last_read_is_taken) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  uint32_t read_ms = 0;
  CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, STATE_REGISTER, read_ms));
  CHECK(bench.stove.send_start(read_ms - test_support::STEP_MS, "switch Stove"));
  CHECK_TEXT(bench.taken_lines.back(), "F000=1 from switch Stove: taken");
}

// The time from the first read of the input registers sent from `first_index` on to the next one; 0 when no
// two were sent.
static uint32_t input_read_interval_ms(const SimulatedBench &bench, size_t first_index) {
  std::vector<uint32_t> input_reads_ms;
  for (size_t index = first_index; index < bench.sent.size() && input_reads_ms.size() < 2; index++) {
    if (bench.sent[index][1] == functions::READ_INPUT_REGISTERS) {
      input_reads_ms.push_back(bench.sent_at_ms[index]);
    }
  }
  return input_reads_ms.size() == 2 ? input_reads_ms[1] - input_reads_ms[0] : 0;
}

// Starts a bench at the wire's speed and the board's loop periods, the stove off and read.
static void start_at_the_wire_speed(SimulatedBench &bench, uint32_t stove_delay_ms) {
  bench.use_wire_speed(stove_delay_ms);
  bench.use_board_loop_timing(BOARD_BUS_LOOP_INTERVAL_MS, false);
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
}

// The time from one read of the input registers to the next at the wire's speed.
static uint32_t poll_round_at_the_wire_speed_ms(uint32_t stove_delay_ms) {
  SimulatedBench bench;
  start_at_the_wire_speed(bench, stove_delay_ms);
  const size_t sent_before = bench.sent.size();
  bench.run(3000);
  return input_read_interval_ms(bench, sent_before);
}

TEST(a_start_asked_at_any_point_of_a_poll_round_at_the_wire_speed_is_taken) {
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    const uint32_t round_ms = poll_round_at_the_wire_speed_ms(stove_delay_ms);
    // At the wire's speed a round outlasts the poll interval, so rounds follow each other with no pause
    CHECK(round_ms > SimulatedBench().bus.poll_interval_ms);
    CHECK(round_ms < START_STATE_MAX_AGE_MS);
    for (uint32_t offset_ms = 0; offset_ms <= round_ms; offset_ms += BOARD_BUS_LOOP_INTERVAL_MS) {
      SimulatedBench bench;
      start_at_the_wire_speed(bench, stove_delay_ms);
      bench.run(offset_ms);
      CHECK(bench.stove.send_start(bench.now_ms + CLIENT_COMMAND_AFTER_BUS_LOOP_MS, "switch Stove"));
      CHECK_TEXT(bench.taken_lines.back(), "F000=1 from switch Stove: taken");
    }
  }
}

// How late the one bus loop held in a poll round runs.
constexpr uint32_t BUS_LOOP_LATE_MS[] = {50, 100};

// Starts a bench at the wire's speed, runs it for `offset_ms`, then holds one bus loop `late_ms` late.
static void start_and_hold_one_bus_loop_late(SimulatedBench &bench, uint32_t offset_ms, uint32_t late_ms,
                                   uint32_t stove_delay_ms) {
  start_at_the_wire_speed(bench, stove_delay_ms);
  bench.run(offset_ms);
  bench.step(BOARD_BUS_LOOP_INTERVAL_MS + late_ms);
}

TEST(a_start_asked_where_the_alarm_read_is_oldest_after_a_bus_loop_held_late_is_taken) {
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    const uint32_t round_ms = poll_round_at_the_wire_speed_ms(stove_delay_ms);
    for (const uint32_t late_ms : BUS_LOOP_LATE_MS) {
      const uint32_t loop_count = (round_ms + late_ms) / BOARD_BUS_LOOP_INTERVAL_MS;
      CHECK(ask_a_start_where_the_alarm_read_is_oldest(
          round_ms, loop_count, [stove_delay_ms, late_ms](SimulatedBench &bench, uint32_t offset_ms) {
            start_and_hold_one_bus_loop_late(bench, offset_ms, late_ms, stove_delay_ms);
          }));
    }
  }
}

// Past the room a poll round leaves under START_STATE_MAX_AGE_MS.
constexpr uint32_t LONG_BUS_LOOP_LATE_MS = 300;
// The time between two board infos in a test, before the offset in a poll round is added.
constexpr uint32_t BOARD_INFO_TEST_INTERVAL_MS = 5000;

TEST(a_start_asked_where_the_alarm_read_is_oldest_after_a_long_late_bus_loop_is_refused_then_taken_at_the_next_read) {
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    const uint32_t round_ms = poll_round_at_the_wire_speed_ms(stove_delay_ms);
    const uint32_t loop_count = (round_ms + LONG_BUS_LOOP_LATE_MS) / BOARD_BUS_LOOP_INTERVAL_MS;
    CHECK(!ask_a_start_where_the_alarm_read_is_oldest(
        round_ms, loop_count, [stove_delay_ms](SimulatedBench &bench, uint32_t offset_ms) {
          start_and_hold_one_bus_loop_late(bench, offset_ms, LONG_BUS_LOOP_LATE_MS, stove_delay_ms);
        }));
  }
}

// Starts a bench at the wire's speed that sends the board info and the clock every `board_info_interval_ms`,
// then runs it until the board info's first write after the one at link-up goes out.
static void start_and_run_until_the_board_info_goes_out(SimulatedBench &bench, uint32_t stove_delay_ms,
                                                        uint32_t board_info_interval_ms) {
  bench.bus.sends_board_info = true;
  BoardInfo info;
  info.is_wifi_connected = true;
  info.ssid = "Example WiFi";
  info.local_time = 0x6B1DFC22;
  bench.bus.set_board_info(info);
  bench.bus.board_info_interval_ms = board_info_interval_ms;
  start_at_the_wire_speed(bench, stove_delay_ms);
  const size_t sent_before = bench.sent.size();
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX &&
                      !bench.has_sent(BOARD_INFO_WRITE_PREFIX_HEX, sent_before);
       steps++) {
    bench.step();
  }
  CHECK(bench.has_sent(BOARD_INFO_WRITE_PREFIX_HEX, sent_before));
}

TEST(a_start_asked_where_the_alarm_read_is_oldest_after_the_board_info_is_refused_then_taken_at_the_next_read) {
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    const uint32_t round_ms = poll_round_at_the_wire_speed_ms(stove_delay_ms);
    // The board info's writes and the clock, then the next read of the alarm
    const uint32_t loop_count = 2 * round_ms / BOARD_BUS_LOOP_INTERVAL_MS;
    CHECK(!ask_a_start_where_the_alarm_read_is_oldest(
        round_ms, loop_count, [stove_delay_ms](SimulatedBench &bench, uint32_t offset_ms) {
          start_and_run_until_the_board_info_goes_out(bench, stove_delay_ms, BOARD_INFO_TEST_INTERVAL_MS + offset_ms);
        }));
  }
}

// Runs until a read of the input registers has just gone out, raises an alarm on the stand-in stove, which built
// its answer before, then holds the next bus loop `late_ms` late.
static void hold_one_bus_loop_late_over_the_input_answer(SimulatedBench &bench, uint32_t late_ms) {
  run_until_an_input_read_is_out(bench);
  bench.wire.input[test_support::ALARM_REGISTER] = 5;
  bench.step(BOARD_BUS_LOOP_INTERVAL_MS + late_ms);
}

// The text of a start refused for an alarm the master read.
static const std::string ALARM_PRESENT_TEXT = "F000=1 not sent: alarm present, clear it first";

// Runs until the master reads the alarm the stand-in stove raised, then checks that a start is refused for it.
static void check_a_start_is_refused_for_the_alarm_at_the_next_read(SimulatedBench &bench) {
  const auto is_alarm_read = [&bench]() { return bench.stove.has_value(codes::ALARM) && bench.stove.has_alarm(); };
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !is_alarm_read(); steps++) {
    bench.step();
  }
  CHECK(bench.stove.has_alarm());
  CHECK(!bench.stove.send_start(bench.now_ms + CLIENT_COMMAND_AFTER_BUS_LOOP_MS, "switch Stove"));
  CHECK_TEXT(bench.last_result(), ALARM_PRESENT_TEXT);
}

TEST(a_start_asked_after_a_bus_loop_held_late_over_the_input_answer_is_refused_past_the_age) {
  struct HeldLoop {
    uint32_t late_ms;
    // Empty: the start is taken
    const char *refusal_detail;
  };
  const HeldLoop held_loops[] = {
      {300, ""}, {1000, ""}, {1500, "read 1.6 s ago: D012"}, {3000, "read 3.1 s ago: D012"}};
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    for (const HeldLoop &held_loop : held_loops) {
      for (const uint32_t asked_after_ms : {0u, CLIENT_COMMAND_AFTER_BUS_LOOP_MS}) {
        SimulatedBench bench;
        start_at_the_wire_speed(bench, stove_delay_ms);
        hold_one_bus_loop_late_over_the_input_answer(bench, held_loop.late_ms);
        const uint32_t asked_ms = bench.now_ms + asked_after_ms;
        const uint32_t age_ms = alarm_read_age_ms(bench, asked_ms);
        CHECK_EQUAL(age_ms, BOARD_BUS_LOOP_INTERVAL_MS + held_loop.late_ms + asked_after_ms);
        if (std::string(held_loop.refusal_detail).empty()) {
          CHECK(age_ms <= START_STATE_MAX_AGE_MS);
          CHECK(bench.stove.send_start(asked_ms, "switch Stove"));
          CHECK_TEXT(bench.taken_lines.back(), "F000=1 from switch Stove: taken");
          continue;
        }
        const size_t sent_before = bench.sent.size();
        CHECK(!bench.stove.send_start(asked_ms, "switch Stove"));
        CHECK_TEXT(bench.last_result(), "F000=1 " + STATE_NOT_READ_TEXT);
        CHECK_TEXT(bench.last_detail(), held_loop.refusal_detail);
        CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, asked_ms, "switch Stove"));
        CHECK_TEXT(bench.taken_lines.back(), "F000=0 from switch Stove: taken");
        CHECK(bench.stove.send_command("E600", 2.0f, asked_ms, "number Power level"));
        CHECK_TEXT(bench.taken_lines.back(), "E600=2 from number Power level: taken");
        check_a_start_is_refused_for_the_alarm_at_the_next_read(bench);
        CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
      }
    }
  }
}

TEST(a_start_taken_before_an_alarm_is_read_is_still_sent) {
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench bench;
    // The stove's own way: by default the board's stop at the new alarm drops this start
    bench.stove.allow_stove_to_stay_on_during_alarm = true;
    start_at_the_wire_speed(bench, stove_delay_ms);
    // The stand-in stove builds the answer of the next input read with the alarm
    bench.wire.input[test_support::ALARM_REGISTER] = 5;
    run_until_an_input_read_is_out(bench);
    const size_t sent_before = bench.sent.size();
    CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
    bool is_alarm_read_before_the_write = false;
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && power_writes(bench, true, sent_before) == 0; steps++) {
      is_alarm_read_before_the_write = bench.stove.has_alarm();
      bench.step();
    }
    CHECK(is_alarm_read_before_the_write);
    CHECK_EQUAL(power_writes(bench, true, sent_before), 1u);
  }
}

// How late the one bus loop held over the input answer runs: past the stale time, the later ones past the link
// timeout too.
constexpr uint32_t PAST_THE_STALE_TIME_LATE_MS[] = {5000, 8000, 12000, 30000};

TEST(a_start_asked_after_a_bus_loop_held_past_the_stale_time_is_refused_until_the_next_read) {
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    for (const uint32_t late_ms : PAST_THE_STALE_TIME_LATE_MS) {
      SimulatedBench bench;
      bench.use_wire_speed(stove_delay_ms);
      bench.use_board_loop_timing(BOARD_BUS_LOOP_INTERVAL_MS, false);
      start(bench, "poll-round-on.txt");
      const uint32_t link_losses_before = bench.bus.link_loss_count();
      const bool is_past_the_link_timeout = late_ms > bench.bus.connection_timeout_ms;
      hold_one_bus_loop_late_over_the_input_answer(bench, late_ms);
      CHECK(bench.bus.is_connected(bench.now_ms));
      CHECK_EQUAL(bench.bus.link_loss_count(), link_losses_before + (is_past_the_link_timeout ? 1u : 0u));
      CHECK(!bench.stove.has_value(codes::ALARM));
      const uint32_t asked_ms = bench.now_ms + CLIENT_COMMAND_AFTER_BUS_LOOP_MS;
      const size_t sent_before = bench.sent.size();
      CHECK(!bench.stove.send_start(asked_ms, "switch Stove"));
      CHECK_TEXT(bench.last_result(), "F000=1 " + STATE_NOT_READ_TEXT);
      CHECK_TEXT(bench.last_detail(), "unread: D002");
      CHECK(!bench.stove.send_command("E600", 2.0f, asked_ms, "number Power level"));
      CHECK_TEXT(bench.last_result(), "E600=2 " + STATE_NOT_READ_TEXT);
      const size_t results_before = bench.results.size();
      CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, asked_ms, "switch Stove"));
      run_until_result(bench, results_before);
      CHECK_TEXT(bench.last_result(), "F000=0 confirmed");
      check_a_start_is_refused_for_the_alarm_at_the_next_read(bench);
      CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
    }
  }
}

TEST(a_clear_is_refused_when_the_alarm_was_read_too_long_ago) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  run_until_the_input_registers_were_read_ms_ago(bench, START_STATE_MAX_AGE_MS + test_support::STEP_MS);
  CHECK(!bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE));
  CHECK_TEXT(bench.last_result(), "D012=0 " + STATE_NOT_READ_TEXT);
  CHECK_TEXT(bench.last_detail(), READ_TOO_LONG_AGO_DETAIL);
  bench.run(300);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(a_start_refused_for_the_age_of_the_state_does_not_count_toward_the_rate_limit) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  run_until_the_input_registers_were_read_ms_ago(bench, START_STATE_MAX_AGE_MS + test_support::STEP_MS);
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  bench.wire.silent_function = 0;
  bench.run(1500);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(stops_and_settings_are_taken_with_the_alarm_and_the_state_read_too_long_ago) {
  SimulatedBench bench;
  bench.wire.load("poll-round-on.txt");
  bench.wire.load("limits.txt");
  turn_eco_stop_and_room_thermostat_on(bench);
  bench.run_until_ready();
  run_until_the_input_registers_were_read_ms_ago(bench, START_STATE_MAX_AGE_MS + test_support::STEP_MS);
  const uint32_t asked_ms = bench.now_ms;
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, asked_ms, "switch Stove"));
  CHECK(bench.stove.send_command("E600", 2.0f, asked_ms, "number Power level"));
  CHECK(bench.stove.send_command(codes::ECO_STOP, 1.0f, asked_ms, "switch Eco stop"));
  CHECK_EQUAL(bench.stove.commands_taken_count, 3u);
}

TEST(motor_run_stops_are_sent_with_the_alarm_and_the_state_read_too_long_ago) {
  for (const char *code : {codes::PELLET_LOADING, codes::BURNER_CLEANING}) {
    SimulatedBench bench;
    start(bench, "poll-round-off.txt");
    CHECK_TEXT(send(bench, code, 1.0f), std::string(code) + "=1 confirmed");
    run_until_the_input_registers_were_read_ms_ago(bench, START_STATE_MAX_AGE_MS + 100);
    const size_t sent_before = bench.sent.size();
    CHECK(bench.stove.send_command(code, 0.0f, bench.now_ms, "test"));
    CHECK_TEXT(bench.taken_lines.back(), std::string(code) + "=0 from test: taken");
    bench.run(1000);
    const std::string stop_hex = code == std::string(codes::PELLET_LOADING) ? "01430500" : "01430600";
    CHECK(bench.has_sent(stop_hex, sent_before));
  }
}

TEST(a_state_unread_names_the_code_in_the_detail_for_the_log) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  let_the_input_registers_go_stale(bench);
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 " + STATE_NOT_READ_TEXT);
  CHECK_TEXT(bench.last_detail(), "unread: D002");
  // A result with no detail
  CHECK_TEXT(send(bench, "Q123", 1.0f), "Q123=1 not sent: the code cannot be written");
  CHECK_TEXT(bench.last_detail(), "");
}

// THE ALARM AND THE STOVE STATE READ FOR A START

static void show_motor_run(SimulatedBench &bench, bool is_feeder_on);

// The bus profile with these poll blocks; they must outlive it.
static BusProfile bus_profile_with(const std::vector<RegisterBlock> &poll_blocks) {
  BusProfile profile = bus_profile();
  profile.poll_blocks = poll_blocks.data();
  profile.poll_block_count = poll_blocks.size();
  return profile;
}

// Loads the stand-in stove so `start_command` goes out once every value is read. False for a start-type command
// with no setup here, so a new one fails the test that loops over them.
static bool load_for_start(SimulatedBench &bench, const StartCommand &start_command) {
  const std::string code = start_command.code;
  const bool is_stove_start = code == codes::STOVE_POWER || code == codes::ECO_STOP ||
                              code == codes::ROOM_THERMOSTAT || code == codes::MODE;
  if (code == codes::ALARM) {
    bench.wire.load("poll-round-alarm.txt");
  } else if (is_stove_start || is_motor_run_code(code)) {
    bench.wire.load("poll-round-off.txt");
  } else {
    return false;
  }
  bench.wire.load("limits.txt");
  turn_power_bit_off(bench);
  turn_eco_stop_and_room_thermostat_on(bench);
  turn_automatic_mode_on(bench);
  return true;
}

// Asks for `start_command` at `at_ms` as a client does: D012 = 0 only through send_clear_alarm.
static bool ask_for_at(SimulatedBench &bench, const StartCommand &start_command, uint32_t at_ms) {
  if (start_command.code == std::string(codes::ALARM)) {
    return bench.stove.send_clear_alarm(at_ms, CLEAR_ALARM_SOURCE);
  }
  return bench.stove.send_command(start_command.code, start_command.value, at_ms, "test");
}

// Asks for `start_command` now.
static bool ask_for(SimulatedBench &bench, const StartCommand &start_command) {
  return ask_for_at(bench, start_command, bench.now_ms);
}

// The result of `start_command` with this text, such as "F000=1 confirmed".
static std::string result_of(const StartCommand &start_command, const std::string &text) {
  return std::string(start_command.code) + (start_command.value != 0.0f ? "=1 " : "=0 ") + text;
}

// Runs a loaded bench whose poll blocks hold the register of `unread_code` alone: read and then left unanswered
// until its block is stale, or (`is_never_read`) never answered.
static void run_with_one_code_unread(SimulatedBench &bench, const char *unread_code, bool is_never_read) {
  const CodeRow *row = find_code(code_table(), unread_code);
  const RegisterKind kind = register_kind(row->location);
  std::map<uint16_t, uint16_t> &registers =
      kind == RegisterKind::HOLDING_REGISTER ? bench.wire.holding : bench.wire.input;
  // A read of a register the stand-in stove does not hold is answered with an exception
  if (is_never_read) {
    registers.erase(row->address);
    bench.run_until_connected();
    bench.run(POLL_ROUND_WAIT_MS);
  } else {
    bench.run_until_ready();
    registers.erase(row->address);
    bench.run(bench.bus.stale_block_ms + POLL_ROUND_WAIT_MS);
  }
  uint32_t read_ms = 0;
  CHECK(!bench.bus.read_time_ms(kind, row->address, read_ms));
  CHECK(bench.stove.is_firmware_known());
}

// Checks that every code of START_STATE_CODES but `unread_code` was read within the age a start may find it at.
static void check_other_start_state_codes_read(SimulatedBench &bench, const char *unread_code) {
  for (const char *code : START_STATE_CODES) {
    if (code == std::string(unread_code)) {
      continue;
    }
    const CodeRow *row = find_code(code_table(), code);
    uint32_t read_ms = 0;
    CHECK(bench.bus.read_time_ms(register_kind(row->location), row->address, read_ms));
    CHECK(bench.now_ms - read_ms <= START_STATE_MAX_AGE_MS);
  }
}

// The result text and log detail of a start-type command refused with one code unread and every other value read.
struct Refusal {
  std::string text;
  std::string detail;
};

// The refusal of `start_command` with `unread_code` unread: the stove start and the clear read the alarm first.
static Refusal refusal_with_unread(const StartCommand &start_command, const char *unread_code) {
  const bool is_alarm_unread = unread_code == std::string(codes::ALARM);
  if (is_alarm_unread && !is_motor_run_code(start_command.code)) {
    return {"not sent: the alarm is not read yet", ""};
  }
  return {STATE_NOT_READ_TEXT, std::string("unread: ") + unread_code};
}

TEST(every_start_type_command_is_refused_once_max_waiting_writes_wait) {
  for (const StartCommand &start_command : START_COMMANDS) {
    SimulatedBench bench;
    CHECK(load_for_start(bench, start_command));
    bench.run_until_ready();
    for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
      bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
    }
    CHECK(!ask_for(bench, start_command));
    CHECK_TEXT(bench.last_result(), result_of(start_command, "not sent: too many commands waiting"));
  }
}

TEST(every_start_type_command_is_refused_while_the_alarm_or_the_stove_state_is_unread) {
  for (const StartCommand &start_command : START_COMMANDS) {
    for (const char *unread_code : START_STATE_CODES) {
      const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(unread_code);
      const BusProfile profile = bus_profile_with(poll_blocks);
      SimulatedBench control_bench(0, profile);
      CHECK(load_for_start(control_bench, start_command));
      control_bench.run_until_ready();
      CHECK(ask_for(control_bench, start_command));
      CHECK_EQUAL(control_bench.stove.commands_taken_count, 1u);
      const Refusal refusal = refusal_with_unread(start_command, unread_code);
      for (const bool is_never_read : {false, true}) {
        SimulatedBench bench(0, profile);
        CHECK(load_for_start(bench, start_command));
        run_with_one_code_unread(bench, unread_code, is_never_read);
        check_other_start_state_codes_read(bench, unread_code);
        const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
        const size_t clears_before = bench.wire.requests_with_function(functions::CLEAR_ALARM).size();
        const size_t motor_runs_before = motor_run_frames(bench);
        CHECK(!ask_for(bench, start_command));
        CHECK_TEXT(bench.last_result(), result_of(start_command, refusal.text));
        CHECK_TEXT(bench.last_detail(), refusal.detail);
        bench.run(300);
        CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
        CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
        CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), clears_before);
        CHECK_EQUAL(motor_run_frames(bench), motor_runs_before);
      }
    }
  }
}

TEST(a_start_is_refused_while_the_stove_state_is_stale_at_the_board_loop_periods) {
  const StartCommand stove_start = {codes::STOVE_POWER, 1.0f};
  const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(codes::STATE);
  const BusProfile profile = bus_profile_with(poll_blocks);
  SimulatedBench bench(0, profile);
  bench.use_board_loop_timing(BOARD_BUS_LOOP_INTERVAL_MS, false);
  CHECK(load_for_start(bench, stove_start));
  run_with_one_code_unread(bench, codes::STATE, false);
  check_other_start_state_codes_read(bench, codes::STATE);
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  const Refusal refusal = refusal_with_unread(stove_start, codes::STATE);
  CHECK(!ask_for(bench, stove_start));
  CHECK_TEXT(bench.last_result(), result_of(stove_start, refusal.text));
  CHECK_TEXT(bench.last_detail(), refusal.detail);
  bench.run(300);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
}

TEST(stops_and_settings_are_sent_while_the_alarm_or_the_stove_state_is_unread) {
  for (const char *unread_code : START_STATE_CODES) {
    const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(unread_code);
    const BusProfile profile = bus_profile_with(poll_blocks);
    SimulatedBench bench(0, profile);
    bench.wire.load("poll-round-on.txt");
    bench.wire.load("limits.txt");
    run_with_one_code_unread(bench, unread_code, false);
    const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
    CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove"));
    CHECK(bench.stove.send_command(codes::POWER_LEVEL, 2.0f, bench.now_ms, "number Power level"));
    CHECK(bench.stove.send_command(codes::ECO_STOP, 1.0f, bench.now_ms, "switch Eco stop"));
    bench.run(1000);
    CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before + 3);
    for (const bool is_feeder_on : {true, false}) {
      SimulatedBench motor_run_bench(0, profile);
      motor_run_bench.wire.load("poll-round-off.txt");
      motor_run_bench.wire.load("limits.txt");
      run_with_one_code_unread(motor_run_bench, unread_code, false);
      show_motor_run(motor_run_bench, is_feeder_on);
      const size_t sent_before = motor_run_bench.sent.size();
      const char *code = is_feeder_on ? codes::PELLET_LOADING : codes::BURNER_CLEANING;
      CHECK(motor_run_bench.stove.send_command(code, 0.0f, motor_run_bench.now_ms, "test"));
      motor_run_bench.run(1000);
      CHECK(motor_run_bench.has_sent(is_feeder_on ? "01430500" : "01430600", sent_before));
    }
  }
}

// The rows of the table in use, to copy into a changed table.
static std::vector<CodeRow> copy_of_code_rows() {
  return std::vector<CodeRow>(code_table().rows, code_table().rows + code_table().row_count);
}

// The table in use with other rows, which must stay sorted by code and outlive it.
static CodeTable code_table_with(const std::vector<CodeRow> &rows) {
  CodeTable table = code_table();
  table.rows = rows.data();
  table.row_count = rows.size();
  return table;
}

TEST(a_motor_run_start_is_refused_while_one_register_of_a_two_register_alarm_is_unread_or_read_too_long_ago) {
  std::vector<CodeRow> rows = copy_of_code_rows();
  for (CodeRow &row : rows) {
    if (row.code == std::string(codes::ALARM)) {
      row.type = ValueType::UNSIGNED_32;
      row.count = 2;
    }
  }
  const CodeTable table = code_table_with(rows);
  constexpr uint16_t first_register = test_support::ALARM_REGISTER;
  for (const uint16_t old_register : {first_register, static_cast<uint16_t>(first_register + 1)}) {
    const uint16_t fresh_register = old_register == first_register ? first_register + 1 : first_register;
    const std::vector<RegisterBlock> poll_blocks =
        poll_blocks_with_own_block_for_register(RegisterKind::INPUT_REGISTER, old_register);
    const BusProfile profile = bus_profile_with(poll_blocks);

    SimulatedBench never_read_bench(0, profile, table);
    never_read_bench.wire.load("poll-round-off.txt");
    never_read_bench.wire.load("limits.txt");
    // A read of a register the stand-in stove does not hold is answered with an exception
    never_read_bench.wire.input.erase(old_register);
    never_read_bench.run_until_connected();
    never_read_bench.run(POLL_ROUND_WAIT_MS);
    CHECK(never_read_bench.stove.is_firmware_known());
    CHECK(!never_read_bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, never_read_bench.now_ms, "test"));
    CHECK_TEXT(never_read_bench.last_result(), "D104=1 " + STATE_NOT_READ_TEXT);
    CHECK_TEXT(never_read_bench.last_detail(), "unread: D012");
    CHECK_EQUAL(never_read_bench.stove.commands_taken_count, 0u);

    SimulatedBench old_read_bench(0, profile, table);
    old_read_bench.wire.load("poll-round-off.txt");
    old_read_bench.wire.load("limits.txt");
    old_read_bench.run_until_ready();
    old_read_bench.wire.input.erase(old_register);
    // Read each step: an answer already on its way still counts as a read
    const auto old_register_age_ms = [&old_read_bench, old_register]() {
      uint32_t read_ms = 0;
      CHECK(old_read_bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, old_register, read_ms));
      return old_read_bench.now_ms - read_ms;
    };
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && old_register_age_ms() <= START_STATE_MAX_AGE_MS; steps++) {
      old_read_bench.step();
    }
    CHECK(old_register_age_ms() > START_STATE_MAX_AGE_MS);
    uint32_t fresh_read_ms = 0;
    CHECK(old_read_bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, fresh_register, fresh_read_ms));
    CHECK(old_read_bench.now_ms - fresh_read_ms <= START_STATE_MAX_AGE_MS);
    CHECK(!old_read_bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, old_read_bench.now_ms, "test"));
    CHECK_TEXT(old_read_bench.last_result(), "D104=1 " + STATE_NOT_READ_TEXT);
    CHECK_TEXT(old_read_bench.last_detail(), READ_TOO_LONG_AGO_DETAIL);
    CHECK_EQUAL(old_read_bench.stove.commands_taken_count, 0u);
  }
}

TEST(a_start_is_refused_on_a_table_without_the_stove_state) {
  std::vector<CodeRow> rows_without_state = copy_of_code_rows();
  std::erase_if(rows_without_state, [](const CodeRow &row) { return row.code == std::string(codes::STATE); });
  std::vector<CodeRow> rows_with_empty_state = copy_of_code_rows();
  for (CodeRow &row : rows_with_empty_state) {
    if (row.code == std::string(codes::STATE)) {
      row.count = 0;
    }
  }
  for (const std::vector<CodeRow> *rows : {&rows_without_state, &rows_with_empty_state}) {
    const CodeTable table = code_table_with(*rows);
    SimulatedBench bench(0, bus_profile(), table);
    start_with_the_power_bit_off(bench, "poll-round-off.txt");
    CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
    CHECK_TEXT(bench.last_result(), "F000=1 " + STATE_NOT_READ_TEXT);
    CHECK_TEXT(bench.last_detail(), "unread: D009");
    bench.run(300);
    CHECK_EQUAL(power_writes(bench, true), 0u);
    CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  }
}

// STOVE STARTS AND MOTOR RUNS

// The result of a motor-run start refused for a stove start.
static const std::string STOVE_TURNED_ON_TEXT = "not sent: the stove is turned on or was just turned on";
// The wait after a stove start before a motor run starts, and how far before and after its end a test looks.
constexpr uint32_t MOTOR_RUN_AFTER_STOVE_START_MS = 30000;
constexpr uint32_t WAIT_END_MARGIN_MS = 1000;

// A bench whose stand-in stove holds F000 on while its state reads off, as after an eco stop.
static void start_turned_on_with_the_state_off(SimulatedBench &bench) {
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  bench.wire.holding[POWER_REGISTER] |= POWER_MASK;
  bench.run_until_ready();
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), static_cast<float>(stove_profile().state_off));
}

// Shows pellet loading (`is_feeder_on`) or burner cleaning on the stand-in stove, as a run started on the
// stove's panel, and runs until the master read it.
static void show_motor_run(SimulatedBench &bench, bool is_feeder_on) {
  const uint16_t feeder_mask = static_cast<uint16_t>(1u << test_support::FEEDER_MOTOR_BIT);
  uint16_t &motors = bench.wire.input[test_support::MOTORS_REGISTER];
  motors = static_cast<uint16_t>(is_feeder_on ? motors | feeder_mask : motors & ~feeder_mask);
  bench.wire.input[test_support::LOGIC_STATE_REGISTER] = test_support::LOGIC_STATE_MOTOR_RUN;
  bench.run(1500);
  CHECK(bench.stove.is_motor_run_on(is_feeder_on ? codes::PELLET_LOADING : codes::BURNER_CLEANING));
}

// Asks for pellet loading and for burner cleaning. Each must end with `result_text` at once, and no motor-run
// frame may go out.
static void check_no_motor_run_is_started(SimulatedBench &bench, const std::string &result_text) {
  const size_t frames_before = motor_run_frames(bench);
  const uint32_t commands_taken_before = bench.stove.commands_taken_count;
  CHECK(!bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "switch Pellet loading"));
  CHECK_TEXT(bench.last_result(), "D100=1 " + result_text);
  CHECK(!bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, bench.now_ms, "switch Burner cleaning"));
  CHECK_TEXT(bench.last_result(), "D104=1 " + result_text);
  bench.run(300);
  CHECK_EQUAL(motor_run_frames(bench), frames_before);
  CHECK_EQUAL(bench.stove.commands_taken_count, commands_taken_before);
}

TEST(a_stove_start_is_not_sent_during_pellet_loading) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  check_no_stove_start_is_sent(bench, "not sent: pellet loading or burner cleaning is on");
}

TEST(a_stove_start_is_not_sent_during_burner_cleaning) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  check_no_stove_start_is_sent(bench, "not sent: pellet loading or burner cleaning is on");
}

TEST(a_stove_start_is_not_sent_while_a_motor_run_start_waits_on_the_bus) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test"));
  CHECK(!bench.has_sent("014305"));
  check_no_stove_start_is_sent(bench, "not sent: pellet loading or burner cleaning is on");
  run_until_result(bench, results_before + 5);
  CHECK_TEXT(bench.last_result(), "D100=1 confirmed");
}

TEST(a_stove_start_is_not_sent_while_a_motor_run_start_waits_for_the_stove_to_show_it) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // The stand-in stove answers the start and shows no run: the start waits
  bench.wire.ignores_motor_runs = true;
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, bench.now_ms, "test");
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK(bench.stove.get_number(codes::LOGIC_STATE) != stove_profile().motor_run_logic_state);
  check_no_stove_start_is_sent(bench, "not sent: pellet loading or burner cleaning is on");
  // Once the motor-run start ended and its frame is past the wait, the stove start goes out: the refused ones did
  // not count as starts
  const size_t results_after = bench.results.size();
  run_until_result(bench, results_after);
  CHECK_TEXT(bench.last_result(), "D104=1 not confirmed by the stove");
  bench.run(1000);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(a_stove_start_is_not_sent_while_the_logic_state_is_unread) {
  const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(codes::LOGIC_STATE);
  BusProfile profile = bus_profile();
  profile.poll_blocks = poll_blocks.data();
  profile.poll_block_count = poll_blocks.size();
  SimulatedBench bench(0, profile);
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // A read of a register the stand-in stove does not hold is answered with an exception
  bench.wire.input.erase(test_support::LOGIC_STATE_REGISTER);
  bench.run_until_connected();
  bench.run(1500);
  CHECK(bench.stove.is_firmware_known());
  CHECK(bench.stove.has_value(codes::ALARM));
  CHECK(!bench.stove.has_value(codes::LOGIC_STATE));
  check_no_stove_start_is_sent(bench, "not sent: the stove's state is not read yet");
  CHECK_TEXT(bench.last_detail(), "unread: D006");
}

TEST(a_clear_sends_nothing_while_a_motor_run_shows) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  const uint16_t logic_state_in_alarm = bench.wire.input[test_support::LOGIC_STATE_REGISTER];
  bench.wire.input[test_support::LOGIC_STATE_REGISTER] = test_support::LOGIC_STATE_MOTOR_RUN;
  bench.run(1500);
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: pellet loading or burner cleaning is on");
  bench.run(bench.stove.confirmation_timeout_ms + 2000);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  CHECK(bench.stove.has_alarm());
  // Once the run is off the button clears: the refused clear did not count as a start
  bench.wire.input[test_support::LOGIC_STATE_REGISTER] = logic_state_in_alarm;
  bench.run(1500);
  CHECK_TEXT(clear_alarm(bench), "D012=0 confirmed");
}

TEST(a_clear_with_no_alarm_while_a_motor_run_shows_ends_already_set) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  show_motor_run(bench, true);
  CHECK(!bench.stove.has_alarm());
  CHECK_TEXT(clear_alarm(bench), "D012=0 confirmed: already set");
  bench.run(300);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_clear_sends_nothing_while_a_motor_run_start_is_unfinished) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // An alarm comes up while the stove state still reads off
  bench.wire.input[test_support::ALARM_REGISTER] = 5;
  bench.run(1500);
  CHECK(bench.stove.has_alarm());
  // The stand-in stove answers the start and shows no run: the start waits
  bench.wire.ignores_motor_runs = true;
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test"));
  // On the bus, not yet on the wire
  CHECK(!bench.has_sent("014305"));
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: pellet loading or burner cleaning is on");
  // Sent, and no read shows the run yet
  bench.run(1500);
  CHECK(bench.has_sent("014305"));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: pellet loading or burner cleaning is on");
  bench.run(300);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK(bench.stove.has_alarm());
}

TEST(a_clear_sends_nothing_while_the_logic_state_is_unread) {
  const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(codes::LOGIC_STATE);
  BusProfile profile = bus_profile();
  profile.poll_blocks = poll_blocks.data();
  profile.poll_block_count = poll_blocks.size();
  SimulatedBench bench(0, profile);
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  // A read of a register the stand-in stove does not hold is answered with an exception
  bench.wire.input.erase(test_support::LOGIC_STATE_REGISTER);
  bench.run_until_connected();
  bench.run(1500);
  CHECK(bench.stove.is_firmware_known());
  CHECK(bench.stove.has_alarm());
  CHECK(!bench.stove.has_value(codes::LOGIC_STATE));
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: the stove's state is not read yet");
  bench.run(300);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_stove_start_during_a_motor_run_names_the_run_also_within_the_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  show_motor_run(bench, false);
  check_no_stove_start_is_sent(bench, "not sent: pellet loading or burner cleaning is on");
}

TEST(a_motor_run_is_not_started_while_a_stove_start_waits_on_the_bus) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  const size_t sent_before = bench.sent.size();
  CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
  run_until_result(bench, results_before + 2);
  CHECK_TEXT(bench.last_result(), "F000=1 confirmed");
}

TEST(a_motor_run_is_not_started_while_a_stove_start_is_on_the_wire) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // The stand-in stove answers within the answer time, but late: the write stays on the wire for a while
  bench.answer_delay_ms = bench.bus.answer_timeout_ms / 2;
  const size_t results_before = bench.results.size();
  const size_t sent_before = bench.sent.size();
  bench.stove.send_start(bench.now_ms, "switch Stove");
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && power_writes(bench, true, sent_before) == 0; steps++) {
    bench.step();
  }
  CHECK_EQUAL(power_writes(bench, true, sent_before), 1u);
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
}

TEST(a_motor_run_is_not_started_110_ms_after_a_stove_start_the_stove_confirmed) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  bench.run(110);
  // The stove state follows a start by 2 to 3 s: it still reads off
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), static_cast<float>(stove_profile().state_off));
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
}

TEST(a_motor_run_is_not_started_within_the_wait_after_a_stove_start_and_is_started_after_it) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  const uint32_t start_ended_ms = bench.now_ms;
  // The stove is turned off again at once: F000 reads 0 and the state reads off through the whole wait
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  while (bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS - WAIT_END_MARGIN_MS) {
    bench.step();
  }
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), static_cast<float>(stove_profile().state_off));
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
  while (bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS + WAIT_END_MARGIN_MS) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK(bench.has_sent("0143050100000000"));
}

TEST(a_motor_run_waits_30_s_from_when_the_master_ended_the_stove_start) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // F000 stays 0 through the wait: only the wait refuses the motor run
  bench.wire.keeps_writes = false;
  // No stove loop runs while the slow stove answers the start
  bench.runs_stove_loop = false;
  bench.answer_delay_ms = SLOW_ANSWER_MS;
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "F000=1 not kept by the stove");
  const uint32_t start_ended_ms = bench.now_ms;
  bench.answer_delay_ms = 0;
  bench.runs_stove_loop = true;
  while (bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS - JUST_BEFORE_END_MS) {
    bench.step();
  }
  CHECK(!bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "switch Pellet loading"));
  CHECK_TEXT(bench.last_result(), "D100=1 " + STOVE_TURNED_ON_TEXT);
  while (bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS + WAIT_END_MARGIN_MS) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(the_wait_before_a_motor_run_does_not_read_the_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // F000 stays 0 through the wait: only the wait refuses the motor run
  bench.wire.keeps_writes = false;
  bench.stove.start_rate_limit_ms = 2 * MOTOR_RUN_AFTER_STOVE_START_MS;
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "F000=1 not kept by the stove");
  bench.run(MOTOR_RUN_AFTER_STOVE_START_MS + WAIT_END_MARGIN_MS);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_motor_run_is_not_started_after_a_stove_start_the_stove_did_not_keep) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.keeps_writes = false;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not kept by the stove");
  bench.wire.keeps_writes = true;
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
}

TEST(a_motor_run_is_not_started_after_a_stove_start_with_no_answer) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.silent_function = functions::WRITE_REGISTERS;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 no answer from the stove");
  const uint32_t start_ended_ms = bench.now_ms;
  bench.wire.silent_function = 0;
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
  while (bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS + WAIT_END_MARGIN_MS) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
}

TEST(a_motor_run_is_not_started_after_a_stove_start_the_stove_refused) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.refuses_writes = true;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 refused by the stove (exception 3)");
  bench.wire.refuses_writes = false;
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
}

TEST(a_motor_run_is_not_started_after_a_stove_start_whose_read_back_was_lost) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // The stand-in stove answers the write and keeps its old value, so F000 reads 0 afterwards
  bench.wire.keeps_writes = false;
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_start(bench.now_ms, "switch Stove");
  run_until_a_write_is_sent(bench, sent_before);
  // From here it answers no read of a holding register
  bench.wire.silent_function = functions::READ_HOLDING_REGISTERS;
  run_until_result(bench, results_before);
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(bench.last_result(), "F000=1 not confirmed (read-back lost)");
  const uint32_t start_ended_ms = bench.now_ms;
  bench.wire.silent_function = 0;
  bench.wire.keeps_writes = true;
  bench.run(1500);
  CHECK(bench.stove.has_value(codes::STOVE_POWER));
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
  while (bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS + WAIT_END_MARGIN_MS) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_motor_run_is_not_started_while_the_stove_is_turned_on_and_its_state_reads_off) {
  SimulatedBench bench;
  // The board sent no start: the stove holds F000 on by itself
  start_turned_on_with_the_state_off(bench);
  bench.run(MOTOR_RUN_AFTER_STOVE_START_MS + WAIT_END_MARGIN_MS);
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_motor_run_is_not_started_while_the_stove_power_is_unread) {
  const std::vector<RegisterBlock> poll_blocks = poll_blocks_with_own_block_for(codes::STOVE_POWER);
  BusProfile profile = bus_profile();
  profile.poll_blocks = poll_blocks.data();
  profile.poll_block_count = poll_blocks.size();
  SimulatedBench bench(0, profile);
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // A read of a register the stand-in stove does not hold is answered with an exception
  bench.wire.holding.erase(POWER_REGISTER);
  bench.run_until_connected();
  bench.run(1500);
  CHECK(bench.stove.is_firmware_known());
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), static_cast<float>(stove_profile().state_off));
  CHECK(bench.stove.has_value(codes::LOGIC_STATE));
  CHECK(!bench.stove.has_value(codes::STOVE_POWER));
  check_no_motor_run_is_started(bench, "not sent: the stove's state is not read yet");
  CHECK_TEXT(bench.last_detail(), "unread: F000");
}

TEST(a_stove_start_the_bus_did_not_take_holds_no_motor_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: too many commands waiting");
  bench.run(3000);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_stove_start_the_bus_did_not_take_does_not_end_the_wait_after_an_earlier_one) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // The stand-in stove answers late and keeps its old value: the first start spends over a second on the bus
  bench.answer_delay_ms = bench.bus.answer_timeout_ms - 50;
  bench.wire.keeps_writes = false;
  const uint32_t start_taken_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not kept by the stove");
  const uint32_t start_ended_ms = bench.now_ms;
  bench.answer_delay_ms = 0;
  bench.wire.keeps_writes = true;
  CHECK(start_ended_ms - start_taken_ms >= WAIT_END_MARGIN_MS);
  // Past the rate limit of the first start, and still within the wait after its end
  while (bench.now_ms - start_taken_ms < bench.stove.start_rate_limit_ms) {
    bench.step();
  }
  CHECK(bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS);
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: too many commands waiting");
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
  CHECK(bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS);
  while (bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS + WAIT_END_MARGIN_MS) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_stove_start_dropped_before_it_was_sent_holds_no_motor_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // The stove stops answering: the start waits behind the request in flight, longer than its age allows
  bench.wire.is_silent = true;
  const uint32_t command_max_age_ms = bench.bus.command_max_age_ms;
  bench.bus.command_max_age_ms = bench.bus.answer_timeout_ms / 2;
  bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  bench.step();
  const size_t sent_before = bench.sent.size();
  CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
  bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms + 100);
  CHECK_TEXT(bench.last_result(), "F000=1 not sent in time");
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  bench.wire.is_silent = false;
  bench.bus.command_max_age_ms = command_max_age_ms;
  bench.run(1500);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_stove_start_whose_read_was_answered_is_not_written_once_it_is_older_than_its_age_limit) {
  for (uint32_t phase_ms = BOARD_BUS_LOOP_INTERVAL_MS; phase_ms <= BOARD_STOVE_LOOP_INTERVAL_MS;
       phase_ms += BOARD_BUS_LOOP_INTERVAL_MS) {
    for (const bool stove_loop_first : {false, true}) {
      for (const uint32_t asked_after_ms : {0u, CLIENT_COMMAND_AFTER_BUS_LOOP_MS}) {
        SimulatedBench bench;
        bench.use_board_loop_timing(phase_ms, stove_loop_first);
        start(bench, "poll-round-off.txt");
        const size_t results_before = bench.results.size();
        const size_t sent_before = bench.sent.size();
        const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
        const uint32_t start_asked_ms = bench.now_ms + asked_after_ms;
        CHECK(bench.stove.send_start(start_asked_ms, "switch Stove"));
        for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent(POWER_READ_HEX, sent_before);
             steps++) {
          bench.step();
        }
        CHECK(bench.has_sent(POWER_READ_HEX, sent_before));
        // The loop that takes the read's answer queues the write of F000
        bench.step();
        CHECK(bench.is_answered.back());
        CHECK_EQUAL(bench.results.size(), results_before);
        const uint32_t since_asked_ms = bench.now_ms - start_asked_ms;
        CHECK(since_asked_ms < bench.bus.command_max_age_ms);
        // One late loop lands just past command_max_age_ms counted from the request
        bench.step(bench.bus.command_max_age_ms + 1 - since_asked_ms);
        run_until_result(bench, results_before);
        CHECK_EQUAL(bench.results.size(), results_before + 1);
        CHECK_TEXT(bench.last_result(), "F000=1 not sent in time");
        bench.run(1500);
        CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
        CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
        CHECK(!bench.stove.is_on(codes::STOVE_POWER));
      }
    }
  }
}

TEST(a_motor_run_sent_from_the_result_of_a_start_the_bus_did_not_take_is_not_held) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  send_once_from_the_next_result(bench, codes::PELLET_LOADING, 1.0f);
  const size_t results_before = bench.results.size();
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  CHECK_EQUAL(bench.results.size(), results_before + 2);
  CHECK_TEXT(bench.result(results_before), "F000=1 not sent: too many commands waiting");
  CHECK_TEXT(bench.result(results_before + 1), "D100=1 not sent: too many commands waiting");
  bench.run(3000);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_stove_start_already_set_holds_no_motor_run_once_the_stove_is_turned_off) {
  SimulatedBench bench;
  start_turned_on_with_the_state_off(bench);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed: already set");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
}

TEST(the_stops_are_sent_during_a_motor_run_with_the_stove_turned_on) {
  SimulatedBench bench;
  start_turned_on_with_the_state_off(bench);
  show_motor_run(bench, true);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.has_sent("0143050000000000", sent_before));
  show_motor_run(bench, false);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_EQUAL(power_writes(bench, false, sent_before), 1u);
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed");
  CHECK(bench.has_sent("0143060000000000", sent_before));
}

TEST(the_stops_are_sent_while_a_motor_run_start_waits) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // The stand-in stove answers the start and shows no run: the start waits
  bench.wire.ignores_motor_runs = true;
  const size_t results_before = bench.results.size();
  bench.stove.send_command(codes::BURNER_CLEANING, 1.0f, bench.now_ms, "test");
  // The stove is turned on at its panel meanwhile; its state still reads off
  bench.wire.holding[POWER_REGISTER] |= POWER_MASK;
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_EQUAL(power_writes(bench, false, sent_before), 1u);
  bench.wire.ignores_motor_runs = false;
  bench.stove.send_command(codes::BURNER_CLEANING, 0.0f, bench.now_ms, "test");
  run_until_result(bench, results_before + 1);
  run_until_result(bench, results_before + 2);
  CHECK(bench.has_sent("0143060000000000", sent_before));
  CHECK_TEXT(bench.result(results_before + 1), "D104=1 not confirmed by the stove");
  CHECK_TEXT(bench.result(results_before + 2), "D104=0 confirmed");
}

TEST(the_stops_are_sent_within_the_wait_after_a_stove_start) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_EQUAL(power_writes(bench, true, sent_before), 1u);
  CHECK_EQUAL(power_writes(bench, false, sent_before), 1u);
  // A run started on the stove's panel within the wait after that start
  show_motor_run(bench, true);
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.has_sent("0143050000000000", sent_before));
}

// STOVE STARTS DROPPED BY A STOP

// Runs until the read of the F000 register has just gone out, from the frame with this index on.
static void run_until_the_power_read_is_sent(SimulatedBench &bench, size_t first_index) {
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent(POWER_READ_HEX, first_index); steps++) {
    bench.step();
  }
  CHECK(bench.has_sent(POWER_READ_HEX, first_index));
  CHECK_TEXT(to_hex(bench.sent.back()).substr(0, POWER_READ_HEX.size()), POWER_READ_HEX);
}

// Asks for "Stove" off, runs until both results are in, and checks that the start ended dropped, the stop
// "already set", and that no power write went out from `sent_before` on.
static void check_the_stop_drops_the_start(SimulatedBench &bench, size_t results_before, size_t sent_before) {
  bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove");
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  CHECK_EQUAL(bench.results.size(), results_before + 2);
  CHECK_TEXT(bench.result(results_before), "F000=1 not sent: turned off before it was sent");
  CHECK_TEXT(bench.result(results_before + 1), "F000=0 confirmed: already set");
  bench.run(1000);
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
  CHECK_EQUAL(power_writes(bench, false, sent_before), 0u);
}

TEST(a_stove_stop_drops_a_stove_start_that_waits_on_the_bus_and_the_start_still_counts_toward_its_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  // The taken lines and the results, in the order the board logs them
  std::vector<std::string> log;
  bench.stove.on_command_taken = [&log](const std::string &line) { log.push_back(line); };
  bench.stove.on_command_result = [&bench, &log](const std::string &result, const std::string &source,
                                                 const std::string &) {
    bench.results.push_back(result);
    log.push_back(result + " (from " + source + ")");
  };
  bench.stove.send_start(bench.now_ms, "switch Stove");
  check_the_stop_drops_the_start(bench, results_before, sent_before);
  CHECK_EQUAL(log.size(), 4u);
  CHECK_TEXT(log[0], "F000=1 from switch Stove: taken");
  CHECK_TEXT(log[1], "F000=0 from switch Stove: taken");
  CHECK_TEXT(log[2], "F000=1 not sent: turned off before it was sent (from switch Stove)");
  CHECK_TEXT(log[3], "F000=0 confirmed: already set (from switch Stove)");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: repeated too soon");
  // No start went out: a motor run is not refused as "turned on"
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

TEST(a_stove_stop_drops_a_stove_start_whose_first_read_is_on_the_wire) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_start(bench.now_ms, "switch Stove");
  run_until_the_power_read_is_sent(bench, sent_before);
  check_the_stop_drops_the_start(bench, results_before, sent_before);
}

TEST(a_stove_stop_drops_a_stove_start_whose_write_waits_after_its_read) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_start(bench.now_ms, "switch Stove");
  run_until_the_power_read_is_sent(bench, sent_before);
  // The read is answered; the write waits the gap between requests
  bench.step();
  CHECK(bench.is_answered.back());
  CHECK_TEXT(to_hex(bench.sent.back()).substr(0, POWER_READ_HEX.size()), POWER_READ_HEX);
  CHECK(bench.bus.has_waiting_write(POWER_REGISTER));
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
  check_the_stop_drops_the_start(bench, results_before, sent_before);
}

TEST(a_stove_stop_after_the_write_of_a_stove_start_went_out_is_sent_after_it) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_start(bench.now_ms, "switch Stove");
  run_until_a_write_is_sent(bench, sent_before);
  bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove");
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  CHECK_EQUAL(bench.results.size(), results_before + 2);
  CHECK_TEXT(bench.result(results_before), "F000=1 confirmed");
  CHECK_TEXT(bench.result(results_before + 1), "F000=0 confirmed");
  CHECK_EQUAL(power_writes(bench, true, sent_before), 1u);
  CHECK_EQUAL(power_writes(bench, false, sent_before), 1u);
}

TEST(a_stove_stop_drops_no_other_bit_write_of_its_register) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  // F104 is bit 1 of the F000 register
  bench.stove.send_command("F104", 1.0f, bench.now_ms, "test");
  bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove");
  run_until_result(bench, results_before);
  run_until_result(bench, results_before + 1);
  CHECK_EQUAL(bench.results.size(), results_before + 2);
  CHECK_TEXT(bench.result(results_before), "F104=1 confirmed");
  CHECK_TEXT(bench.result(results_before + 1), "F000=0 confirmed: already set");
}

TEST(a_stove_stop_while_max_waiting_writes_wait_drops_the_waiting_stove_start) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_start(bench.now_ms, "switch Stove");
  // The waiting stove start is one of the max_waiting_writes
  for (size_t index = 1; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove"));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(bench.result(results_before), "F000=1 not sent: turned off before it was sent");
  run_until_result(bench, results_before + 1);
  CHECK_TEXT(bench.result(results_before + 1), "F000=0 confirmed: already set");
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
}

TEST(a_stove_stop_refused_once_twice_max_waiting_writes_wait_still_drops_the_waiting_stove_start) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  bench.stove.send_start(bench.now_ms, "switch Stove");
  for (size_t index = 1; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  // Motor-run stops take every place past max_waiting_writes
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    CHECK(bench.bus.run_motor(command_groups::PELLET_FEEDER, false, bench.now_ms, [](WriteResult) {}));
  }
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove"));
  CHECK_EQUAL(bench.results.size(), results_before + 2);
  CHECK_TEXT(bench.result(results_before), "F000=0 not sent: too many commands waiting");
  CHECK_TEXT(bench.result(results_before + 1), "F000=1 not sent: turned off before it was sent");
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), results_before + 2);
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
  CHECK_EQUAL(power_writes(bench, false, sent_before), 0u);
}

// STOVE OFF AT A NEW ALARM

// The source of the stop the board sends at a new alarm.
static const char *const ALARM_SOURCE = "alarm";

static bool is_power_bit_on(SimulatedBench &bench) { return (bench.wire.holding[POWER_REGISTER] & POWER_MASK) != 0; }

// How many commands the board sent at a new alarm.
static long stops_at_an_alarm(SimulatedBench &bench) {
  return std::count(bench.sources.begin(), bench.sources.end(), std::string(ALARM_SOURCE));
}

// The result of the last command the board sent at a new alarm, or "" when it sent none.
static std::string last_result_at_an_alarm(SimulatedBench &bench) {
  for (size_t index = bench.sources.size(); index > 0; index--) {
    if (bench.sources[index - 1] == ALARM_SOURCE) {
      return bench.results[index - 1];
    }
  }
  return "";
}

// The stand-in stove shows alarm 2; the board reads it in the next poll rounds.
static void raise_alarm(SimulatedBench &bench) {
  bench.wire.input[test_support::ALARM_REGISTER] = 2;
  bench.run(3 * POLL_ROUND_WAIT_MS);
}

static void end_alarm(SimulatedBench &bench) {
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(3 * POLL_ROUND_WAIT_MS);
}

// Starts a bench at the wire's speed and the board's loop periods, the stove on and read.
static void start_on_at_the_wire_speed(SimulatedBench &bench) {
  bench.use_wire_speed(STOVE_ANSWER_DELAYS_MS[0]);
  bench.use_board_loop_timing(BOARD_BUS_LOOP_INTERVAL_MS, false);
  start(bench, "poll-round-on.txt");
}

TEST(the_board_turns_the_stove_off_at_a_new_alarm_by_default) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(!bench.stove.has_alarm());
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  raise_alarm(bench);
  CHECK(bench.stove.has_alarm());
  CHECK(!is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
  CHECK_TEXT(last_result_at_an_alarm(bench), "F000=0 confirmed");
}

TEST(nothing_is_sent_at_an_alarm_with_allow_stove_to_stay_on_during_alarm) {
  SimulatedBench bench;
  bench.stove.allow_stove_to_stay_on_during_alarm = true;
  start(bench, "poll-round-on.txt");
  raise_alarm(bench);
  CHECK(bench.stove.has_alarm());
  CHECK(is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 0L);
}

TEST(a_read_only_board_tries_nothing_at_an_alarm_and_shows_no_result) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  bench.bus.read_only = true;
  const size_t results_before = bench.results.size();
  raise_alarm(bench);
  CHECK(bench.stove.has_alarm());
  CHECK(is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 0L);
  CHECK_EQUAL(bench.results.size(), results_before);
}

TEST(an_alarm_already_there_at_the_first_read_sends_nothing) {
  SimulatedBench bench;
  bench.wire.load("poll-round-on.txt");
  bench.wire.load("limits.txt");
  bench.wire.input[test_support::ALARM_REGISTER] = 2;
  bench.run_until_ready();
  bench.run(3 * POLL_ROUND_WAIT_MS);
  CHECK(bench.stove.has_alarm());
  CHECK(is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 0L);
}

TEST(stove_on_again_during_the_same_alarm_is_not_turned_off_again) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  raise_alarm(bench);
  CHECK(!is_power_bit_on(bench));
  // From the stove's panel
  bench.wire.holding[POWER_REGISTER] |= POWER_MASK;
  bench.run(3 * POLL_ROUND_WAIT_MS);
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  CHECK(is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
}

TEST(an_alarm_found_after_a_link_loss_is_not_new) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  bench.wire.input[test_support::ALARM_REGISTER] = 2;
  bench.wire.is_silent = false;
  bench.run(6 * POLL_ROUND_WAIT_MS);
  CHECK(bench.stove.has_alarm());
  CHECK(is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 0L);
  // The next alarm after a read of none is new again
  end_alarm(bench);
  raise_alarm(bench);
  CHECK(!is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
}

TEST(each_new_alarm_sends_one_stop) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  raise_alarm(bench);
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
  end_alarm(bench);
  bench.wire.holding[POWER_REGISTER] |= POWER_MASK;
  bench.run(3 * POLL_ROUND_WAIT_MS);
  raise_alarm(bench);
  CHECK(!is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 2L);
}

TEST(an_alarm_with_the_stove_off_sends_nothing) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  raise_alarm(bench);
  CHECK(bench.stove.has_alarm());
  CHECK_EQUAL(stops_at_an_alarm(bench), 0L);
}

TEST(a_stop_at_an_alarm_that_the_board_refuses_is_not_asked_again) {
  SimulatedBench bench;
  bench.wire.load("poll-round-on.txt");
  bench.wire.load("limits.txt");
  // D002 reads 480611_07, a firmware the table does not list
  bench.wire.input[0x0003] = 7;
  bench.run_until_ready();
  CHECK(!bench.stove.is_firmware_known());
  raise_alarm(bench);
  CHECK(bench.stove.has_alarm());
  CHECK(is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
  CHECK_TEXT(last_result_at_an_alarm(bench), "F000=0 not sent: unknown controller firmware");
  bench.run(10 * POLL_ROUND_WAIT_MS);
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
  CHECK_EQUAL(power_writes(bench, false), 0u);
}

TEST(a_clear_asked_as_soon_as_the_alarm_shows_goes_out_after_the_stop) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  bench.wire.input[test_support::ALARM_REGISTER] = 2;
  for (int steps = 0; steps < 1000 && !bench.stove.has_alarm(); steps++) {
    bench.step();
  }
  CHECK(bench.stove.has_alarm());
  // The stop was taken in the stove loop that first saw the alarm
  CHECK(!bench.taken_lines.empty());
  CHECK_TEXT(bench.taken_lines.back(), "F000=0 from alarm: taken");
  CHECK(bench.stove.send_clear_alarm(bench.now_ms, "test"));
  bench.run(3 * POLL_ROUND_WAIT_MS);
  size_t stop_index = bench.sent.size();
  size_t clear_index = bench.sent.size();
  for (size_t index = 0; index < bench.sent.size(); index++) {
    const auto &frame = bench.sent[index];
    const bool is_power_write =
        frame[1] == functions::WRITE_REGISTERS && (frame[2] << 8 | frame[3]) == POWER_REGISTER;
    if (is_power_write && stop_index == bench.sent.size()) {
      stop_index = index;
    }
    if (frame[1] == functions::CLEAR_ALARM && clear_index == bench.sent.size()) {
      clear_index = index;
    }
  }
  CHECK(stop_index < bench.sent.size());
  CHECK(clear_index < bench.sent.size());
  CHECK(stop_index < clear_index);
  CHECK_TEXT(last_result_at_an_alarm(bench), "F000=0 confirmed");
  CHECK(!is_power_bit_on(bench));
  CHECK(!bench.stove.has_alarm());
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
}

TEST(a_stove_on_that_waits_when_the_new_alarm_is_read_is_dropped_by_the_stop) {
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    for (uint32_t phase_ms = 10; phase_ms <= 50; phase_ms += 10) {
      for (const bool is_stove_loop_first : {false, true}) {
        SimulatedBench bench;
        bench.use_wire_speed(stove_delay_ms);
        bench.use_board_loop_timing(phase_ms, is_stove_loop_first);
        start_with_the_power_bit_off(bench, "poll-round-off.txt");
        // The stand-in stove builds the answer of the next input read with the alarm
        bench.wire.input[test_support::ALARM_REGISTER] = 5;
        run_until_an_input_read_is_out(bench);
        const size_t sent_before = bench.sent.size();
        CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
        bench.run(6000);
        CHECK(bench.stove.has_alarm());
        CHECK(!is_power_bit_on(bench));
        CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
        CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
        CHECK_TEXT(last_result_at_an_alarm(bench), "F000=0 confirmed: already set");
      }
    }
  }
}

TEST(a_new_alarm_waits_for_f000_to_be_read) {
  SimulatedBench bench;
  start_on_at_the_wire_speed(bench);
  // Only the holding reads stop answering: F000 goes unread, the alarm is still read
  bench.wire.silent_function = functions::READ_HOLDING_REGISTERS;
  bench.run(7000);
  CHECK(!bench.stove.has_value(codes::STOVE_POWER));
  CHECK(bench.stove.has_value(codes::ALARM));
  bench.wire.input[test_support::ALARM_REGISTER] = 2;
  bench.run(3000);
  CHECK(bench.stove.has_alarm());
  CHECK_EQUAL(stops_at_an_alarm(bench), 0L);
  bench.wire.silent_function = 0;
  bench.run(6000);
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
  CHECK_TEXT(last_result_at_an_alarm(bench), "F000=0 confirmed");
  CHECK(!is_power_bit_on(bench));
}

TEST(an_alarm_first_read_after_its_block_went_stale_is_not_new) {
  SimulatedBench bench;
  start_on_at_the_wire_speed(bench);
  const uint32_t link_losses_before = bench.bus.link_loss_count();
  // Only the block of readings stops answering, for longer than Bus::stale_block_ms: the link stays up
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(3000);
  bench.wire.input[test_support::ALARM_REGISTER] = 5;
  bench.run(3000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.stove.has_value(codes::ALARM));
  bench.wire.silent_function = 0;
  bench.run(6000);
  CHECK_EQUAL(bench.bus.link_loss_count(), link_losses_before);
  CHECK(bench.stove.has_alarm());
  CHECK(is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 0L);
}

TEST(an_alarm_code_that_changes_with_no_read_of_none_is_not_a_new_alarm) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  raise_alarm(bench);
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
  // From the stove's panel
  bench.wire.holding[POWER_REGISTER] |= POWER_MASK;
  bench.wire.input[test_support::ALARM_REGISTER] = 5;
  bench.run(4 * POLL_ROUND_WAIT_MS);
  CHECK(bench.stove.has_alarm());
  CHECK(is_power_bit_on(bench));
  CHECK_EQUAL(stops_at_an_alarm(bench), 1L);
}

// LINK LOSS

// Presses "Clear alarm" on a stove that answers the clear and keeps the alarm, so the clear waits.
// Returns when it was asked.
static uint32_t send_a_clear_that_waits(SimulatedBench &bench) {
  bench.wire.keeps_alarm = true;
  const uint32_t clear_ms = bench.now_ms;
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(500);
  return clear_ms;
}

TEST(a_clear_waiting_when_the_link_goes_down_starts_nothing_once_it_comes_back) {
  SimulatedBench bench;
  // The link times out well within the confirmation time
  bench.bus.connection_timeout_ms = 3000;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  const uint32_t clear_ms = send_a_clear_that_waits(bench);
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "D012=0 not confirmed by the stove");
  // The link comes back with the alarm gone, still within the confirmation time of the clear
  bench.wire.is_silent = false;
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run_until_ready();
  CHECK(bench.now_ms - clear_ms < bench.stove.confirmation_timeout_ms);
  bench.run(bench.stove.confirmation_timeout_ms);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_EQUAL(power_writes(bench, true), 0u);
}

TEST(a_waiting_command_ends_at_link_loss_even_with_a_confirmation_time_past_the_link_timeout) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.stove.confirmation_timeout_ms = 10 * bench.bus.connection_timeout_ms;
  const uint32_t clear_ms = send_a_clear_that_waits(bench);
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "D012=0 not confirmed by the stove");
  CHECK(bench.now_ms - clear_ms < bench.stove.confirmation_timeout_ms);
}

TEST(a_motor_run_start_waiting_for_its_run_ends_not_confirmed_after_a_link_loss_inside_one_bus_loop) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.is_silent = true;
  bench.run(1000);
  const size_t results_before = bench.results.size();
  // Its frame goes unanswered: it waits for a read to show the run
  CHECK(bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "switch Pellet loading"));
  bench.run_until_a_request_is_out_at_the_link_timeout();
  CHECK(bench.has_sent("01430501"));
  CHECK_EQUAL(bench.results.size(), results_before);
  // Its answer has a size field, so it is complete as it arrives
  CHECK(bench.sent.back()[1] != functions::COMMAND);
  // One bus loop sees the link time out and the late answer that brings it back
  bench.step(test_support::LATE_ANSWER_MS);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(bench.last_result(), "D100=1 not confirmed by the stove");
  // The stove shows the run: nothing more ends
  const uint16_t feeder_mask = static_cast<uint16_t>(1u << test_support::FEEDER_MOTOR_BIT);
  bench.wire.input[test_support::MOTORS_REGISTER] |= feeder_mask;
  bench.wire.input[test_support::LOGIC_STATE_REGISTER] = test_support::LOGIC_STATE_MOTOR_RUN;
  bench.run(3000);
  CHECK(bench.stove.is_motor_run_on(codes::PELLET_LOADING));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
}

TEST(a_motor_run_start_whose_frame_ends_unanswered_as_the_link_times_out_ends_not_confirmed) {
  for (const bool stove_loop_first : {false, true}) {
    SimulatedBench bench;
    // The link times out before the stove state read goes stale
    bench.bus.connection_timeout_ms = 3000;
    start(bench, "poll-round-off.txt");
    bench.is_stove_loop_first = stove_loop_first;
    bench.wire.is_silent = true;
    const size_t results_before = bench.results.size();
    CHECK(bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "switch Pellet loading"));
    const size_t sent_before = bench.sent.size();
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent("01430501", sent_before); steps++) {
      bench.step();
    }
    CHECK(bench.has_sent("01430501", sent_before));
    // One late bus loop sees the link time out and ends the frame with no answer
    uint32_t late_ms = test_support::STEP_MS;
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.bus.is_connected(bench.now_ms + late_ms); steps++) {
      late_ms += test_support::STEP_MS;
    }
    CHECK(!bench.bus.is_connected(bench.now_ms + late_ms));
    bench.step(late_ms);
    bench.step();
    CHECK_EQUAL(bench.results.size(), results_before + 1);
    CHECK_TEXT(bench.last_result(), "D100=1 not confirmed by the stove");
    // The link comes back and the stove shows the run: nothing more ends
    bench.wire.is_silent = false;
    const uint16_t feeder_mask = static_cast<uint16_t>(1u << test_support::FEEDER_MOTOR_BIT);
    bench.wire.input[test_support::MOTORS_REGISTER] |= feeder_mask;
    bench.wire.input[test_support::LOGIC_STATE_REGISTER] = test_support::LOGIC_STATE_MOTOR_RUN;
    bench.run(3000);
    CHECK(bench.bus.is_connected(bench.now_ms));
    CHECK_EQUAL(bench.results.size(), results_before + 1);
  }
}

TEST(a_clear_waiting_when_the_link_goes_down_and_comes_back_inside_one_bus_loop_starts_nothing) {
  // The clear ends "not confirmed" at the link loss, and no start follows once the alarm is gone
  SimulatedBench bench;
  // The link times out well within the confirmation time; the motor-run test above meets that at the shipped
  // timings
  bench.bus.connection_timeout_ms = 3000;
  start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
  const uint32_t clear_ms = send_a_clear_that_waits(bench);
  CHECK(bench.has_sent("0142"));
  CHECK_EQUAL(bench.results.size(), 0u);
  bench.run_until_a_request_is_out_at_the_link_timeout();
  // One bus loop sees the link time out and the late answer that brings it back
  const uint32_t link_losses_before = bench.bus.link_loss_count();
  bench.step(test_support::LATE_ANSWER_MS);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.bus.link_loss_count(), link_losses_before + 1);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "D012=0 not confirmed by the stove");
  // The alarm is gone, still within the confirmation time of the clear
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(3000);
  CHECK(bench.now_ms - clear_ms < bench.stove.confirmation_timeout_ms);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_EQUAL(power_writes(bench, true), 0u);
}

TEST(a_stove_start_cut_by_a_link_loss_ends_once_and_holds_no_motor_run_after_the_wait) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t results_before = bench.results.size();
  // The stove stops answering as the start is asked for, until the link is down
  bench.wire.is_silent = true;
  CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
  run_until_result(bench, results_before);
  // The read that begins the start went out and got no answer
  CHECK_TEXT(bench.last_result(), "F000=1 no answer from the stove");
  const uint32_t start_ended_ms = bench.now_ms;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  bench.wire.is_silent = false;
  bench.run_until_ready();
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_EQUAL(power_writes(bench, true), 0u);
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  CHECK(bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS - WAIT_END_MARGIN_MS);
  check_no_motor_run_is_started(bench, STOVE_TURNED_ON_TEXT);
  while (bench.now_ms - start_ended_ms < MOTOR_RUN_AFTER_STOVE_START_MS + WAIT_END_MARGIN_MS) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
}

// CONTROLLER FIRMWARE

TEST(every_write_is_refused_on_a_firmware_the_table_does_not_list) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // D002 reads 480611_07
  bench.wire.input[0x0003] = 7;
  bench.run_until_ready();
  CHECK(!bench.stove.is_firmware_known());
  CHECK(!bench.bus.is_write_allowed());
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 not sent: unknown controller firmware");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: unknown controller firmware");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: unknown controller firmware");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK(!bench.has_sent("0143"  "0601"));
}

TEST(an_unknown_firmware_also_stops_the_board_info) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  bench.wire.input[0x0003] = 7;
  bench.bus.sends_board_info = true;
  BoardInfo info;
  info.is_wifi_connected = true;
  info.ssid = "Example WiFi";
  bench.bus.set_board_info(info);
  bench.run_until_ready();
  bench.run(2000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(no_board_info_goes_on_a_link_that_came_back_inside_one_bus_loop_before_the_firmware_is_read) {
  SimulatedBench bench;
  bench.bus.sends_board_info = true;
  BoardInfo info;
  info.is_wifi_connected = true;
  info.ssid = "Example WiFi";
  info.local_time = 0x6B1DFC22;
  bench.bus.set_board_info(info);
  start(bench, "poll-round-off.txt");
  // Two requests earlier: the link times out while a chrono read is out, not an input block's poll
  bench.bus.connection_timeout_ms -= 2 * (bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms);
  bench.silence_the_stove_in_a_poll_round();
  bench.run_until_a_request_is_out_at_the_link_timeout();
  // The late answer is not a read of the input registers: D002 stays unread after it
  CHECK(bench.sent.back()[1] != functions::READ_INPUT_REGISTERS);
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.runs_stove_loop = false;
  const size_t sent_before = bench.sent.size();
  bench.run(2000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
  CHECK(!bench.has_sent("0110", sent_before));
  CHECK(!bench.has_sent("0143130a", sent_before));
}

TEST(writes_go_out_on_an_unknown_firmware_once_the_device_allows_it) {
  SimulatedBench bench;
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  bench.wire.input[0x0003] = 7;
  bench.run_until_ready();
  CHECK(bench.bus.is_write_allowed());
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 confirmed");
}

TEST(no_write_goes_out_before_the_firmware_was_read) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // D002 is an input register: never read
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run_until_connected();
  bench.run(1500);
  CHECK(!bench.bus.is_write_allowed());
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the stove's state is not read yet");
  bench.run(1500);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_stove_stop_is_not_sent_before_the_firmware_was_read) {
  SimulatedBench bench;
  bench.wire.load("poll-round-on.txt");
  bench.wire.load("limits.txt");
  // D002 is an input register: never read
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run_until_connected();
  bench.run(1500);
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  CHECK(!bench.bus.is_write_allowed());
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: the stove's state is not read yet");
  bench.run(1500);
  CHECK(!bench.has_sent(POWER_READ_HEX));
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_setting_asked_for_right_after_the_first_firmware_read_is_taken) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // Only the master runs: the stove loop has not run since the firmware code was read
  bench.runs_stove_loop = false;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.stove.has_value(codes::FIRMWARE); steps++) {
    bench.step();
  }
  CHECK(bench.stove.is_firmware_known());
  CHECK(bench.bus.is_write_allowed());
  CHECK(bench.stove.send_command("E600", 2.0f, bench.now_ms, "test"));
  bench.runs_stove_loop = true;
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E600=2 confirmed");
}

// Runs until a read of the input registers has just gone out that will read D002 as 480611_07, a code the table
// does not list. A command asked for now is taken on the code read before, and waits behind that read.
static void read_another_firmware_code_behind_a_request_in_flight(SimulatedBench &bench) {
  bench.wire.input[0x0003] = 7;
  run_until_an_input_read_is_out(bench);
  CHECK(bench.stove.is_firmware_known());
}

TEST(a_setting_taken_before_the_firmware_code_read_another_code_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  read_another_firmware_code_behind_a_request_in_flight(bench);
  CHECK(bench.stove.send_command("E001", 23.0f, bench.now_ms, "test"));
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
  bench.run(bench.bus.command_max_age_ms);
  CHECK(!bench.stove.is_firmware_known());
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E001=23 not sent: controller firmware unread or unknown");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  // A command asked for after that read is refused at once
  CHECK_TEXT(send(bench, "E001", 23.0f), "E001=23 not sent: unknown controller firmware");
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
}

TEST(a_stove_start_taken_before_the_firmware_code_read_another_code_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  read_another_firmware_code_behind_a_request_in_flight(bench);
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  bench.run(bench.bus.command_max_age_ms);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "F000=1 not sent: controller firmware unread or unknown");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_stove_stop_taken_before_the_firmware_code_read_another_code_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  read_another_firmware_code_behind_a_request_in_flight(bench);
  const size_t sent_before = bench.sent.size();
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "test"));
  bench.run(bench.bus.command_max_age_ms);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "F000=0 not sent: controller firmware unread or unknown");
  CHECK_EQUAL(power_writes(bench, false, sent_before), 0u);
}

TEST(a_chrono_write_taken_before_the_firmware_code_read_another_code_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  read_another_firmware_code_behind_a_request_in_flight(bench);
  const size_t sent_before = bench.sent.size();
  CHECK(bench.stove.send_command("Z312", 120.0f, bench.now_ms, "test"));
  bench.run(bench.bus.command_max_age_ms);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "Z312=120 not sent: controller firmware unread or unknown");
  CHECK(!bench.has_sent("01431305", sent_before));
}

// How late the stove loop after the command runs: on time, one period, four periods.
constexpr uint32_t STOVE_LOOP_LATE_MS[] = {0, 50, 200};
// The same, plus one long enough for the link to go down and come back between two stove loops.
constexpr uint32_t LINK_LOSS_STOVE_LOOP_LATE_MS[] = {0, 50, 200, 1000};
// How long the two loops run at the board's periods before a test begins.
constexpr uint32_t BOARD_TIMING_FIRST_RUN_MS = 200;

// Runs `run_one` for each late time of `stove_loop_late_ms`, the stove loop at five places 10 ms apart, and both
// orders of the two loops.
static void for_every_board_loop_line_up(std::span<const uint32_t> stove_loop_late_ms,
                                         const std::function<void(uint32_t late_ms, uint32_t phase_ms,
                                                                  bool stove_loop_first)> &run_one) {
  for (const uint32_t late_ms : stove_loop_late_ms) {
    for (uint32_t phase_ms = BOARD_BUS_LOOP_INTERVAL_MS; phase_ms <= BOARD_STOVE_LOOP_INTERVAL_MS;
         phase_ms += BOARD_BUS_LOOP_INTERVAL_MS) {
      for (const bool stove_loop_first : {false, true}) {
        run_one(late_ms, phase_ms, stove_loop_first);
      }
    }
  }
}

// At the board's periods: for every line-up of the two loops, with the next stove loop late by each of
// STOVE_LOOP_LATE_MS, a fresh bench runs `ask` while the read that shows another firmware code is out. The
// command must end `expected_result` with `is_written` false.
static void for_every_board_loop_timing(const char *round, const std::function<void(SimulatedBench &)> &ask,
                                        const std::string &expected_result,
                                        const std::function<bool(const SimulatedBench &, size_t)> &is_written) {
  for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
    SimulatedBench bench;
    start(bench, round);
    bench.use_board_loop_timing(phase_ms, stove_loop_first);
    bench.run(BOARD_TIMING_FIRST_RUN_MS);
    read_another_firmware_code_behind_a_request_in_flight(bench);
    const size_t sent_before = bench.sent.size();
    const size_t results_before = bench.results.size();
    ask(bench);
    bench.delay_next_stove_loop(late_ms);
    bench.run(2500);
    CHECK_EQUAL(bench.results.size(), results_before + 1);
    CHECK_TEXT(bench.result(results_before), expected_result);
    CHECK(!is_written(bench, sent_before));
  });
}

TEST(the_bench_holds_the_next_stove_loop_late) {
  SimulatedBench bench;
  bench.use_board_loop_timing(BOARD_STOVE_LOOP_INTERVAL_MS, false);
  bench.run(BOARD_TIMING_FIRST_RUN_MS);
  constexpr uint32_t late_ms = 200;
  bench.delay_next_stove_loop(late_ms);
  const size_t loops_before = bench.stove_loop_at_ms.size();
  bench.run(500);
  CHECK(loops_before >= 1);
  CHECK(bench.stove_loop_at_ms.size() >= loops_before + 2);
  CHECK_EQUAL(bench.stove_loop_at_ms[loops_before] - bench.stove_loop_at_ms[loops_before - 1],
              BOARD_STOVE_LOOP_INTERVAL_MS + late_ms);
  CHECK_EQUAL(bench.stove_loop_at_ms[loops_before + 1] - bench.stove_loop_at_ms[loops_before],
              BOARD_STOVE_LOOP_INTERVAL_MS);
}

TEST(a_clear_waiting_through_a_link_loss_starts_nothing_however_the_board_loops_line_up) {
  for_every_board_loop_line_up(
      LINK_LOSS_STOVE_LOOP_LATE_MS, [](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
        SimulatedBench bench;
        // The link times out well within the confirmation time
        bench.bus.connection_timeout_ms = 3000;
        start_with_the_power_bit_off(bench, "poll-round-alarm.txt");
        bench.use_board_loop_timing(phase_ms, stove_loop_first);
        bench.run(BOARD_TIMING_FIRST_RUN_MS);
        const uint32_t clear_ms = send_a_clear_that_waits(bench);
        CHECK(bench.has_sent("0142"));
        bench.wire.is_silent = true;
        for (int steps = 0;
             steps < RESULT_WAIT_STEPS_MAX && bench.bus.is_connected(bench.now_ms + BOARD_BUS_LOOP_INTERVAL_MS);
             steps++) {
          bench.step();
        }
        bench.delay_next_stove_loop(late_ms);
        bench.step();
        CHECK(!bench.bus.is_connected(bench.now_ms));
        // The stove answers again with the alarm gone, within the confirmation time of the clear
        bench.wire.is_silent = false;
        bench.wire.input[test_support::ALARM_REGISTER] = 0;
        bench.run(3000);
        CHECK(bench.bus.is_connected(bench.now_ms));
        CHECK(bench.now_ms - clear_ms < bench.stove.confirmation_timeout_ms);
        CHECK_EQUAL(bench.results.size(), 1u);
        CHECK_TEXT(bench.result(0), "D012=0 not confirmed by the stove");
        CHECK_EQUAL(power_writes(bench, true), 0u);
      });
}

TEST(the_wait_after_a_motor_run_start_holds_until_10_s_at_the_board_loop_periods) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  bench.use_board_loop_timing(BOARD_BUS_LOOP_INTERVAL_MS, false);
  bench.run(BOARD_TIMING_FIRST_RUN_MS);
  // The start waits in the queue behind a request the stove answers late; the requests after it are answered
  // at once
  bench.answer_delay_ms = SLOW_ANSWER_MS;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.sent_at_ms.back() != bench.now_ms; steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.sent_at_ms.back(), bench.now_ms);
  bench.answer_delay_ms = 0;
  const uint32_t asked_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  bool is_frame_found = false;
  uint32_t frame_sent_ms = 0;
  for (size_t index = 0; index < bench.sent.size() && !is_frame_found; index++) {
    is_frame_found = to_hex(bench.sent[index]).starts_with("01430501");
    frame_sent_ms = bench.sent_at_ms[index];
  }
  CHECK(is_frame_found);
  CHECK(frame_sent_ms - asked_ms > JUST_BEFORE_END_MS);
  const uint32_t wait_end_ms = frame_sent_ms + bench.stove.start_after_motor_run_start_ms;
  while (bench.now_ms + JUST_BEFORE_END_MS < wait_end_ms) {
    bench.step();
  }
  check_no_stove_start_is_sent(bench, "not sent: pellet loading or burner cleaning is on");
  while (bench.now_ms < wait_end_ms + JUST_AFTER_END_MS) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

// Undoes a confirmed `start_command`, so the next one of its code is not "already set": its code gets the other
// value, or the clear gets `alarm` back at the stand-in stove, read.
static void undo_start(SimulatedBench &bench, const StartCommand &start_command, uint16_t alarm) {
  if (start_command.code == std::string(codes::ALARM)) {
    bench.wire.input[test_support::ALARM_REGISTER] = alarm;
    bench.run(POLL_ROUND_WAIT_MS);
    return;
  }
  const StartCommand other_value = {start_command.code, start_command.value != 0.0f ? 0.0f : 1.0f};
  CHECK_TEXT(send(bench, other_value.code, other_value.value), result_of(other_value, "confirmed"));
}

TEST(every_start_type_command_is_refused_until_its_rate_limit_has_passed_to_the_millisecond_at_the_board_loop_periods) {
  for (const StartCommand &start_command : START_COMMANDS) {
    for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
      SimulatedBench bench;
      CHECK(load_for_start(bench, start_command));
      bench.run_until_ready();
      bench.use_board_loop_timing(phase_ms, stove_loop_first);
      bench.run(BOARD_TIMING_FIRST_RUN_MS);
      const uint16_t alarm = bench.wire.input[test_support::ALARM_REGISTER];
      const uint32_t start_taken_ms = bench.now_ms;
      const size_t first_results_before = bench.results.size();
      CHECK(ask_for(bench, start_command));
      run_until_result(bench, first_results_before);
      CHECK_TEXT(bench.last_result(), result_of(start_command, "confirmed"));
      undo_start(bench, start_command, alarm);
      const uint32_t limit_end_ms = start_taken_ms + bench.stove.start_rate_limit_ms;
      // The stove loop due last before the end of the limit runs late_ms late
      while (bench.now_ms + BOARD_STOVE_LOOP_INTERVAL_MS < limit_end_ms) {
        bench.step();
      }
      bench.delay_next_stove_loop(late_ms);
      while (bench.now_ms + BOARD_BUS_LOOP_INTERVAL_MS < limit_end_ms) {
        bench.step();
      }
      CHECK(!ask_for_at(bench, start_command, limit_end_ms - 1));
      CHECK_TEXT(bench.last_result(), result_of(start_command, "not sent: repeated too soon"));
      bench.step();
      CHECK_EQUAL(bench.now_ms, limit_end_ms);
      const size_t results_before = bench.results.size();
      CHECK(ask_for(bench, start_command));
      run_until_result(bench, results_before);
      CHECK_TEXT(bench.last_result(), result_of(start_command, "confirmed"));
    });
  }
}

// A wait a start leaves behind: once `start` went out, `refused` ends with `refused_text` until a stove loop
// runs `wait_ms` or more after the bus loop that ended the start's write.
struct WaitAfterAStart {
  StartCommand start;
  StartCommand refused;
  const char *refused_text;
  uint32_t Stove::*wait_ms;
};
const WaitAfterAStart WAITS_AFTER_A_START[] = {
    {{codes::PELLET_LOADING, 1.0f}, {codes::STOVE_POWER, 1.0f}, "not sent: pellet loading or burner cleaning is on",
     &Stove::start_after_motor_run_start_ms},
    {{codes::BURNER_CLEANING, 1.0f}, {codes::STOVE_POWER, 1.0f}, "not sent: pellet loading or burner cleaning is on",
     &Stove::start_after_motor_run_start_ms},
    {{codes::STOVE_POWER, 1.0f}, {codes::PELLET_LOADING, 1.0f},
     "not sent: the stove is turned on or was just turned on", &Stove::motor_run_after_stove_start_ms},
    {{codes::STOVE_POWER, 1.0f}, {codes::BURNER_CLEANING, 1.0f},
     "not sent: the stove is turned on or was just turned on", &Stove::motor_run_after_stove_start_ms},
};

// At the board's periods: sends the wait's start, runs until it is confirmed and undoes it. Returns the end of the
// wait: its length after the bus loop that ended the start's write.
static uint32_t begin_wait_after_a_start(SimulatedBench &bench, const WaitAfterAStart &wait, uint32_t phase_ms,
                                         bool stove_loop_first) {
  CHECK(load_for_start(bench, wait.start));
  bench.run_until_ready();
  bench.use_board_loop_timing(phase_ms, stove_loop_first);
  bench.run(BOARD_TIMING_FIRST_RUN_MS);
  const uint16_t alarm = bench.wire.input[test_support::ALARM_REGISTER];
  const size_t results_before = bench.results.size();
  CHECK(ask_for(bench, wait.start));
  CHECK(bench.bus.has_unfinished_write());
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.bus.has_unfinished_write(); steps++) {
    bench.step();
  }
  const uint32_t start_ended_ms = bench.now_ms;
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), result_of(wait.start, "confirmed"));
  undo_start(bench, wait.start, alarm);
  return start_ended_ms + bench.stove.*wait.wait_ms;
}

// Runs at the board's periods to the last bus loop before `due_by_ms + late_ms`, with the stove loop due last at
// or before `due_by_ms` held until then. Returns that time: the caller then steps the bench by that time less
// `now_ms`, and the stove loop runs in that step.
static uint32_t run_until_before_the_stove_loop_held_to(SimulatedBench &bench, uint32_t due_by_ms,
                                                        uint32_t late_ms) {
  while (bench.stove_loop_at_ms.back() + 2 * BOARD_STOVE_LOOP_INTERVAL_MS <= due_by_ms) {
    bench.step();
  }
  const uint32_t due_ms = bench.stove_loop_at_ms.back() + BOARD_STOVE_LOOP_INTERVAL_MS;
  const uint32_t run_at_ms = due_by_ms + late_ms;
  bench.delay_next_stove_loop(run_at_ms - due_ms);
  while (bench.now_ms + BOARD_BUS_LOOP_INTERVAL_MS < run_at_ms) {
    bench.step();
  }
  return run_at_ms;
}

TEST(the_wait_after_a_start_still_holds_at_a_late_stove_loop_1_ms_before_its_end_at_the_board_loop_periods) {
  for (const WaitAfterAStart &wait : WAITS_AFTER_A_START) {
    for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
      SimulatedBench bench;
      const uint32_t wait_end_ms = begin_wait_after_a_start(bench, wait, phase_ms, stove_loop_first);
      const uint32_t loop_ms = run_until_before_the_stove_loop_held_to(bench, wait_end_ms - 1 - late_ms, late_ms);
      bench.step(loop_ms - bench.now_ms);
      CHECK_EQUAL(bench.stove_loop_at_ms.back(), wait_end_ms - 1);
      CHECK(!ask_for(bench, wait.refused));
      CHECK_TEXT(bench.last_result(), result_of(wait.refused, wait.refused_text));
    });
  }
}

TEST(the_wait_after_a_start_ends_at_the_stove_loop_due_at_its_end_on_time_or_late_at_the_board_loop_periods) {
  for (const WaitAfterAStart &wait : WAITS_AFTER_A_START) {
    for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
      SimulatedBench bench;
      const uint32_t wait_end_ms = begin_wait_after_a_start(bench, wait, phase_ms, stove_loop_first);
      const uint32_t loop_ms = run_until_before_the_stove_loop_held_to(bench, wait_end_ms, late_ms);
      CHECK(bench.stove_loop_at_ms.back() < wait_end_ms);
      CHECK(!ask_for(bench, wait.refused));
      CHECK_TEXT(bench.last_result(), result_of(wait.refused, wait.refused_text));
      bench.step(loop_ms - bench.now_ms);
      CHECK_EQUAL(bench.stove_loop_at_ms.back(), wait_end_ms + late_ms);
      const size_t results_before = bench.results.size();
      CHECK(ask_for(bench, wait.refused));
      run_until_result(bench, results_before);
      CHECK_TEXT(bench.last_result(), result_of(wait.refused, "confirmed"));
    });
  }
}

// A command that waits for the stove's report, and the switch of the stand-in stove that makes it answer the
// command and never report it. A motor run's stop (value 0) finds its run on.
struct CommandTheStoveDoesNotReport {
  const char *code;
  float value;
  bool test_support::SimulatedStove::*does_not_report;
};
const CommandTheStoveDoesNotReport COMMANDS_THE_STOVE_DOES_NOT_REPORT[] = {
    {codes::ALARM, 0.0f, &test_support::SimulatedStove::keeps_alarm},
    {codes::PELLET_LOADING, 1.0f, &test_support::SimulatedStove::ignores_motor_runs},
    {codes::BURNER_CLEANING, 1.0f, &test_support::SimulatedStove::ignores_motor_runs},
    {codes::PELLET_LOADING, 0.0f, &test_support::SimulatedStove::ignores_motor_runs},
    {codes::BURNER_CLEANING, 0.0f, &test_support::SimulatedStove::ignores_motor_runs},
};

// At the board's periods: asks for `command` on a stand-in stove that never reports it. Returns the end of its
// wait for confirmation: confirmation_timeout_ms after it was asked for.
static uint32_t begin_wait_for_confirmation(SimulatedBench &bench, const CommandTheStoveDoesNotReport &command,
                                            uint32_t phase_ms, bool stove_loop_first) {
  const StartCommand asked = {command.code, command.value};
  CHECK(load_for_start(bench, asked));
  bench.run_until_ready();
  if (is_motor_run_code(command.code) && command.value == 0.0f) {
    show_motor_run(bench, command.code == std::string(codes::PELLET_LOADING));
  }
  bench.use_board_loop_timing(phase_ms, stove_loop_first);
  bench.run(BOARD_TIMING_FIRST_RUN_MS);
  bench.wire.*command.does_not_report = true;
  const uint32_t asked_ms = bench.now_ms;
  CHECK(ask_for(bench, asked));
  return asked_ms + bench.stove.confirmation_timeout_ms;
}

TEST(the_wait_for_confirmation_still_holds_at_a_late_stove_loop_at_its_end_at_the_board_loop_periods) {
  for (const CommandTheStoveDoesNotReport &command : COMMANDS_THE_STOVE_DOES_NOT_REPORT) {
    for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
      SimulatedBench bench;
      const uint32_t wait_end_ms = begin_wait_for_confirmation(bench, command, phase_ms, stove_loop_first);
      const size_t results_before = bench.results.size();
      const uint32_t loop_ms = run_until_before_the_stove_loop_held_to(bench, wait_end_ms - late_ms, late_ms);
      bench.step(loop_ms - bench.now_ms);
      CHECK_EQUAL(bench.stove_loop_at_ms.back(), wait_end_ms);
      CHECK_EQUAL(bench.results.size(), results_before);
      CHECK(!bench.stove.is_idle());
    });
  }
}

TEST(the_wait_for_confirmation_ends_at_the_first_stove_loop_after_its_end_on_time_or_late_at_the_board_loop_periods) {
  for (const CommandTheStoveDoesNotReport &command : COMMANDS_THE_STOVE_DOES_NOT_REPORT) {
    for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
      SimulatedBench bench;
      const uint32_t wait_end_ms = begin_wait_for_confirmation(bench, command, phase_ms, stove_loop_first);
      const size_t results_before = bench.results.size();
      const uint32_t loop_ms = run_until_before_the_stove_loop_held_to(bench, wait_end_ms + 1, late_ms);
      CHECK(bench.stove_loop_at_ms.back() <= wait_end_ms);
      CHECK_EQUAL(bench.results.size(), results_before);
      bench.step(loop_ms - bench.now_ms);
      CHECK_EQUAL(bench.stove_loop_at_ms.back(), wait_end_ms + 1 + late_ms);
      CHECK_EQUAL(bench.results.size(), results_before + 1);
      CHECK_TEXT(bench.last_result(), result_of({command.code, command.value}, "not confirmed by the stove"));
    });
  }
}

// How long before the end of the wait the read that reports goes out. Its answer takes 1 ms longer, inside the
// answer timeout.
constexpr uint32_t REPORT_READ_BEFORE_WAIT_END_MS = 200;

TEST(a_clear_reported_1_ms_after_the_wait_for_confirmation_is_confirmed_by_the_stove_loop_that_sees_the_report) {
  for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
    SimulatedBench bench;
    start(bench, "poll-round-alarm.txt");
    bench.use_board_loop_timing(phase_ms, stove_loop_first);
    bench.run(BOARD_TIMING_FIRST_RUN_MS);
    // The input reads go out one poll interval apart: one of them REPORT_READ_BEFORE_WAIT_END_MS before the end
    run_until_an_input_read_is_out(bench);
    bench.run(REPORT_READ_BEFORE_WAIT_END_MS);
    bench.wire.keeps_alarm = true;
    const uint32_t asked_ms = bench.now_ms;
    CHECK(bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE));
    const size_t results_before = bench.results.size();
    const uint32_t wait_end_ms = asked_ms + bench.stove.confirmation_timeout_ms;
    const uint32_t read_out_ms = wait_end_ms - REPORT_READ_BEFORE_WAIT_END_MS;
    while (bench.now_ms + BOARD_BUS_LOOP_INTERVAL_MS < read_out_ms) {
      bench.step();
    }
    // The stove reports no alarm in the read that goes out now; its answer comes in 1 ms after the wait
    bench.wire.input[test_support::ALARM_REGISTER] = 0;
    bench.answer_delay_ms = wait_end_ms + 1 - read_out_ms;
    bench.step();
    bench.answer_delay_ms = 0;
    CHECK_EQUAL(bench.sent_at_ms.back(), read_out_ms);
    CHECK(bench.sent.back()[1] == functions::READ_INPUT_REGISTERS);
    // The stove loop due last at or before the first millisecond after the wait runs late_ms late
    while (bench.stove_loop_at_ms.back() + 2 * BOARD_STOVE_LOOP_INTERVAL_MS <= wait_end_ms + 1) {
      bench.step();
    }
    const uint32_t due_ms = bench.stove_loop_at_ms.back() + BOARD_STOVE_LOOP_INTERVAL_MS;
    const uint32_t loop_ms = wait_end_ms + 1 + late_ms;
    bench.delay_next_stove_loop(loop_ms - due_ms);
    while (bench.now_ms < wait_end_ms) {
      bench.step();
    }
    CHECK_EQUAL(bench.now_ms, wait_end_ms);
    CHECK(bench.stove.has_alarm());
    CHECK_EQUAL(bench.results.size(), results_before);
    bench.step(1);
    CHECK(!bench.stove.has_alarm());
    while (bench.stove_loop_at_ms.back() < loop_ms) {
      CHECK_EQUAL(bench.results.size(), results_before);
      bench.step();
    }
    CHECK_EQUAL(bench.stove_loop_at_ms.back(), loop_ms);
    CHECK_EQUAL(bench.results.size(), results_before + 1);
    // A stove loop that runs before the bus loop of its own step does not see that step's read
    const bool is_read_seen = late_ms > 0 || !stove_loop_first;
    CHECK_TEXT(bench.last_result(), is_read_seen ? "D012=0 confirmed" : "D012=0 not confirmed by the stove");
  });
}

// At the board's periods: sends `start_command`, runs until it is confirmed and undoes it. Returns the end of its
// rate limit: start_rate_limit_ms after it was asked for.
static uint32_t begin_rate_limit(SimulatedBench &bench, const StartCommand &start_command, uint32_t phase_ms,
                                 bool stove_loop_first) {
  // A wait after a stove start shorter than the rate limit: only the limit holds the stove busy at its end
  bench.stove.motor_run_after_stove_start_ms = bench.stove.start_rate_limit_ms / 2;
  CHECK(load_for_start(bench, start_command));
  bench.run_until_ready();
  bench.use_board_loop_timing(phase_ms, stove_loop_first);
  bench.run(BOARD_TIMING_FIRST_RUN_MS);
  const uint16_t alarm = bench.wire.input[test_support::ALARM_REGISTER];
  const uint32_t start_taken_ms = bench.now_ms;
  const size_t results_before = bench.results.size();
  CHECK(ask_for(bench, start_command));
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), result_of(start_command, "confirmed"));
  undo_start(bench, start_command, alarm);
  return start_taken_ms + bench.stove.start_rate_limit_ms;
}

TEST(the_stove_is_not_idle_at_a_late_stove_loop_1_ms_before_the_end_of_a_rate_limit_at_the_board_loop_periods) {
  for (const StartCommand &start_command : START_COMMANDS) {
    for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
      SimulatedBench bench;
      const uint32_t limit_end_ms = begin_rate_limit(bench, start_command, phase_ms, stove_loop_first);
      const uint32_t loop_ms = run_until_before_the_stove_loop_held_to(bench, limit_end_ms - 1 - late_ms, late_ms);
      bench.step(loop_ms - bench.now_ms);
      CHECK_EQUAL(bench.stove_loop_at_ms.back(), limit_end_ms - 1);
      CHECK(!bench.stove.is_idle());
    });
  }
}

TEST(the_stove_is_idle_from_the_stove_loop_due_at_the_end_of_a_rate_limit_on_time_or_late_at_the_board_loop_periods) {
  for (const StartCommand &start_command : START_COMMANDS) {
    for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
      SimulatedBench bench;
      const uint32_t limit_end_ms = begin_rate_limit(bench, start_command, phase_ms, stove_loop_first);
      const uint32_t loop_ms = run_until_before_the_stove_loop_held_to(bench, limit_end_ms, late_ms);
      CHECK(bench.stove_loop_at_ms.back() < limit_end_ms);
      CHECK(!bench.stove.is_idle());
      bench.step(loop_ms - bench.now_ms);
      CHECK_EQUAL(bench.stove_loop_at_ms.back(), limit_end_ms + late_ms);
      CHECK(bench.stove.is_idle());
    });
  }
}

// The stove ends pellet loading feeder first, and the first stove loop after the read that shows it runs `late_ms`
// late. Returns when the stove loop last ran with pellet loading showing: a stove loop that runs before the bus
// loop of its own step does not see that step's read.
static uint32_t run_until_a_stove_loop_sees_the_feeder_bit_off(SimulatedBench &bench, uint32_t late_ms) {
  bench.wire.input[test_support::MOTORS_REGISTER] &= static_cast<uint16_t>(~(1u << test_support::FEEDER_MOTOR_BIT));
  run_until_an_input_read_is_out(bench);
  bench.delay_next_stove_loop(late_ms);
  uint32_t last_seen_ms = bench.stove_loop_at_ms.back();
  bool has_seen_the_bit_off = false;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !has_seen_the_bit_off; steps++) {
    const bool was_on_before_the_step = bench.stove.is_motor_run_on(codes::PELLET_LOADING);
    bench.step();
    if (bench.stove_loop_at_ms.back() != bench.now_ms) {
      continue;
    }
    const bool is_on_at_the_stove_loop =
        bench.is_stove_loop_first ? was_on_before_the_step : bench.stove.is_motor_run_on(codes::PELLET_LOADING);
    has_seen_the_bit_off = !is_on_at_the_stove_loop;
    last_seen_ms = is_on_at_the_stove_loop ? bench.now_ms : last_seen_ms;
  }
  CHECK(has_seen_the_bit_off);
  CHECK(bench.stove.is_motor_run_on(codes::BURNER_CLEANING));
  CHECK_EQUAL(bench.now_ms - last_seen_ms, BOARD_STOVE_LOOP_INTERVAL_MS + late_ms);
  return last_seen_ms;
}

TEST(burner_cleaning_shows_on_5_s_after_the_last_stove_loop_that_saw_pellet_loading_also_with_late_stove_loops) {
  for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
    SimulatedBench bench;
    start(bench, "poll-round-off.txt");
    bench.use_board_loop_timing(phase_ms, stove_loop_first);
    bench.run(BOARD_TIMING_FIRST_RUN_MS);
    CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
    bench.run(POLL_ROUND_WAIT_MS);
    CHECK(bench.stove.is_motor_run_shown_on(codes::PELLET_LOADING, bench.now_ms));
    const uint32_t last_seen_ms = run_until_a_stove_loop_sees_the_feeder_bit_off(bench, late_ms);
    const uint32_t wait_end_ms = last_seen_ms + bench.stove.feeder_off_before_motor_run_end_ms;
    // The stove loop due last at or before the end of the wait runs late_ms after it
    while (bench.stove_loop_at_ms.back() + 2 * BOARD_STOVE_LOOP_INTERVAL_MS <= wait_end_ms) {
      CHECK(!bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
      bench.step();
    }
    const uint32_t due_ms = bench.stove_loop_at_ms.back() + BOARD_STOVE_LOOP_INTERVAL_MS;
    bench.delay_next_stove_loop(wait_end_ms + late_ms - due_ms);
    while (bench.now_ms + BOARD_BUS_LOOP_INTERVAL_MS < wait_end_ms - 1) {
      bench.step();
    }
    bench.step(wait_end_ms - 1 - bench.now_ms);
    CHECK(!bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
    bench.step(1);
    CHECK_EQUAL(bench.now_ms, wait_end_ms);
    CHECK(bench.stove_loop_at_ms.back() == wait_end_ms || bench.stove_loop_at_ms.back() < wait_end_ms - 1);
    CHECK(bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
    while (bench.stove_loop_at_ms.back() < wait_end_ms + late_ms) {
      bench.step();
    }
    CHECK_EQUAL(bench.stove_loop_at_ms.back(), wait_end_ms + late_ms);
    CHECK(bench.stove.is_motor_run_shown_on(codes::BURNER_CLEANING, bench.now_ms));
    CHECK(!bench.stove.is_motor_run_shown_on(codes::PELLET_LOADING, bench.now_ms));
  });
}

TEST(a_setting_taken_before_the_firmware_code_read_another_code_is_not_sent_with_a_late_stove_loop) {
  for_every_board_loop_timing(
      "poll-round-off.txt",
      [](SimulatedBench &bench) { CHECK(bench.stove.send_command("E001", 23.0f, bench.now_ms, "test")); },
      "E001=23 not sent: controller firmware unread or unknown",
      [](const SimulatedBench &bench, size_t sent_before) { return bench.has_sent("0110", sent_before); });
}

TEST(a_pellet_loading_start_taken_before_the_firmware_code_read_another_code_is_not_sent_with_a_late_stove_loop) {
  for_every_board_loop_timing(
      "poll-round-off.txt",
      [](SimulatedBench &bench) {
        CHECK(bench.stove.send_command(codes::PELLET_LOADING, 1.0f, bench.now_ms, "test"));
      },
      "D100=1 not sent: controller firmware unread or unknown",
      [](const SimulatedBench &bench, size_t sent_before) { return bench.has_sent("01430501", sent_before); });
}

TEST(a_clear_taken_before_the_firmware_code_read_another_code_is_not_sent_with_a_late_stove_loop) {
  for_every_board_loop_timing(
      "poll-round-alarm.txt",
      [](SimulatedBench &bench) {
        CHECK(bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE));
      },
      "D012=0 not sent: controller firmware unread or unknown",
      [](const SimulatedBench &bench, size_t sent_before) {
        return bench.has_sent("0142", sent_before) || power_writes(bench, true, sent_before) != 0;
      });
}

TEST(a_stove_start_taken_before_the_firmware_code_read_another_code_is_not_sent_with_a_late_stove_loop) {
  for_every_board_loop_timing(
      "poll-round-off.txt",
      [](SimulatedBench &bench) { CHECK(bench.stove.send_start(bench.now_ms, "switch Stove")); },
      "F000=1 not sent: controller firmware unread or unknown",
      [](const SimulatedBench &bench, size_t sent_before) { return power_writes(bench, true, sent_before) != 0; });
}

TEST(a_stove_stop_taken_before_the_firmware_code_read_another_code_is_not_sent_with_a_late_stove_loop) {
  for_every_board_loop_timing(
      "poll-round-on.txt",
      [](SimulatedBench &bench) {
        CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove"));
      },
      "F000=0 not sent: controller firmware unread or unknown",
      [](const SimulatedBench &bench, size_t sent_before) { return power_writes(bench, false, sent_before) != 0; });
}

TEST(a_stove_that_is_gone_leaves_the_master_taking_no_write) {
  test_support::SimulatedStove wire;
  wire.load("poll-round-off.txt");
  wire.load("limits.txt");
  Bus bus(bus_profile());
  Frame answer;
  bus.transmit = [&wire, &answer](const Frame &request) { answer = wire.answer(request); };
  {
    Stove stove(bus, code_table());
    CHECK(bus.is_write_allowed);
  }
  CHECK(!bus.is_write_allowed);
  // The master reads the stove until every block was read
  uint32_t now_ms = 0;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bus.is_ready(); steps++) {
    now_ms += test_support::STEP_MS;
    for (const uint8_t byte : answer) {
      bus.feed_byte(byte, now_ms);
    }
    answer.clear();
    bus.loop(now_ms);
  }
  CHECK(bus.is_ready() && bus.is_connected(now_ms));
  std::vector<WriteResult> results;
  CHECK(!bus.write_registers(0x0430, {2}, now_ms, [&results](WriteResult result) { results.push_back(result); }));
  CHECK(results.size() == 1u && results[0] == WriteResult::BLOCKED);
}

// THE WAIT AFTER THE STOVE STARTS ANSWERING

// Turns on the wait after the stove started answering, which the bench turns off, with the stove's default.
static void use_the_wait_after_answering_start(SimulatedBench &bench) {
  Bus bus(bus_profile());
  const Stove stove(bus, code_table());
  bench.stove.start_after_answering_start_ms = stove.start_after_answering_start_ms;
}

TEST(every_start_type_command_is_refused_right_after_the_stove_started_answering) {
  for (const StartCommand &start_command : START_COMMANDS) {
    SimulatedBench bench;
    use_the_wait_after_answering_start(bench);
    CHECK(load_for_start(bench, start_command));
    bench.run_until_ready();
    CHECK(!ask_for(bench, start_command));
    CHECK_TEXT(bench.last_result(), result_of(start_command, "not sent: the stove just started answering"));
    bench.run(300);
    CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  }
}

TEST(a_start_refused_for_the_wait_logs_how_long_the_stove_was_answering_rounded_down) {
  SimulatedBench bench;
  use_the_wait_after_answering_start(bench);
  start(bench, "poll-round-off.txt");
  // Rounded to the nearest tenth it would read 12.4
  bench.run(12360 - (bench.now_ms - bench.bus.answering_start_ms()));
  CHECK(bench.now_ms - bench.bus.answering_start_ms() < 12400);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the stove just started answering");
  CHECK_TEXT(bench.last_detail(), "answering for 12.3 s");
}

TEST(every_start_type_command_is_refused_until_the_wait_after_answering_start_has_passed_to_the_millisecond_at_the_board_loop_periods) {
  for (const StartCommand &start_command : START_COMMANDS) {
    for_every_board_loop_line_up(STOVE_LOOP_LATE_MS, [&](uint32_t late_ms, uint32_t phase_ms, bool stove_loop_first) {
      SimulatedBench bench;
      use_the_wait_after_answering_start(bench);
      CHECK(load_for_start(bench, start_command));
      // At the board's periods from the start, so the stove starts answering in a bus loop at them
      bench.use_board_loop_timing(phase_ms, stove_loop_first);
      bench.run_until_ready();
      const uint32_t wait_end_ms = bench.bus.answering_start_ms() + bench.stove.start_after_answering_start_ms;
      // The stove loop due last before the end of the wait runs late_ms late
      while (bench.now_ms + BOARD_STOVE_LOOP_INTERVAL_MS < wait_end_ms) {
        bench.step();
      }
      bench.delay_next_stove_loop(late_ms);
      while (bench.now_ms + BOARD_BUS_LOOP_INTERVAL_MS < wait_end_ms) {
        bench.step();
      }
      CHECK(!ask_for_at(bench, start_command, wait_end_ms - 1));
      CHECK_TEXT(bench.last_result(), result_of(start_command, "not sent: the stove just started answering"));
      CHECK_TEXT(bench.last_detail(), "answering for 34.9 s");
      bench.step();
      CHECK_EQUAL(bench.now_ms, wait_end_ms);
      const size_t results_before = bench.results.size();
      CHECK(ask_for(bench, start_command));
      run_until_result(bench, results_before);
      CHECK_TEXT(bench.last_result(), result_of(start_command, "confirmed"));
    });
  }
}

TEST(the_wait_starts_again_when_the_stove_answers_after_a_link_loss) {
  SimulatedBench bench;
  use_the_wait_after_answering_start(bench);
  start(bench, "poll-round-off.txt");
  bench.run(bench.stove.start_after_answering_start_ms);
  const uint32_t first_start_ms = bench.bus.answering_start_ms();
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  bench.wire.is_silent = false;
  bench.run_until_ready();
  CHECK(bench.bus.answering_start_ms() != first_start_ms);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the stove just started answering");
  bench.run(bench.stove.start_after_answering_start_ms);
  CHECK_EQUAL(power_writes(bench, true, sent_before), 0u);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

TEST(every_start_type_command_is_refused_again_when_the_stove_answers_after_answer_gap_ms_with_the_link_up) {
  for (const StartCommand &start_command : START_COMMANDS) {
    SimulatedBench bench;
    use_the_wait_after_answering_start(bench);
    CHECK(load_for_start(bench, start_command));
    bench.run_until_ready();
    bench.run(bench.stove.start_after_answering_start_ms);
    bench.answer_again_after(bench.bus.answer_gap_ms);
    CHECK_EQUAL(bench.bus.link_loss_count(), 0u);
    CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
    CHECK(!ask_for(bench, start_command));
    CHECK_TEXT(bench.last_result(), result_of(start_command, "not sent: the stove just started answering"));
    bench.run(bench.stove.start_after_answering_start_ms);
    CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
    const size_t results_before = bench.results.size();
    CHECK(ask_for(bench, start_command));
    run_until_result(bench, results_before);
    CHECK_TEXT(bench.last_result(), result_of(start_command, "confirmed"));
  }
}

// Runs a loaded bench past the wait after the stove started answering, until 1.4 s after a read of the stove's
// state, with no poll round to come: a command asked for then waits for the next bus loop. Returns when that read's
// answer came.
static uint32_t run_to_a_free_line(SimulatedBench &bench) {
  use_the_wait_after_answering_start(bench);
  bench.run_until_ready();
  bench.run(bench.stove.start_after_answering_start_ms);
  run_until_an_input_read_is_out(bench);
  // The input block's poll is the last of its round
  bench.bus.poll_interval_ms = 60000;
  bench.step();
  const uint32_t answer_ms = bench.last_answer_ms;
  bench.run(1400);
  return answer_ms;
}

// Sets what the stand-in stove holds after it was loaded.
using StoveSetter = std::function<void(SimulatedBench &)>;

// Loads the bench for `start_command`, then `set_stove` when given, and asks for it as run_to_a_free_line leaves
// it. Returns when the read before it was answered.
static uint32_t ask_for_a_start_with_the_line_free(SimulatedBench &bench, const StartCommand &start_command,
                                                   const StoveSetter &set_stove = nullptr) {
  CHECK(load_for_start(bench, start_command));
  if (set_stove) {
    set_stove(bench);
  }
  const uint32_t answer_ms = run_to_a_free_line(bench);
  CHECK(ask_for(bench, start_command));
  return answer_ms;
}

// Asks for `start_command` with the line free; the input block's poll goes first, answer_gap_ms after the last
// answer, and its answer starts the answering again. Checks that nothing of the start is sent.
static void check_not_sent_when_the_stove_starts_answering_again(SimulatedBench &bench,
                                                                 const StartCommand &start_command,
                                                                 const StoveSetter &set_stove = nullptr) {
  const uint32_t answer_ms = ask_for_a_start_with_the_line_free(bench, start_command, set_stove);
  const size_t results_before = bench.results.size();
  const size_t sent_before = bench.sent.size();
  bench.step(answer_ms + bench.bus.answer_gap_ms - bench.now_ms);
  run_until_result(bench, results_before);
  CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
  CHECK_TEXT(bench.last_result(), result_of(start_command, "not sent: the stove just started answering"));
  bench.run(1000);
  CHECK_EQUAL(bench.sent.size(), sent_before + 1);
  CHECK(bench.has_sent(INPUT_POLL_PREFIX_HEX, sent_before));
}

// Asks for `start_command` with the line free; the stove stops answering, and the input block's poll that goes
// first gets no answer. Checks that nothing of the start is sent.
static void check_not_sent_when_the_stove_stops_answering(SimulatedBench &bench, const StartCommand &start_command,
                                                          const StoveSetter &set_stove = nullptr) {
  const uint32_t answer_ms = ask_for_a_start_with_the_line_free(bench, start_command, set_stove);
  const size_t results_before = bench.results.size();
  const size_t sent_before = bench.sent.size();
  bench.wire.is_silent = true;
  bench.step(answer_ms + bench.bus.input_block_max_age_ms - bench.now_ms);
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), result_of(start_command, "not sent: the stove stopped answering"));
  bench.run(1000);
  CHECK_EQUAL(bench.sent.size(), sent_before + 1);
  CHECK(bench.has_sent(INPUT_POLL_PREFIX_HEX, sent_before));
}

TEST(every_start_type_command_taken_before_the_stove_starts_answering_again_is_not_sent) {
  for (const StartCommand &start_command : START_COMMANDS) {
    SimulatedBench bench;
    check_not_sent_when_the_stove_starts_answering_again(bench, start_command);
  }
}

TEST(every_start_type_command_whose_turn_comes_long_after_the_last_answer_is_not_sent) {
  for (const StartCommand &start_command : START_COMMANDS) {
    SimulatedBench bench;
    check_not_sent_when_the_stove_stops_answering(bench, start_command);
  }
}

TEST(a_start_asked_for_at_a_time_before_the_stove_started_answering_is_refused) {
  const StartCommand stove_start = {codes::STOVE_POWER, 1.0f};
  SimulatedBench bench;
  use_the_wait_after_answering_start(bench);
  CHECK(load_for_start(bench, stove_start));
  bench.run_until_ready();
  bench.run(bench.stove.start_after_answering_start_ms);
  bench.answer_again_after(bench.bus.answer_gap_ms);
  CHECK(!ask_for_at(bench, stove_start, bench.bus.answering_start_ms() - 1));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: the stove just started answering");
  CHECK_TEXT(bench.last_detail(), "answering for 0.0 s");
}

TEST(no_stop_is_refused_right_after_the_stove_started_answering) {
  SimulatedBench bench;
  use_the_wait_after_answering_start(bench);
  start_turned_on_with_the_state_off(bench);
  show_motor_run(bench, true);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.has_sent("0143050000000000", sent_before));
  show_motor_run(bench, false);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_EQUAL(power_writes(bench, false, sent_before), 1u);
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed");
  CHECK(bench.has_sent("0143060000000000", sent_before));
  CHECK(bench.now_ms - bench.bus.answering_start_ms() < bench.stove.start_after_answering_start_ms);
}

TEST(no_start_is_held_again_once_the_wait_is_over_however_long_the_stove_keeps_answering) {
  // 24.8 days on, the signed time since the start of answering reads below 0. 49.7 days less 20 s on, the
  // 32-bit clock reads 16 s after it again
  for (const uint32_t later_ms : {0x80000000u + 5000u, 0u - 20000u}) {
    SimulatedBench bench;
    use_the_wait_after_answering_start(bench);
    start(bench, "poll-round-off.txt");
    bench.run(bench.stove.start_after_answering_start_ms + 1000);
    // The bus takes a time before the last answer as no gap, as Bus::is_connected takes it as connected
    bench.jump(later_ms);
    bench.run_until_ready();
    CHECK_EQUAL(bench.bus.answering_start_count(), 1u);
    CHECK(static_cast<int32_t>(bench.now_ms - bench.bus.answering_start_ms()) <
          static_cast<int32_t>(bench.stove.start_after_answering_start_ms));
    CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  }
}

TEST(the_wait_holds_across_the_millisecond_wrap) {
  SimulatedBench bench(UINT32_MAX - 20000);
  use_the_wait_after_answering_start(bench);
  start(bench, "poll-round-off.txt");
  CHECK(bench.bus.answering_start_ms() > UINT32_MAX - 20000);
  // The stove started answering just before the wrap, the starts are asked for after it
  bench.run(UINT32_MAX - bench.now_ms + 1000);
  CHECK(bench.now_ms < 2000);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the stove just started answering");
  bench.run(bench.stove.start_after_answering_start_ms);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
}

// STALE INPUT REGISTERS
// The firmware code (D002), the alarm (D012), the logic state (D006), the stove state (D009) and the feeder bit
// (D100) are in one block of input registers.

// The write of F000 = 0 to a burning stand-in stove.
static const std::string POWER_OFF_WRITE_HEX = "011000070001020008";

// Leaves the input registers unanswered until their block is stale. The holding registers still answer, so the
// link stays up.
static void let_the_input_registers_go_stale(SimulatedBench &bench) {
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(bench.bus.stale_block_ms + 500);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
}

// The index of the first frame from `first_index` on that starts with these bytes; the number of frames sent
// when there is none.
static size_t first_sent(const SimulatedBench &bench, const std::string &prefix_hex, size_t first_index) {
  for (size_t index = first_index; index < bench.sent.size(); index++) {
    if (to_hex(bench.sent[index]).starts_with(prefix_hex)) {
      return index;
    }
  }
  return bench.sent.size();
}

// While a test holds a command behind a request in flight: how long after that request went out the input
// registers go stale.
constexpr uint32_t STALE_AFTER_REQUEST_MS = 100;

// Leaves the input registers unanswered and makes their block go stale STALE_AFTER_REQUEST_MS from now, at a
// moment a request has just gone out. A command asked for now is taken with every value still read, and waits
// behind that request until the block is stale.
static void let_the_input_registers_go_stale_behind_a_request_in_flight(SimulatedBench &bench) {
  uint32_t input_read_ms = 0;
  for (size_t index = 0; index < bench.sent.size(); index++) {
    if (bench.sent[index][1] == functions::READ_INPUT_REGISTERS) {
      input_read_ms = bench.sent_at_ms[index];
    }
  }
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.answer_delay_ms = SLOW_ANSWER_MS;
  const size_t sent_before = bench.sent.size();
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.sent.size() == sent_before; steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.sent.size(), sent_before + 1);
  bench.bus.stale_block_ms = bench.now_ms - input_read_ms + STALE_AFTER_REQUEST_MS;
  CHECK(bench.stove.has_value(codes::FIRMWARE));
}

// Runs until the input registers are stale.
static void run_until_the_input_registers_are_stale(SimulatedBench &bench) {
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.stove.has_value(codes::FIRMWARE); steps++) {
    bench.step();
  }
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
  CHECK(bench.bus.is_connected(bench.now_ms));
}

TEST(the_board_info_goes_out_while_the_input_registers_are_stale) {
  SimulatedBench bench;
  bench.bus.sends_board_info = true;
  BoardInfo info;
  info.is_wifi_connected = true;
  info.ssid = "Example WiFi";
  info.local_time = 0x6B1DFC22;
  bench.bus.set_board_info(info);
  bench.bus.board_info_interval_ms = 10000;
  start(bench, "poll-round-off.txt");
  let_the_input_registers_go_stale(bench);
  // D002 was read since the link came up: the firmware is known
  CHECK(bench.stove.is_firmware_known_since_link_up());
  const size_t sent_before = bench.sent.size();
  bench.run(bench.bus.board_info_interval_ms);
  CHECK(bench.has_sent(BOARD_INFO_WRITE_PREFIX_HEX, sent_before));
  CHECK(bench.has_sent("01102002", sent_before));
  CHECK(bench.has_sent("0143130a", sent_before));
}

TEST(the_stove_is_turned_off_while_the_input_registers_are_stale) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  let_the_input_registers_go_stale(bench);
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK(bench.bus.is_write_allowed());
  // Its own read of the F000 register, the write, then the read-back
  const size_t read_index = first_sent(bench, POWER_READ_HEX, sent_before);
  const size_t write_index = first_sent(bench, POWER_OFF_WRITE_HEX, read_index);
  const size_t read_back_index = first_sent(bench, POWER_READ_HEX, write_index);
  CHECK(read_index < write_index);
  CHECK(write_index < read_back_index);
  CHECK(read_back_index < bench.sent.size());
  CHECK_EQUAL(power_writes(bench, false, sent_before), 1u);
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_MASK, 0);
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
}

TEST(the_stove_is_turned_off_after_the_input_registers_gave_no_answer_for_longer_than_the_link_timeout) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(bench.bus.connection_timeout_ms + 2000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_MASK, 0);
}

// Sends a clear the stove does not answer: the next request follows a request with no answer.
static void send_a_clear_that_gets_no_answer(SimulatedBench &bench) {
  bench.wire.silent_function = functions::CLEAR_ALARM;
  bench.bus.clear_alarm(bench.now_ms, [](WriteResult) {});
}

TEST(a_stove_stop_after_a_request_with_no_answer_goes_before_the_input_poll) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  const size_t sent_before = bench.sent.size();
  send_a_clear_that_gets_no_answer(bench);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  bench.run(500);
  // The clear, the stop's read, write and read-back, then the poll
  const std::vector<std::string> sent = bench.sent_hex(sent_before);
  CHECK(sent.size() >= 5u);
  CHECK_TEXT(sent[0].substr(0, 4), "0142");
  CHECK_TEXT(sent[1].substr(0, POWER_READ_HEX.size()), POWER_READ_HEX);
  CHECK_TEXT(sent[2].substr(0, POWER_OFF_WRITE_HEX.size()), POWER_OFF_WRITE_HEX);
  CHECK_TEXT(sent[3].substr(0, POWER_READ_HEX.size()), POWER_READ_HEX);
  CHECK_TEXT(sent[4].substr(0, INPUT_POLL_PREFIX_HEX.size()), INPUT_POLL_PREFIX_HEX);
}

TEST(a_setting_after_a_request_with_no_answer_waits_for_the_input_poll) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  const size_t sent_before = bench.sent.size();
  send_a_clear_that_gets_no_answer(bench);
  CHECK_TEXT(send(bench, codes::TARGET_TEMPERATURE, 20.0f), "E001=20 confirmed");
  const std::vector<std::string> sent = bench.sent_hex(sent_before);
  CHECK(sent.size() >= 3u);
  CHECK_TEXT(sent[0].substr(0, 4), "0142");
  CHECK_TEXT(sent[1].substr(0, INPUT_POLL_PREFIX_HEX.size()), INPUT_POLL_PREFIX_HEX);
  CHECK_TEXT(sent[2].substr(0, TARGET_WRITE_PREFIX_HEX.size()), TARGET_WRITE_PREFIX_HEX);
}

TEST(a_stove_stop_taken_just_before_the_input_registers_go_stale_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  let_the_input_registers_go_stale_behind_a_request_in_flight(bench);
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove"));
  run_until_the_input_registers_are_stale(bench);
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  CHECK_EQUAL(bench.results.size(), results_before);
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "F000=0 confirmed");
  CHECK_EQUAL(power_writes(bench, false, sent_before), 1u);
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_MASK, 0);
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
}

TEST(a_motor_run_stop_taken_just_before_the_input_registers_go_stale_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  bench.run(1500);
  let_the_input_registers_go_stale_behind_a_request_in_flight(bench);
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::PELLET_LOADING, 0.0f, bench.now_ms, "switch Pellet loading"));
  run_until_the_input_registers_are_stale(bench);
  CHECK(!bench.has_sent("01430500", sent_before));
  CHECK_EQUAL(bench.results.size(), results_before);
  bench.run(1000);
  CHECK(bench.has_sent("0143050000000000", sent_before));
  CHECK_EQUAL(bench.wire.input[test_support::LOGIC_STATE_REGISTER], test_support::LOGIC_STATE_OFF);
  // The stop is confirmed once a read shows the run ended
  CHECK_EQUAL(bench.results.size(), results_before);
  bench.wire.silent_function = 0;
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "D100=0 confirmed");
}

TEST(a_stove_start_taken_just_before_the_input_registers_go_stale_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  let_the_input_registers_go_stale_behind_a_request_in_flight(bench);
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  // Its checks passed on values read less than stale_block_ms before; it waits at most command_max_age_ms
  CHECK(bench.stove.send_start(bench.now_ms, "switch Stove"));
  run_until_the_input_registers_are_stale(bench);
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  CHECK_EQUAL(bench.results.size(), results_before);
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "F000=1 confirmed");
  CHECK_EQUAL(power_writes(bench, true), 1u);
  // A command asked for now is refused: the block that holds the firmware code is stale
  CHECK(!bench.stove.send_command("E600", 2.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "E600=2 not sent: the stove's state is not read yet");
}

TEST(a_stove_stop_is_not_sent_after_a_link_loss_before_the_firmware_is_read_again) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(bench.stove.is_firmware_known());
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  // The link comes back; the input registers are not read yet
  bench.wire.is_silent = false;
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.stove.has_value(codes::STOVE_POWER); steps++) {
    bench.step();
  }
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  CHECK(!bench.bus.is_write_allowed());
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: the stove's state is not read yet");
  bench.run(1500);
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  CHECK_EQUAL(power_writes(bench, false), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  // Once the firmware code is read again, the stop goes out
  bench.wire.silent_function = 0;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.stove.has_value(codes::FIRMWARE); steps++) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
}

TEST(a_stove_stop_is_not_sent_after_a_link_time_out_during_a_request_before_the_firmware_is_read_again) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  // Two requests earlier: the link times out while a chrono read is out, not an input block's poll
  bench.bus.connection_timeout_ms -= 2 * (bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms);
  bench.silence_the_stove_in_a_poll_round();
  bench.run_until_a_request_is_out_at_the_link_timeout();
  CHECK(bench.sent.back()[1] != functions::READ_INPUT_REGISTERS);
  // The answer on its way brings the link back; the input registers are not read after it
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(test_support::LATE_ANSWER_MS - test_support::STEP_MS);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  // A chrono answer, complete frame_gap_ms after its last byte
  bench.run(test_support::STEP_MS + bench.bus.frame_gap_ms);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.is_write_allowed());
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: the stove's state is not read yet");
  bench.run(1500);
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  CHECK_EQUAL(power_writes(bench, false), 0u);
  // Once the firmware code is read again, the stop goes out
  bench.wire.silent_function = 0;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.stove.has_value(codes::FIRMWARE); steps++) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
}

TEST(a_stove_stop_whose_first_read_is_answered_after_the_link_timed_out_ends_once_and_writes_nothing) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  bench.silence_the_stove_in_a_poll_round();
  bench.run_until_a_write_taken_now_is_out_at_the_link_timeout();
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  // Taken with the link up: the firmware code was read since the link came up
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "test"));
  bench.run_until_a_request_is_out_at_the_link_timeout();
  CHECK(bench.has_sent(POWER_READ_HEX, bench.sent.size() - 1));
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(test_support::LATE_ANSWER_MS - test_support::STEP_MS);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.results.size(), results_before);
  // The answer to the read brings the link back
  bench.step();
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(bench.last_result(), "F000=0 not sent: no link to the stove");
  // Nothing is written before the firmware code is read again
  bench.run(1500);
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
  CHECK(!bench.has_sent("0110", sent_before));
  bench.wire.silent_function = 0;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.stove.has_value(codes::FIRMWARE); steps++) {
    bench.step();
  }
  CHECK(!bench.has_sent("0110", sent_before));
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
}

TEST(a_stove_stop_is_not_sent_once_another_firmware_was_read) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(bench.stove.is_firmware_known());
  // D002 now reads 480611_07
  bench.wire.input[0x0003] = 7;
  bench.run(1500);
  CHECK(!bench.bus.is_write_allowed());
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: unknown controller firmware");
  let_the_input_registers_go_stale(bench);
  CHECK(!bench.bus.is_write_allowed());
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: unknown controller firmware");
  bench.run(1500);
  CHECK(!bench.has_sent(POWER_READ_HEX));
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_stove_stop_goes_out_on_an_unknown_firmware_once_the_device_allows_it_also_before_it_was_read) {
  SimulatedBench bench;
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-on.txt");
  bench.wire.load("limits.txt");
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run_until_connected();
  bench.run(1500);
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
}

TEST(a_stove_start_is_not_sent_while_the_input_registers_are_stale) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  let_the_input_registers_go_stale(bench);
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: the stove's state is not read yet");
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: the stove's state is not read yet");
  CHECK(!bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE));
  CHECK_TEXT(bench.last_result(), "D012=0 not sent: the stove's state is not read yet");
  bench.run(1500);
  CHECK(!bench.has_sent(POWER_READ_HEX, sent_before));
  CHECK_EQUAL(power_writes(bench, true), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_motor_run_is_not_started_or_stopped_while_the_input_registers_are_stale) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  let_the_input_registers_go_stale(bench);
  check_no_motor_run_is_started(bench, "not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 not sent: the stove's state is not read yet");
  bench.run(1500);
  CHECK_EQUAL(motor_run_frames(bench), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_setting_is_not_sent_while_the_input_registers_are_stale) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  let_the_input_registers_go_stale(bench);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, "F004", 1.0f), "F004=1 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, codes::MODE, 0.0f), "F001=0 not sent: the stove's state is not read yet");
  CHECK_TEXT(send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 not sent: the stove's state is not read yet");
  CHECK_TEXT(send(bench, "Z312", 120.0f), "Z312=120 not sent: the stove's state is not read yet");
  bench.run(1500);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK(!bench.has_sent("01431305", sent_before));
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

// TIMINGS

TEST(the_timings_of_the_stove_are_the_approved_ones) {
  SimulatedBench bench;
  CHECK_EQUAL(bench.stove.start_rate_limit_ms, 30000u);
  CHECK_EQUAL(bench.stove.confirmation_timeout_ms, 10000u);
  CHECK_EQUAL(bench.stove.motor_run_after_stove_start_ms, 30000u);
  CHECK_EQUAL(bench.stove.feeder_off_before_motor_run_end_ms, 5000u);
  CHECK_EQUAL(bench.stove.start_after_motor_run_start_ms, 10000u);
  CHECK_EQUAL(bench.stove.start_state_max_age_ms, 1500u);
  // The bench turns the wait after the stove started answering off
  Bus bus(bus_profile());
  const Stove stove(bus, code_table());
  CHECK_EQUAL(stove.start_after_answering_start_ms, 35000u);
}

// WORDS

TEST(every_command_result_has_its_own_text) {
  const CommandResult results[] = {
      CommandResult::CONFIRMED,        CommandResult::ALREADY_SET,    CommandResult::NOT_CONFIRMED,
      CommandResult::NOT_KEPT,         CommandResult::REFUSED,        CommandResult::NO_ANSWER,
      CommandResult::NOT_READ_BACK,    CommandResult::NOT_CONNECTED,  CommandResult::READ_ONLY,
      CommandResult::EXPIRED,          CommandResult::BUSY,           CommandResult::RATE_LIMITED,
      CommandResult::JUST_ANSWERING,   CommandResult::UNKNOWN_FIRMWARE, CommandResult::ALARM_PRESENT,
      CommandResult::ALARM_UNKNOWN,    CommandResult::STOVE_NOT_OFF,  CommandResult::OUT_OF_LIMITS,
      CommandResult::LIMITS_UNKNOWN,   CommandResult::INVALID_VALUE,  CommandResult::NOT_WRITABLE,
      CommandResult::STATE_UNKNOWN,    CommandResult::WRITES_BLOCKED, CommandResult::MOTOR_RUN_ON,
      CommandResult::STOVE_TURNED_ON,  CommandResult::LIMITS_CHANGED, CommandResult::TURNED_OFF_BEFORE_SENT,
      CommandResult::NOT_ANSWERING,
  };
  std::vector<std::string> texts;
  for (const CommandResult result : results) {
    const std::string text = command_result_to_string(result);
    CHECK(!text.empty());
    for (const std::string &other : texts) {
      CHECK(text != other);
    }
    texts.push_back(text);
  }
}

TEST(every_write_result_maps_to_a_command_result) {
  CHECK(to_command_result(WriteResult::CONFIRMED) == CommandResult::CONFIRMED);
  CHECK(to_command_result(WriteResult::ALREADY_SET) == CommandResult::ALREADY_SET);
  CHECK(to_command_result(WriteResult::NOT_KEPT) == CommandResult::NOT_KEPT);
  CHECK(to_command_result(WriteResult::REFUSED) == CommandResult::REFUSED);
  CHECK(to_command_result(WriteResult::NO_ANSWER) == CommandResult::NO_ANSWER);
  CHECK(to_command_result(WriteResult::NOT_CONNECTED) == CommandResult::NOT_CONNECTED);
  CHECK(to_command_result(WriteResult::READ_ONLY) == CommandResult::READ_ONLY);
  CHECK(to_command_result(WriteResult::NOT_READ_BACK) == CommandResult::NOT_READ_BACK);
  CHECK(to_command_result(WriteResult::EXPIRED) == CommandResult::EXPIRED);
  CHECK(to_command_result(WriteResult::BUSY) == CommandResult::BUSY);
  CHECK(to_command_result(WriteResult::BLOCKED) == CommandResult::WRITES_BLOCKED);
  CHECK(to_command_result(WriteResult::DROPPED) == CommandResult::TURNED_OFF_BEFORE_SENT);
  CHECK(to_command_result(WriteResult::JUST_ANSWERING) == CommandResult::JUST_ANSWERING);
  CHECK(to_command_result(WriteResult::NOT_ANSWERING) == CommandResult::NOT_ANSWERING);
}

TEST(a_state_reads_as_a_word_and_a_state_outside_the_profile_as_unknown) {
  const StoveProfile &profile = stove_profile();
  CHECK_TEXT(state_to_string(profile.state_off), "off");
  CHECK_TEXT(state_to_string(profile.state_igniting), "igniting");
  CHECK_TEXT(state_to_string(profile.state_on), "on");
  CHECK_TEXT(state_to_string(profile.state_extinguishing), "extinguishing");
  CHECK_TEXT(state_to_string(profile.state_failure), "failure");
  CHECK_TEXT(state_to_string(9), "unknown");
  CHECK_TEXT(state_to_string(0), "unknown");
  CHECK(is_known_state(profile.state_off));
  CHECK(!is_known_state(9));
  CHECK(!is_burning_state(9));
}

TEST(an_alarm_reads_as_words_and_an_unknown_alarm_as_its_number) {
  CHECK_TEXT(alarm_to_string(0), "none");
  CHECK_TEXT(alarm_to_string(5), "Fumes pressure switch");
  CHECK_TEXT(alarm_to_string(7), "Door open");
  CHECK_TEXT(alarm_to_string(13), "Alarm A13");
  for (const int alarm : {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 15, 16, 18}) {
    CHECK(alarm_to_string(alarm).rfind("Alarm A", 0) != 0);
  }
}

TEST(the_stove_burns_while_igniting_on_or_extinguishing) {
  const StoveProfile &profile = stove_profile();
  CHECK(!is_burning_state(profile.state_off));
  CHECK(is_burning_state(profile.state_igniting));
  CHECK(is_burning_state(profile.state_on));
  CHECK(is_burning_state(profile.state_extinguishing));
  CHECK(!is_burning_state(profile.state_failure));
}

TEST(pellet_loading_and_burner_cleaning_are_the_motor_run_codes) {
  CHECK(is_motor_run_code(codes::PELLET_LOADING));
  CHECK(is_motor_run_code(codes::BURNER_CLEANING));
  CHECK(!is_motor_run_code(codes::STOVE_POWER));
}

TEST(the_start_type_commands_are_the_ones_that_can_start_or_relight_the_stove_or_run_a_motor) {
  CHECK(is_start_command(codes::STOVE_POWER, 1.0f));
  CHECK(is_start_command(codes::ALARM, 0.0f));
  CHECK(is_start_command(codes::PELLET_LOADING, 1.0f));
  CHECK(is_start_command(codes::BURNER_CLEANING, 1.0f));
  CHECK(!is_start_command(codes::STOVE_POWER, 0.0f));
  CHECK(!is_start_command(codes::PELLET_LOADING, 0.0f));
  CHECK(!is_start_command(codes::BURNER_CLEANING, 0.0f));
  CHECK(!is_start_command("E600", 1.0f));
  // Room thermostat and eco stop off can relight the stove; on cannot
  CHECK(is_start_command("F003", 0.0f));
  CHECK(is_start_command("F004", 0.0f));
  CHECK(!is_start_command("F003", 1.0f));
  CHECK(!is_start_command("F004", 1.0f));
  // Manual mode can relight the stove after an eco stop; automatic cannot
  CHECK(is_start_command("F001", 0.0f));
  CHECK(!is_start_command("F001", 1.0f));
}

// ON TIME

// Sets the state (D009) the stand-in stove reports.
static void set_stove_state(SimulatedBench &bench, int state) {
  bench.wire.input[STATE_REGISTER] = static_cast<uint16_t>(state);
}

// A value of D009 the profile does not name.
constexpr int STATE_THE_PROFILE_DOES_NOT_NAME = 9;

TEST(the_on_time_is_unknown_before_the_first_run) {
  OnTime on_time;
  CHECK(!on_time.is_running());
  CHECK(std::isnan(on_time.hours(1000)));
}

TEST(the_on_time_counts_while_the_stove_burns) {
  OnTime on_time;
  CHECK(on_time.update(true, 1000));
  CHECK(on_time.is_running());
  CHECK(!on_time.update(true, 2000));
  CHECK_EQUAL(on_time.hours(1000 + 3600), 1.0f);
}

TEST(the_on_time_keeps_its_hours_once_the_stove_is_off) {
  OnTime on_time;
  on_time.update(true, 1000);
  CHECK(on_time.update(false, 1000 + 7200));
  CHECK(!on_time.is_running());
  CHECK(!on_time.update(false, 1000 + 9000));
  CHECK_EQUAL(on_time.hours(999999), 2.0f);
}

TEST(a_new_run_restarts_the_on_time) {
  OnTime on_time;
  on_time.update(true, 1000);
  on_time.update(false, 8200);
  CHECK(on_time.update(true, 10000));
  CHECK_EQUAL(on_time.hours(10000 + 1800), 0.5f);
}

TEST(a_clock_set_back_gives_zero_hours) {
  OnTime on_time;
  on_time.update(true, 5000);
  CHECK_EQUAL(on_time.hours(4000), 0.0f);
}

TEST(the_on_time_records_a_known_state_while_the_stove_answers_and_the_clock_is_set) {
  SimulatedBench bench;
  OnTime on_time;
  // Unread state, no clock: nothing recorded
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  start(bench, "poll-round-on.txt");
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 0));
  CHECK(!on_time.is_running());
  CHECK(update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  CHECK(on_time.is_running());
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 2000));
}

TEST(the_on_time_records_nothing_while_the_stove_does_not_answer_or_its_state_is_not_named) {
  SimulatedBench bench;
  OnTime on_time;
  start(bench, "poll-round-off.txt");
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  set_stove_state(bench, STATE_THE_PROFILE_DOES_NOT_NAME);
  bench.run(1500);
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  set_stove_state(bench, stove_profile().state_on);
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  CHECK(!on_time.is_running());
}

TEST(the_on_time_reads_the_stove_unknown_once_the_link_timed_out_before_a_bus_loop_forgot_its_values) {
  SimulatedBench bench;
  OnTime on_time;
  start(bench, "poll-round-on.txt");
  // No bus loop since the last answer: the state is still held, but the link has timed out
  const uint32_t timed_out_ms = bench.now_ms + bench.bus.connection_timeout_ms;
  CHECK(bench.stove.has_value(codes::STATE));
  CHECK(!bench.bus.is_connected(timed_out_ms));
  CHECK(!update_on_time(on_time, bench.stove, timed_out_ms, 1000));
  CHECK(!on_time.is_running());
  CHECK(update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  CHECK(std::isnan(current_on_time_hours(on_time, bench.stove, timed_out_ms, 1000 + 3600)));
  CHECK_EQUAL(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 3600), 1.0f);
}

// The hub's on time loop period, how late its one held loop comes, and start offsets ESPHome may give it (0 to 499 ms).
constexpr uint32_t ON_TIME_LOOP_INTERVAL_MS = 1000;
constexpr uint32_t ON_TIME_LOOP_HELD_MS = 3000;
constexpr uint32_t ON_TIME_LOOP_START_OFFSETS_MS[] = {0, 10, 250, 490};
// The board's clock at the bench's 0 ms, as a Unix timestamp.
constexpr uint32_t BENCH_CLOCK_START = 1700000000;

// The hub's on time loop on a bench at the board's periods: a bus loop every BOARD_BUS_LOOP_INTERVAL_MS and
// update_on_time every ON_TIME_LOOP_INTERVAL_MS, the first `start_offset_ms` after the start.
struct OnTimeLoopBench {
  SimulatedBench bench;
  OnTime on_time;
  uint32_t start_ms = 0;
  uint32_t next_loop_ms = 0;
  // The first loop due this long after the start or later comes ON_TIME_LOOP_HELD_MS late.
  uint32_t hold_from_ms = UINT32_MAX;
  bool has_held_loop = false;
  // The time of the held loop; 0 before it, or when the clock was not valid then.
  uint32_t held_loop_at = 0;
  // The time of every loop with a valid clock, and of the last one that found the stove burning (0 before one).
  std::vector<uint32_t> loop_times;
  uint32_t last_burning_loop_at = 0;
  int change_count = 0;
  bool is_clock_valid = true;

  explicit OnTimeLoopBench(const char *round, uint32_t start_offset_ms = 0) {
    start(bench, round);
    bench.use_board_loop_timing(BOARD_BUS_LOOP_INTERVAL_MS, false);
    start_ms = bench.now_ms;
    next_loop_ms = bench.now_ms + start_offset_ms;
  }

  uint32_t elapsed_ms() const { return bench.now_ms - start_ms; }
  // The board's clock, in whole seconds as the time component gives it; 0 while it is not valid.
  uint32_t timestamp() const { return is_clock_valid ? BENCH_CLOCK_START + bench.now_ms / 1000 : 0; }

  // True while the stove answers and its state reads `state`, read from the stove itself.
  bool reads_state(int state) const {
    return bench.stove.has_value_if_connected(codes::STATE, bench.now_ms) &&
           static_cast<int>(bench.stove.get_number(codes::STATE)) == state;
  }

  // True while the stove answers and its state reads burning, read from the stove itself.
  bool reads_burning() const {
    return bench.stove.has_value_if_connected(codes::STATE, bench.now_ms) &&
           is_burning_state(static_cast<int>(bench.stove.get_number(codes::STATE)));
  }

  // One bus loop, then the on time loop when it is due.
  void step() {
    bench.step();
    if (bench.now_ms < next_loop_ms) {
      return;
    }
    const bool is_held_loop = !has_held_loop && elapsed_ms() >= hold_from_ms;
    if (is_held_loop && bench.now_ms < next_loop_ms + ON_TIME_LOOP_HELD_MS) {
      return;
    }
    if (is_held_loop) {
      has_held_loop = true;
      held_loop_at = timestamp();
    }
    change_count += update_on_time(on_time, bench.stove, bench.now_ms, timestamp()) ? 1 : 0;
    if (is_clock_valid) {
      loop_times.push_back(timestamp());
    }
    if (is_clock_valid && reads_burning()) {
      last_burning_loop_at = timestamp();
    }
    next_loop_ms = bench.now_ms + ON_TIME_LOOP_INTERVAL_MS;
  }

  // The current on time at the bench's time (what a refresh shows while the link is up).
  float current_hours() const { return current_on_time_hours(on_time, bench.stove, bench.now_ms, timestamp()); }

  // The hours from `on_time.started_at` to `end`.
  float hours_to(uint32_t end) const { return static_cast<float>(end - on_time.started_at) / SECONDS_PER_HOUR; }

  void run_until(uint32_t elapsed_end_ms) {
    while (elapsed_ms() < elapsed_end_ms) {
      step();
    }
  }

  // Runs until one more loop with a valid clock ran.
  void run_to_the_next_loop() {
    const size_t loops_before = loop_times.size();
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && loop_times.size() == loops_before; steps++) {
      step();
    }
    CHECK(loop_times.size() > loops_before);
  }

  // The latest end a gap that began at `gap_at` allows: the readings block goes stale, then one loop.
  uint32_t latest_end_after(uint32_t gap_at) const {
    return gap_at + (bench.bus.stale_block_ms + ON_TIME_LOOP_INTERVAL_MS) / 1000 + 1;
  }
};

TEST(the_on_time_at_the_hub_loop_period_records_each_change_once_also_after_a_held_loop) {
  OnTimeLoopBench loop_bench("poll-round-off.txt");
  // The stove burns from 2 s; the loop due 1.5 s after the start or later comes ON_TIME_LOOP_HELD_MS late
  loop_bench.hold_from_ms = 1500;
  loop_bench.run_until(2000);
  set_stove_state(loop_bench.bench, stove_profile().state_on);
  loop_bench.run_until(10000);
  CHECK_EQUAL(loop_bench.change_count, 1);
  CHECK(loop_bench.on_time.is_running());
  // The held loop is the first to see the stove burn: the run starts at its time
  CHECK_EQUAL(loop_bench.on_time.started_at, loop_bench.held_loop_at);
}

TEST(the_on_time_starts_at_the_first_loop_that_reads_the_stove_igniting_also_after_a_held_loop) {
  for (const uint32_t offset_ms : ON_TIME_LOOP_START_OFFSETS_MS) {
    OnTimeLoopBench loop_bench("poll-round-off.txt", offset_ms);
    // Igniting from 2 s; the loop due 1.5 s after the start or later comes ON_TIME_LOOP_HELD_MS late
    loop_bench.hold_from_ms = 1500;
    loop_bench.run_until(2000);
    set_stove_state(loop_bench.bench, stove_profile().state_igniting);
    loop_bench.run_until(10000);
    CHECK(loop_bench.reads_state(stove_profile().state_igniting));
    CHECK_EQUAL(loop_bench.change_count, 1);
    CHECK(loop_bench.on_time.is_running());
    // The held loop is the first to read the stove igniting: the run starts at its time
    CHECK_EQUAL(loop_bench.on_time.started_at, loop_bench.held_loop_at);
    CHECK_EQUAL(loop_bench.current_hours(), loop_bench.hours_to(loop_bench.timestamp()));
  }
}

TEST(the_on_time_ends_at_the_last_burning_read_after_a_lost_link) {
  for (const uint32_t offset_ms : ON_TIME_LOOP_START_OFFSETS_MS) {
    OnTimeLoopBench loop_bench("poll-round-on.txt", offset_ms);
    // Burns, silent from 5 s, off from 6 s, answers again at 60 s
    loop_bench.run_until(5000);
    const uint32_t silent_at = loop_bench.timestamp();
    loop_bench.bench.wire.is_silent = true;
    loop_bench.run_until(6000);
    set_stove_state(loop_bench.bench, stove_profile().state_off);
    loop_bench.run_until(60000);
    CHECK(!loop_bench.bench.bus.is_connected(loop_bench.bench.now_ms));
    const uint32_t answers_at = loop_bench.timestamp();
    loop_bench.bench.wire.is_silent = false;
    loop_bench.run_until(75000);
    CHECK(loop_bench.bench.bus.is_connected(loop_bench.bench.now_ms));
    CHECK_EQUAL(loop_bench.change_count, 2);
    CHECK(!loop_bench.on_time.is_running());
    CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.last_burning_loop_at);
    CHECK(loop_bench.on_time.ended_at <= loop_bench.latest_end_after(silent_at));
    CHECK(loop_bench.on_time.ended_at < answers_at);
  }
}

TEST(the_on_time_ends_at_the_last_burning_read_also_after_a_held_loop) {
  for (const uint32_t offset_ms : ON_TIME_LOOP_START_OFFSETS_MS) {
    OnTimeLoopBench loop_bench("poll-round-on.txt", offset_ms);
    loop_bench.hold_from_ms = 4500;
    loop_bench.run_until(5000);
    set_stove_state(loop_bench.bench, stove_profile().state_off);
    loop_bench.run_until(15000);
    CHECK(loop_bench.held_loop_at != 0);
    CHECK_EQUAL(loop_bench.change_count, 2);
    CHECK(!loop_bench.on_time.is_running());
    // The held loop is the first to read the stove off: the run ends at the loop before it
    CHECK(loop_bench.on_time.ended_at < loop_bench.held_loop_at);
    CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.last_burning_loop_at);
  }
}

TEST(the_on_time_goes_on_while_the_stove_reads_extinguishing_and_ends_at_its_last_extinguishing_read) {
  for (const uint32_t offset_ms : ON_TIME_LOOP_START_OFFSETS_MS) {
    OnTimeLoopBench loop_bench("poll-round-on.txt", offset_ms);
    // Burns, extinguishing from 5 s, off from 12 s; the first loop due after the off comes ON_TIME_LOOP_HELD_MS late
    loop_bench.run_until(5000);
    const uint32_t started_at = loop_bench.on_time.started_at;
    set_stove_state(loop_bench.bench, stove_profile().state_extinguishing);
    uint32_t last_extinguishing_loop_at = 0;
    int reads_past_the_last_extinguishing_loop = 0;
    while (loop_bench.elapsed_ms() < 12000) {
      const size_t loops_before = loop_bench.loop_times.size();
      loop_bench.step();
      const bool is_loop = loop_bench.loop_times.size() > loops_before;
      if (loop_bench.reads_state(stove_profile().state_extinguishing)) {
        if (is_loop) {
          last_extinguishing_loop_at = loop_bench.timestamp();
        }
        // Also between two loops: the hours count to the bench's time
        CHECK(loop_bench.on_time.is_running());
        CHECK_EQUAL(loop_bench.current_hours(), loop_bench.hours_to(loop_bench.timestamp()));
        const bool is_past_the_last_loop =
            last_extinguishing_loop_at != 0 && loop_bench.timestamp() > last_extinguishing_loop_at;
        reads_past_the_last_extinguishing_loop += is_past_the_last_loop ? 1 : 0;
      }
    }
    set_stove_state(loop_bench.bench, stove_profile().state_off);
    loop_bench.hold_from_ms = loop_bench.elapsed_ms();
    loop_bench.run_until(20000);
    CHECK(last_extinguishing_loop_at != 0);
    CHECK(reads_past_the_last_extinguishing_loop > 0);
    CHECK(loop_bench.held_loop_at != 0);
    CHECK_EQUAL(loop_bench.change_count, 2);
    CHECK(!loop_bench.on_time.is_running());
    CHECK_EQUAL(loop_bench.on_time.started_at, started_at);
    CHECK_EQUAL(loop_bench.on_time.ended_at, last_extinguishing_loop_at);
  }
}

TEST(the_on_time_after_a_restart_ends_once_at_the_first_read_with_no_burning_read) {
  OnTimeLoopBench loop_bench("poll-round-off.txt");
  // A run loaded from flash, nothing of it in RAM
  loop_bench.on_time.started_at = BENCH_CLOCK_START - 3600;
  loop_bench.run_until(4500);
  CHECK_EQUAL(loop_bench.loop_times.size(), 5u);
  CHECK_EQUAL(loop_bench.change_count, 1);
  CHECK(!loop_bench.on_time.is_running());
  CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.loop_times.front());
}

TEST(the_on_time_after_a_restart_ends_at_the_first_read_with_no_burning_read_once_the_clock_is_valid) {
  OnTimeLoopBench loop_bench("poll-round-on.txt");
  // A run loaded from flash, nothing of it in RAM; the clock not valid from the start to 10 s, the stove off from 3 s
  loop_bench.on_time.started_at = BENCH_CLOCK_START - 3600;
  loop_bench.is_clock_valid = false;
  loop_bench.run_until(3000);
  set_stove_state(loop_bench.bench, stove_profile().state_off);
  loop_bench.run_until(10000);
  CHECK_EQUAL(loop_bench.change_count, 0);
  CHECK(loop_bench.on_time.is_running());
  loop_bench.is_clock_valid = true;
  loop_bench.run_until(15000);
  CHECK_EQUAL(loop_bench.change_count, 1);
  CHECK(!loop_bench.on_time.is_running());
  CHECK_EQUAL(loop_bench.last_burning_loop_at, 0u);
  CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.loop_times.front());
}

TEST(the_on_time_after_a_restart_ends_at_the_last_burning_read_since_it) {
  OnTimeLoopBench loop_bench("poll-round-on.txt");
  loop_bench.on_time.started_at = BENCH_CLOCK_START - 3600;
  loop_bench.run_until(3000);
  set_stove_state(loop_bench.bench, stove_profile().state_off);
  loop_bench.run_until(8000);
  CHECK_EQUAL(loop_bench.change_count, 1);
  CHECK(!loop_bench.on_time.is_running());
  CHECK(loop_bench.last_burning_loop_at != 0);
  CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.last_burning_loop_at);
  CHECK(loop_bench.on_time.ended_at < loop_bench.loop_times.back());
}

TEST(a_run_read_burning_by_one_loop_only_ends_at_its_start) {
  // Also after a run that ended earlier in the same boot, so an older burning read is known
  for (const bool has_an_earlier_run : {false, true}) {
    OnTimeLoopBench loop_bench(has_an_earlier_run ? "poll-round-on.txt" : "poll-round-off.txt");
    if (has_an_earlier_run) {
      loop_bench.run_until(3000);
      set_stove_state(loop_bench.bench, stove_profile().state_off);
      loop_bench.run_until(8000);
      CHECK(!loop_bench.on_time.is_running());
    }
    const int change_count_before = loop_bench.change_count;
    set_stove_state(loop_bench.bench, stove_profile().state_on);
    for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !loop_bench.reads_burning(); steps++) {
      loop_bench.step();
    }
    CHECK(loop_bench.reads_burning());
    loop_bench.run_to_the_next_loop();
    CHECK(loop_bench.on_time.is_running());
    // Off before the next loop: it comes ON_TIME_LOOP_HELD_MS late, after the off read
    set_stove_state(loop_bench.bench, stove_profile().state_off);
    loop_bench.hold_from_ms = loop_bench.elapsed_ms();
    loop_bench.run_to_the_next_loop();
    CHECK(!loop_bench.on_time.is_running());
    CHECK_EQUAL(loop_bench.change_count, change_count_before + 2);
    CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.on_time.started_at);
  }
}

TEST(the_on_time_ends_at_the_last_burning_read_after_the_readings_block_went_stale) {
  for (const uint32_t offset_ms : ON_TIME_LOOP_START_OFFSETS_MS) {
    OnTimeLoopBench loop_bench("poll-round-on.txt", offset_ms);
    // The input block gets no answer from 5 s to 20 s, the stove off from 6 s; the holding polls keep the link up
    loop_bench.run_until(5000);
    const uint32_t silent_at = loop_bench.timestamp();
    loop_bench.bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
    loop_bench.run_until(6000);
    set_stove_state(loop_bench.bench, stove_profile().state_off);
    bool is_link_always_up = true;
    while (loop_bench.elapsed_ms() < 20000) {
      loop_bench.step();
      is_link_always_up = is_link_always_up && loop_bench.bench.bus.is_connected(loop_bench.bench.now_ms);
    }
    const uint32_t answers_at = loop_bench.timestamp();
    loop_bench.bench.wire.silent_function = 0;
    loop_bench.run_until(30000);
    CHECK(is_link_always_up);
    CHECK_EQUAL(loop_bench.change_count, 2);
    CHECK(!loop_bench.on_time.is_running());
    CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.last_burning_loop_at);
    CHECK(loop_bench.on_time.ended_at <= loop_bench.latest_end_after(silent_at));
    CHECK(loop_bench.on_time.ended_at < answers_at);
  }
}

TEST(the_on_time_ends_at_the_last_burning_read_after_a_state_the_profile_does_not_name) {
  OnTimeLoopBench loop_bench("poll-round-on.txt");
  loop_bench.run_until(5000);
  const uint32_t unnamed_at = loop_bench.timestamp();
  set_stove_state(loop_bench.bench, STATE_THE_PROFILE_DOES_NOT_NAME);
  loop_bench.run_until(20000);
  const uint32_t off_at = loop_bench.timestamp();
  set_stove_state(loop_bench.bench, stove_profile().state_off);
  loop_bench.run_until(25000);
  CHECK_EQUAL(loop_bench.change_count, 2);
  CHECK(!loop_bench.on_time.is_running());
  CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.last_burning_loop_at);
  CHECK(loop_bench.on_time.ended_at <= unnamed_at + POLL_ROUND_WAIT_MS / 1000 + 1);
  CHECK(loop_bench.on_time.ended_at < off_at);
}

TEST(the_on_time_goes_on_through_a_state_the_profile_does_not_name) {
  OnTimeLoopBench loop_bench("poll-round-on.txt");
  // Burns, a state the profile does not name from 5 s to 15 s, then burns again
  loop_bench.run_until(5000);
  const uint32_t started_at = loop_bench.on_time.started_at;
  set_stove_state(loop_bench.bench, STATE_THE_PROFILE_DOES_NOT_NAME);
  int unnamed_reads = 0;
  while (loop_bench.elapsed_ms() < 15000) {
    loop_bench.step();
    if (loop_bench.reads_state(STATE_THE_PROFILE_DOES_NOT_NAME)) {
      unnamed_reads++;
      CHECK(std::isnan(loop_bench.current_hours()));
    }
  }
  set_stove_state(loop_bench.bench, stove_profile().state_on);
  loop_bench.run_until(25000);
  CHECK(unnamed_reads > 0);
  CHECK_EQUAL(loop_bench.change_count, 1);
  CHECK(loop_bench.on_time.is_running());
  CHECK_EQUAL(loop_bench.on_time.started_at, started_at);
  CHECK(loop_bench.reads_burning());
  CHECK_EQUAL(loop_bench.current_hours(), loop_bench.hours_to(loop_bench.timestamp()));
}

TEST(the_on_time_ends_at_the_last_burning_read_when_the_stove_reads_failure) {
  for (const uint32_t offset_ms : ON_TIME_LOOP_START_OFFSETS_MS) {
    OnTimeLoopBench loop_bench("poll-round-on.txt", offset_ms);
    // Failure right after the first loop past 5 s; the next loop comes ON_TIME_LOOP_HELD_MS late, so the stove reads
    // failure before the end is recorded
    loop_bench.run_until(5000);
    loop_bench.run_to_the_next_loop();
    set_stove_state(loop_bench.bench, stove_profile().state_failure);
    loop_bench.hold_from_ms = loop_bench.elapsed_ms();
    int reads_past_the_last_burning_read = 0;
    while (loop_bench.elapsed_ms() < 15000) {
      loop_bench.step();
      if (loop_bench.reads_state(stove_profile().state_failure) && loop_bench.on_time.is_running()) {
        CHECK_EQUAL(loop_bench.current_hours(), loop_bench.hours_to(loop_bench.last_burning_loop_at));
        reads_past_the_last_burning_read += loop_bench.timestamp() > loop_bench.last_burning_loop_at ? 1 : 0;
      }
    }
    CHECK(reads_past_the_last_burning_read > 0);
    CHECK(loop_bench.held_loop_at != 0);
    CHECK_EQUAL(loop_bench.change_count, 2);
    CHECK(!loop_bench.on_time.is_running());
    CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.last_burning_loop_at);
    CHECK(loop_bench.on_time.ended_at < loop_bench.held_loop_at);
    CHECK_EQUAL(loop_bench.current_hours(), loop_bench.hours_to(loop_bench.on_time.ended_at));
  }
}

TEST(the_on_time_ends_at_the_last_burning_read_after_the_clock_was_not_valid_then_keeps_its_hours) {
  OnTimeLoopBench loop_bench("poll-round-on.txt");
  // The clock not valid from 5 s to 20 s, the stove off from 6 s
  loop_bench.run_until(5000);
  const uint32_t gap_at = loop_bench.timestamp();
  loop_bench.is_clock_valid = false;
  loop_bench.run_until(6000);
  set_stove_state(loop_bench.bench, stove_profile().state_off);
  while (loop_bench.elapsed_ms() < 20000) {
    loop_bench.step();
    CHECK(std::isnan(loop_bench.current_hours()));
  }
  CHECK(loop_bench.on_time.is_running());
  loop_bench.is_clock_valid = true;
  const uint32_t clock_back_at = loop_bench.timestamp();
  loop_bench.run_until(30000);
  CHECK_EQUAL(loop_bench.change_count, 2);
  CHECK(!loop_bench.on_time.is_running());
  CHECK_EQUAL(loop_bench.on_time.ended_at, loop_bench.last_burning_loop_at);
  CHECK(loop_bench.on_time.ended_at <= loop_bench.latest_end_after(gap_at));
  CHECK(loop_bench.on_time.ended_at < clock_back_at);
  // The clock not valid again with the stove burning: the ended run's hours stay and no start is recorded
  const float ended_hours = loop_bench.current_hours();
  const OnTime ended = loop_bench.on_time;
  loop_bench.is_clock_valid = false;
  set_stove_state(loop_bench.bench, stove_profile().state_on);
  int burning_reads_with_no_clock = 0;
  while (loop_bench.elapsed_ms() < 40000) {
    loop_bench.step();
    if (loop_bench.reads_burning()) {
      burning_reads_with_no_clock++;
      CHECK_EQUAL(loop_bench.current_hours(), ended_hours);
    }
  }
  CHECK(burning_reads_with_no_clock > 0);
  CHECK_EQUAL(loop_bench.change_count, 2);
  CHECK(!loop_bench.on_time.is_running());
  CHECK_EQUAL(loop_bench.on_time.started_at, ended.started_at);
  CHECK_EQUAL(loop_bench.on_time.ended_at, ended.ended_at);
}

TEST(the_current_on_time_counts_only_while_the_stove_reads_burning) {
  SimulatedBench bench;
  OnTime on_time;
  start(bench, "poll-round-on.txt");
  CHECK(update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 1000 + 3600));
  CHECK_EQUAL(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 5400), 1.5f);
  set_stove_state(bench, stove_profile().state_off);
  bench.run(POLL_ROUND_WAIT_MS);
  // Read off with the end not recorded yet: the hours to the last burning read, which the end then records
  CHECK(on_time.is_running());
  CHECK_EQUAL(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 7200), 1.0f);
  CHECK(update_on_time(on_time, bench.stove, bench.now_ms, 1000 + 7200));
  CHECK_EQUAL(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 9000), 1.0f);
}

TEST(extinguishing_goes_on_with_a_run_and_starts_none) {
  SimulatedBench bench;
  OnTime on_time;
  start(bench, "poll-round-on.txt");
  CHECK(update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  set_stove_state(bench, stove_profile().state_extinguishing);
  bench.run(POLL_ROUND_WAIT_MS);
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 1000 + 3600));
  CHECK(on_time.is_running());
  CHECK_EQUAL(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 3600), 1.0f);
  // An alarm ends the run; the stove then reads extinguishing after "Clear alarm", with no start
  set_stove_state(bench, stove_profile().state_failure);
  bench.run(POLL_ROUND_WAIT_MS);
  CHECK(update_on_time(on_time, bench.stove, bench.now_ms, 1000 + 3700));
  set_stove_state(bench, stove_profile().state_extinguishing);
  bench.run(POLL_ROUND_WAIT_MS);
  CHECK(!update_on_time(on_time, bench.stove, bench.now_ms, 1000 + 4000));
  CHECK(!on_time.is_running());
  CHECK_EQUAL(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 5400), 1.0f);
  // Igniting and on each start the next run
  for (const int start_state : {stove_profile().state_igniting, stove_profile().state_on}) {
    set_stove_state(bench, stove_profile().state_off);
    bench.run(POLL_ROUND_WAIT_MS);
    update_on_time(on_time, bench.stove, bench.now_ms, 1000 + 7000);
    CHECK(!on_time.is_running());
    set_stove_state(bench, start_state);
    bench.run(POLL_ROUND_WAIT_MS);
    CHECK(update_on_time(on_time, bench.stove, bench.now_ms, 1000 + 7200));
    CHECK_EQUAL(on_time.started_at, 1000u + 7200u);
  }

  // With no run recorded at all: extinguishing starts none
  SimulatedBench fresh_bench;
  OnTime none;
  start(fresh_bench, "poll-round-off.txt");
  set_stove_state(fresh_bench, stove_profile().state_extinguishing);
  fresh_bench.run(POLL_ROUND_WAIT_MS);
  CHECK(!update_on_time(none, fresh_bench.stove, fresh_bench.now_ms, 1000));
  CHECK(!none.is_running());
  CHECK(std::isnan(current_on_time_hours(none, fresh_bench.stove, fresh_bench.now_ms, 1000 + 3600)));
}

TEST(the_current_on_time_is_unknown_while_a_run_is_recorded_and_no_burning_read_is_known) {
  SimulatedBench bench;
  OnTime on_time;
  start(bench, "poll-round-on.txt");
  CHECK(update_on_time(on_time, bench.stove, bench.now_ms, 1000));
  CHECK_EQUAL(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 3600), 1.0f);
  CHECK(std::isnan(current_on_time_hours(on_time, bench.stove, bench.now_ms, 0)));
  set_stove_state(bench, STATE_THE_PROFILE_DOES_NOT_NAME);
  bench.run(POLL_ROUND_WAIT_MS);
  CHECK(std::isnan(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 3600)));
  set_stove_state(bench, stove_profile().state_on);
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(bench.bus.stale_block_ms + POLL_ROUND_WAIT_MS);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(std::isnan(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 3600)));
  bench.wire.silent_function = 0;
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK(std::isnan(current_on_time_hours(on_time, bench.stove, bench.now_ms, 1000 + 3600)));

  // After a restart: a run loaded from flash, the stove read off before the end is recorded
  SimulatedBench off_bench;
  OnTime loaded;
  start(off_bench, "poll-round-off.txt");
  loaded.started_at = 1000;
  CHECK(std::isnan(current_on_time_hours(loaded, off_bench.stove, off_bench.now_ms, 1000 + 7200)));
  CHECK(update_on_time(loaded, off_bench.stove, off_bench.now_ms, 1000 + 7200));
  CHECK_EQUAL(current_on_time_hours(loaded, off_bench.stove, off_bench.now_ms, 1000 + 9000), 2.0f);
}

// REFRESH

TEST(the_entities_refresh_at_once_after_a_command_result) {
  EntityRefresh refresh = {1000};
  CHECK(refresh.is_due(1, 0, 5000));
  CHECK(!refresh.is_due(1, 0, 5001));
  CHECK(refresh.is_due(1, 1, 5002));
  CHECK(!refresh.is_due(1, 1, 5003));
}

TEST(the_entities_refresh_for_new_values_at_most_once_per_interval) {
  EntityRefresh refresh = {1000};
  CHECK(refresh.is_due(1, 0, 5000));
  CHECK(!refresh.is_due(2, 0, 5999));
  CHECK(refresh.is_due(2, 0, 6000));
  CHECK(!refresh.is_due(2, 0, 9000));
}

// The hub's refresh loop period, the interval it hands EntityRefresh, and how late its one held loop comes.
constexpr uint32_t REFRESH_LOOP_INTERVAL_MS = 20;
constexpr uint32_t REFRESH_INTERVAL_MS = 1000;
constexpr uint32_t REFRESH_LOOP_HELD_MS = 700;
// How often the stand-in values change: every bus round.
constexpr uint32_t DATA_CHANGE_MS = 50;

TEST(the_entities_refresh_at_the_hub_loop_period_also_with_one_loop_held_late) {
  // Each start offset ESPHome may give the loop: below half its period
  for (uint32_t offset_ms = 0; offset_ms < REFRESH_LOOP_INTERVAL_MS / 2; offset_ms += 5) {
    EntityRefresh refresh = {REFRESH_INTERVAL_MS};
    uint32_t now_ms = 5000 + offset_ms;
    uint32_t command_result_count = 0;
    std::vector<uint32_t> refreshed_ms;
    uint32_t held_loop_ms = 0;
    for (int loop_number = 0; loop_number < 300; loop_number++) {
      const bool is_held_loop = loop_number == 100;
      now_ms += REFRESH_LOOP_INTERVAL_MS + (is_held_loop ? REFRESH_LOOP_HELD_MS : 0);
      if (is_held_loop) {
        held_loop_ms = now_ms;
        // A command ended while the loop was held
        command_result_count++;
      }
      if (refresh.is_due(now_ms / DATA_CHANGE_MS, command_result_count, now_ms)) {
        refreshed_ms.push_back(now_ms);
      }
    }
    // The held loop refreshes for the command result it finds
    CHECK(std::find(refreshed_ms.begin(), refreshed_ms.end(), held_loop_ms) != refreshed_ms.end());
    for (size_t index = 1; index < refreshed_ms.size(); index++) {
      const uint32_t gap_ms = refreshed_ms[index] - refreshed_ms[index - 1];
      const bool is_command_refresh = refreshed_ms[index] == held_loop_ms;
      const bool spans_the_hold = refreshed_ms[index - 1] < held_loop_ms && refreshed_ms[index] >= held_loop_ms;
      // New values alone refresh once per interval, at the first loop after it
      CHECK(is_command_refresh || gap_ms >= REFRESH_INTERVAL_MS);
      CHECK(spans_the_hold || gap_ms < REFRESH_INTERVAL_MS + REFRESH_LOOP_INTERVAL_MS);
    }
    CHECK(refreshed_ms.size() >= 5u);
  }
}

TEST(the_current_on_time_never_shows_the_outage_at_link_up_also_after_a_held_loop) {
  for (const uint32_t offset_ms : ON_TIME_LOOP_START_OFFSETS_MS) {
    OnTimeLoopBench loop_bench("poll-round-on.txt", offset_ms);
    // Burns, silent from 5 s, off from 6 s, answers again at 60 s; the loop due then comes ON_TIME_LOOP_HELD_MS late
    loop_bench.run_until(5000);
    loop_bench.bench.wire.is_silent = true;
    loop_bench.run_until(6000);
    set_stove_state(loop_bench.bench, stove_profile().state_off);
    loop_bench.run_until(60000);
    loop_bench.bench.wire.is_silent = false;
    loop_bench.hold_from_ms = loop_bench.elapsed_ms();
    // What a refresh shows: unknown while disconnected, as the sensor
    std::vector<float> shown;
    int known_before_the_end = 0;
    while (loop_bench.elapsed_ms() < 75000) {
      loop_bench.step();
      if (loop_bench.elapsed_ms() % REFRESH_LOOP_INTERVAL_MS != 0) {
        continue;
      }
      const float hours = loop_bench.bench.bus.is_connected(loop_bench.bench.now_ms) ? loop_bench.current_hours() : NAN;
      shown.push_back(hours);
      known_before_the_end += loop_bench.on_time.is_running() && !std::isnan(hours) ? 1 : 0;
    }
    CHECK(loop_bench.held_loop_at != 0);
    CHECK(!loop_bench.on_time.is_running());
    const float ended_hours = loop_bench.on_time.hours(loop_bench.timestamp());
    CHECK(known_before_the_end > 0);
    for (const float hours : shown) {
      CHECK(std::isnan(hours) || hours <= ended_hours);
    }
    CHECK_EQUAL(shown.back(), ended_hours);
  }
}

// TABLES AND VALUES THE STOVE CODE DOES NOT NAME

// The E001 register.
constexpr uint16_t TARGET_REGISTER = 0x0008;

// The writes (function 0x10) and commands (0x42, 0x43) sent from `first_index` on: the frames that act on the stove.
static size_t frames_that_act(const SimulatedBench &bench, size_t first_index) {
  size_t count = 0;
  for (size_t index = first_index; index < bench.sent.size(); index++) {
    const uint8_t function = bench.sent[index][1];
    const bool is_chrono_or_clock_read = function == functions::COMMAND && bench.sent[index][2] == 0x13 &&
                                         (bench.sent[index][3] == 0x02 || bench.sent[index][3] == 0x09);
    const bool acts = function == functions::WRITE_REGISTERS || function == functions::CLEAR_ALARM ||
                      (function == functions::COMMAND && !is_chrono_or_clock_read);
    count += acts ? 1 : 0;
  }
  return count;
}

// Checks that `result` says the code cannot be written; prints `what` was asked when it does not.
static void check_not_writable(const std::string &result, const std::string &what) {
  const bool is_not_writable = result.ends_with(" not sent: the code cannot be written");
  if (!is_not_writable) {
    std::fprintf(stderr, "%s: %s\n", what.c_str(), result.c_str());
  }
  CHECK(is_not_writable);
}

// Checks that no frame sent from `first_index` on acts on the stove, also 1.5 s later, and no command was taken.
static void check_no_command_goes_out(SimulatedBench &bench, size_t first_index) {
  bench.run(1500);
  CHECK_EQUAL(frames_that_act(bench, first_index), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

// Changes the row of `code` in `rows` by `change`.
static void change_row(std::vector<CodeRow> &rows, const char *code, const std::function<void(CodeRow &)> &change) {
  for (CodeRow &row : rows) {
    if (row.code == std::string(code)) {
      change(row);
    }
  }
}

// The table in use with the row of `code` changed by `change`.
static std::vector<CodeRow> rows_with_changed(const char *code, const std::function<void(CodeRow &)> &change) {
  std::vector<CodeRow> rows = copy_of_code_rows();
  change_row(rows, code, change);
  return rows;
}

TEST(a_result_with_no_name_has_no_text_and_a_bus_result_with_no_name_ends_as_no_answer) {
  CHECK_TEXT(command_result_to_string(static_cast<CommandResult>(0xFE)), "");
  CHECK(to_command_result(static_cast<WriteResult>(0xFE)) == CommandResult::NO_ANSWER);
}

TEST(a_code_that_cannot_be_written_is_refused_for_that_before_the_other_checks) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.bus.read_only = true;
  CHECK(!bench.stove.send_command(codes::STATE, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "D009=1 not sent: the code cannot be written");
  bench.bus.read_only = false;
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.stove.send_command(codes::STATE, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "D009=1 not sent: the code cannot be written");
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_table_row_with_a_write_method_the_stove_code_does_not_handle_is_refused) {
  const std::vector<CodeRow> rows =
      rows_with_changed(codes::TARGET_TEMPERATURE, [](CodeRow &row) { row.write = static_cast<WriteMethod>(0xFE); });
  const CodeTable table = code_table_with(rows);
  SimulatedBench bench(0, bus_profile(), table);
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.stove.send_command(codes::TARGET_TEMPERATURE, 22.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "E001=22 not sent: the code cannot be written");
  check_no_command_goes_out(bench, sent_before);
}

// The table in use with the row of `code` kept as one whole unsigned register of scale 1.
static std::vector<CodeRow> rows_with_a_whole_register(const char *code) {
  return rows_with_changed(code, [](CodeRow &row) {
    row.type = ValueType::UNSIGNED;
    row.bit = NO_BIT;
    row.scale = 1;
  });
}

// True when another start-type code is kept in the register of this start-type code's row.
static bool shares_its_register(const CodeRow &start_row) {
  for (const StartCommand &other_command : START_COMMANDS) {
    const CodeRow *other = find_code(code_table(), other_command.code);
    if (other != nullptr && other->code != std::string(start_row.code) && other->location == start_row.location &&
        other->address == start_row.address) {
      return true;
    }
  }
  return false;
}

TEST(a_start_type_code_kept_as_a_whole_register_takes_only_0_or_1) {
  size_t codes_checked = 0;
  for (const StartCommand &start_command : START_COMMANDS) {
    const CodeRow *row = find_code(code_table(), start_command.code);
    CHECK(row != nullptr);
    // The clear and the motor runs are not written as a register; a register of two start-type codes is refused
    if (row->write != WriteMethod::REGISTER || shares_its_register(*row)) {
      continue;
    }
    codes_checked += 1;
    const std::vector<CodeRow> rows = rows_with_a_whole_register(start_command.code);
    const CodeTable table = code_table_with(rows);
    SimulatedBench bench(0, bus_profile(), table);
    CHECK(load_for_start(bench, start_command));
    bench.run_until_ready();
    const size_t sent_before = bench.sent.size();
    const std::string code = start_command.code;
    CHECK_TEXT(send(bench, start_command.code, 0.004f), code + "=0.00 not sent: not a valid value");
    CHECK_TEXT(send(bench, start_command.code, -0.004f), code + "=-0.00 not sent: not a valid value");
    CHECK_TEXT(send(bench, start_command.code, 0.5f), code + "=0.50 not sent: not a valid value");
    CHECK_TEXT(send(bench, start_command.code, NAN), code + "=nan not sent: not a valid value");
    CHECK_TEXT(send(bench, start_command.code, 7.0f), code + "=7 not sent: not a valid value");
    CHECK_TEXT(send(bench, start_command.code, -1.0f), code + "=-1 not sent: not a valid value");
    check_no_command_goes_out(bench, sent_before);
  }
  CHECK(codes_checked > 0);
}

TEST(a_start_type_code_kept_as_a_whole_register_is_not_sent_when_the_stove_starts_or_stops_answering) {
  size_t codes_checked = 0;
  for (const StartCommand &start_command : START_COMMANDS) {
    const CodeRow *row = find_code(code_table(), start_command.code);
    CHECK(row != nullptr);
    // As above; and F000 = 1 goes out only as one bit
    if (row->write != WriteMethod::REGISTER || shares_its_register(*row) ||
        start_command.code == std::string(codes::STOVE_POWER)) {
      continue;
    }
    codes_checked += 1;
    const std::vector<CodeRow> rows = rows_with_a_whole_register(start_command.code);
    const CodeTable table = code_table_with(rows);
    SimulatedBench answering_bench(0, bus_profile(), table);
    check_not_sent_when_the_stove_starts_answering_again(answering_bench, start_command);
    SimulatedBench silent_bench(0, bus_profile(), table);
    check_not_sent_when_the_stove_stops_answering(silent_bench, start_command);
  }
  CHECK(codes_checked > 0);
}

TEST(a_start_type_code_kept_in_a_chrono_program_is_not_sent_when_the_stove_starts_or_stops_answering) {
  // A table that keeps F004 as the Sunday bit of chrono program 0 (Z320), here held on
  const CodeRow sunday_row = *find_code(code_table(), "Z320");
  const std::vector<CodeRow> rows = rows_with_changed(codes::ECO_STOP, [&sunday_row](CodeRow &row) {
    const char *code = row.code;
    row = sunday_row;
    row.code = code;
  });
  const CodeTable table = code_table_with(rows);
  const StartCommand eco_stop_off = {codes::ECO_STOP, 0.0f};
  const StoveSetter turn_sunday_on = [](SimulatedBench &bench) { bench.wire.chrono[0][6] |= 1; };
  SimulatedBench answering_bench(0, bus_profile(), table);
  check_not_sent_when_the_stove_starts_answering_again(answering_bench, eco_stop_off, turn_sunday_on);
  SimulatedBench silent_bench(0, bus_profile(), table);
  check_not_sent_when_the_stove_stops_answering(silent_bench, eco_stop_off, turn_sunday_on);
}

TEST(no_setting_is_held_when_the_stove_starts_answering_again) {
  // A whole register, a chrono program, and the values of start-type codes that are not starts
  for (const char *code : {codes::TARGET_TEMPERATURE, "Z320", codes::MODE, codes::ROOM_THERMOSTAT, codes::ECO_STOP}) {
    SimulatedBench bench;
    CHECK(load_for_start(bench, {codes::STOVE_POWER, 1.0f}));
    // Each setting changes what the stand-in stove holds
    bench.wire.holding[MODE_REGISTER] &= static_cast<uint16_t>(~MODE_MASK);
    bench.wire.holding[ECO_STOP_REGISTER] &= static_cast<uint16_t>(~ECO_STOP_MASK);
    bench.wire.holding[ROOM_THERMOSTAT_REGISTER] &= static_cast<uint16_t>(~ROOM_THERMOSTAT_MASK);
    const bool is_register = code == std::string(codes::TARGET_TEMPERATURE);
    const int value = is_register ? bench.wire.holding[TARGET_REGISTER] + 1 : 1;
    const uint32_t answer_ms = run_to_a_free_line(bench);
    const size_t results_before = bench.results.size();
    CHECK(bench.stove.send_command(code, static_cast<float>(value), bench.now_ms, "test"));
    // The input block's poll goes first, answer_gap_ms after the last answer: its answer starts the answering again
    bench.step(answer_ms + bench.bus.answer_gap_ms - bench.now_ms);
    run_until_result(bench, results_before);
    CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
    CHECK_TEXT(bench.last_result(), std::string(code) + "=" + std::to_string(value) + " confirmed");
  }
}

// A code no table has; it sorts after every code of the table in use.
constexpr const char *ADDED_CODE = "Z999";

TEST(a_pair_with_a_start_type_code_kept_as_a_whole_register_is_not_written) {
  size_t codes_checked = 0;
  for (const StartCommand &start_command : START_COMMANDS) {
    const CodeRow *start_row = find_code(code_table(), start_command.code);
    CHECK(start_row != nullptr);
    // The clear and the motor runs are not written as a register, so no pair can hold them
    if (start_row->write != WriteMethod::REGISTER) {
      continue;
    }
    codes_checked += 1;
    // C002 and E002 are whole registers side by side, with no start-type code in them
    const uint16_t first_address = find_code(code_table(), "C002")->address;
    const uint16_t second_address = find_code(code_table(), "E002")->address;
    for (const bool is_start_code_first : {true, false}) {
      std::vector<CodeRow> rows = rows_with_a_whole_register(start_command.code);
      change_row(rows, start_command.code,
                 [&](CodeRow &row) { row.address = is_start_code_first ? first_address : second_address; });
      rows.push_back({ADDED_CODE, ValueLocation::HOLDING_REGISTER, is_start_code_first ? second_address : first_address,
                      1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::REGISTER});
      const CodeTable table = code_table_with(rows);
      SimulatedBench bench(0, bus_profile(), table);
      CHECK(load_for_start(bench, start_command));
      bench.run_until_ready();
      const size_t sent_before = bench.sent.size();
      const char *first = is_start_code_first ? start_command.code : ADDED_CODE;
      const char *second = is_start_code_first ? ADDED_CODE : start_command.code;
      // Neither row is refused alone, so the refusal is the pair's
      for (const char *code : {first, second}) {
        const CodeRow *row = find_code(table, code);
        CHECK(row != nullptr && !writes_bits_of_another_start_code(table, *row));
      }
      // Two whole registers side by side: only the start-type code refuses the pair
      CHECK(is_whole_register(*find_code(table, first)) && is_whole_register(*find_code(table, second)));
      CHECK(find_code(table, second)->address == find_code(table, first)->address + 1);
      CHECK_TEXT(send_pair(bench, first, second, 1.0f),
                 std::string(first) + "+" + second + "=1 not sent: the code cannot be written");
      check_no_command_goes_out(bench, sent_before);
    }
  }
  CHECK(codes_checked > 0);
}

// A bit that no code uses in the registers of the start-type codes.
constexpr uint8_t FREE_BIT = 14;

// The last of the 16 bits of a register, and the first bit number past them.
constexpr uint8_t LAST_BIT_OF_THE_REGISTER = 15;
constexpr uint8_t FIRST_BIT_PAST_THE_REGISTER = 16;

// The codes of START_COMMANDS the table keeps as one bit written as a register, each with its row.
static std::vector<std::pair<StartCommand, CodeRow>> start_commands_kept_as_a_bit() {
  std::vector<std::pair<StartCommand, CodeRow>> found;
  for (const StartCommand &start_command : START_COMMANDS) {
    const CodeRow *row = find_code(code_table(), start_command.code);
    if (row != nullptr && row->write == WriteMethod::REGISTER && row->type == ValueType::BIT) {
      found.push_back({start_command, *row});
    }
  }
  return found;
}

// The register value that holds the start's value in the start's bit and 0 in every other bit.
static uint16_t register_with_start_value(const StartCommand &start_command, const CodeRow &start_row) {
  return start_command.value != 0.0f ? static_cast<uint16_t>(1u << start_row.bit) : 0;
}

// The start's value itself, for a row that is one bit.
static float start_value(const StartCommand &start_command, const CodeRow &) { return start_command.value; }

// One way the row of another code can change the bit of a start-type code: the code, the change to its row, and
// the value that writes the start's value into that bit.
struct RowOverAStartBit {
  const char *form;
  const char *code;
  std::function<void(CodeRow &row, const CodeRow &start_row)> change;
  std::function<float(const StartCommand &start_command, const CodeRow &start_row)> value;
};

static const RowOverAStartBit ROWS_OVER_A_START_BIT[] = {
    {"a second bit row on the same bit", "F106",
     [](CodeRow &row, const CodeRow &start_row) {
       row.address = start_row.address;
       row.bit = start_row.bit;
     },
     start_value},
    {"a whole register at its address", "E002",
     [](CodeRow &row, const CodeRow &start_row) { row.address = start_row.address; }, register_with_start_value},
    {"two registers, the second at its address", "D004",
     [](CodeRow &row, const CodeRow &start_row) { row.address = static_cast<uint16_t>(start_row.address - 1); },
     register_with_start_value},
    {"two registers counted as one, the second at its address", "D004",
     [](CodeRow &row, const CodeRow &start_row) {
       row.address = static_cast<uint16_t>(start_row.address - 1);
       row.count = 1;
     },
     register_with_start_value},
    {"two registers, the first at its address", "D004",
     [](CodeRow &row, const CodeRow &start_row) { row.address = start_row.address; },
     [](const StartCommand &start_command, const CodeRow &start_row) {
       return static_cast<float>(static_cast<uint32_t>(register_with_start_value(start_command, start_row)) << 16);
     }},
    {"an input register row written as a register", "D008",
     [](CodeRow &row, const CodeRow &start_row) {
       row.address = start_row.address;
       row.write = WriteMethod::REGISTER;
     },
     register_with_start_value},
    {"a bit row with a bit number past the register", "F106",
     [](CodeRow &row, const CodeRow &start_row) {
       row.address = start_row.address;
       row.bit = NO_BIT;
     },
     start_value},
    {"a bit row with the first bit number past the register", "F106",
     [](CodeRow &row, const CodeRow &start_row) {
       row.address = start_row.address;
       row.bit = FIRST_BIT_PAST_THE_REGISTER;
     },
     start_value},
};

// The table in use with the row of `form` over the bit of `start_row`, whose own code is written by `start_write`.
static std::vector<CodeRow> rows_over_a_start_bit(const RowOverAStartBit &form, const CodeRow &start_row,
                                                  WriteMethod start_write) {
  std::vector<CodeRow> rows = rows_with_changed(form.code, [&](CodeRow &row) { form.change(row, start_row); });
  change_row(rows, start_row.code, [&](CodeRow &row) { row.write = start_write; });
  return rows;
}

TEST(a_row_of_another_code_that_changes_the_bit_of_a_start_type_code_is_not_written) {
  size_t cases_checked = 0;
  for (const auto &[start_command, start_row] : start_commands_kept_as_a_bit()) {
    for (const RowOverAStartBit &form : ROWS_OVER_A_START_BIT) {
      for (const WriteMethod start_write : {WriteMethod::REGISTER, WriteMethod::NONE}) {
        const std::vector<CodeRow> rows = rows_over_a_start_bit(form, start_row, start_write);
        const CodeTable table = code_table_with(rows);
        SimulatedBench bench(0, bus_profile(), table);
        // An alarm is present: no start-type command of the code itself goes out
        CHECK(load_for_start(bench, {codes::ALARM, 0.0f}));
        bench.run_until_ready();
        const size_t sent_before = bench.sent.size();
        check_not_writable(send(bench, form.code, form.value(start_command, start_row)),
                           std::string(form.form) + " over " + start_command.code +
                               (start_write == WriteMethod::NONE ? ", itself not written" : ""));
        check_no_command_goes_out(bench, sent_before);
        // This refusal comes before the one of a read-only board
        bench.bus.read_only = true;
        check_not_writable(send(bench, form.code, form.value(start_command, start_row)),
                           std::string(form.form) + " over " + start_command.code + ", read only");
        cases_checked += 1;
      }
    }
  }
  CHECK(cases_checked >= 2 * std::size(ROWS_OVER_A_START_BIT));
}

TEST(a_pair_with_a_row_of_another_code_at_the_register_of_a_start_type_code_is_not_written) {
  size_t cases_checked = 0;
  for (const auto &[start_command, start_row] : start_commands_kept_as_a_bit()) {
    for (const bool is_first_over_the_start : {true, false}) {
      const uint16_t start_address = start_row.address;
      // C002 and E002 are whole registers side by side
      const uint16_t first_address = is_first_over_the_start ? start_address : static_cast<uint16_t>(start_address - 1);
      std::vector<CodeRow> rows = rows_with_changed("C002", [&](CodeRow &row) { row.address = first_address; });
      change_row(rows, "E002", [&](CodeRow &row) { row.address = static_cast<uint16_t>(first_address + 1); });
      const CodeTable table = code_table_with(rows);
      SimulatedBench bench(0, bus_profile(), table);
      CHECK(load_for_start(bench, {codes::ALARM, 0.0f}));
      bench.run_until_ready();
      const size_t sent_before = bench.sent.size();
      check_not_writable(send_pair(bench, "C002", "E002", register_with_start_value(start_command, start_row)),
                         std::string("a pair with its ") + (is_first_over_the_start ? "first" : "second") +
                             " code over " + start_command.code);
      check_no_command_goes_out(bench, sent_before);
      cases_checked += 1;
    }
  }
  CHECK(cases_checked >= 2u);
}

TEST(a_bit_row_on_another_bit_of_the_register_of_a_start_type_code_is_still_written) {
  size_t cases_checked = 0;
  for (const auto &[start_command, start_row] : start_commands_kept_as_a_bit()) {
    const uint16_t start_address = start_row.address;
    const std::vector<CodeRow> rows = rows_with_changed("F106", [&](CodeRow &row) {
      row.address = start_address;
      row.bit = FREE_BIT;
    });
    const CodeTable table = code_table_with(rows);
    SimulatedBench bench(0, bus_profile(), table);
    CHECK(load_for_start(bench, {codes::ALARM, 0.0f}));
    bench.run_until_ready();
    const uint16_t start_mask = static_cast<uint16_t>(1u << start_row.bit);
    const uint16_t start_bit_before = bench.wire.holding[start_address] & start_mask;
    const bool is_free_bit_on = (bench.wire.holding[start_address] >> FREE_BIT & 1u) != 0;
    CHECK_TEXT(send(bench, "F106", is_free_bit_on ? 0.0f : 1.0f),
               std::string("F106=") + (is_free_bit_on ? "0" : "1") + " confirmed");
    CHECK_EQUAL((bench.wire.holding[start_address] >> FREE_BIT & 1u) != 0, !is_free_bit_on);
    CHECK_EQUAL(bench.wire.holding[start_address] & start_mask, start_bit_before);
    cases_checked += 1;
  }
  CHECK(cases_checked > 0);
}

TEST(every_bit_row_of_the_table_beside_a_start_type_code_is_still_written) {
  size_t rows_checked = 0;
  for (const auto &[start_command, start_row] : start_commands_kept_as_a_bit()) {
    for (size_t index = 0; index < code_table().row_count; index++) {
      const CodeRow &row = code_table().rows[index];
      const bool is_beside = row.write == WriteMethod::REGISTER && row.type == ValueType::BIT &&
                             row.address == start_row.address && row.bit != start_row.bit;
      if (!is_beside || is_start_code(row.code)) {
        continue;
      }
      SimulatedBench bench;
      start(bench, "poll-round-off.txt");
      const float other_value = bench.stove.is_on(row.code) ? 0.0f : 1.0f;
      const std::string value_text = other_value != 0.0f ? "=1" : "=0";
      CHECK_TEXT(send(bench, row.code, other_value), std::string(row.code) + value_text + " confirmed");
      rows_checked += 1;
    }
  }
  CHECK(rows_checked > 0);
}

// A code that is not D012, D100 or D104, written with the function of one of them.
struct OtherCodeWithAnOwnFunction {
  const char *code;
  WriteMethod write;
  const char *round;
  float value;
};
const OtherCodeWithAnOwnFunction OTHER_CODES_WITH_AN_OWN_FUNCTION[] = {
    {"D008", WriteMethod::CLEAR_ALARM, "poll-round-alarm.txt", 0.0f},
    {"D031", WriteMethod::PELLET_LOADING, "poll-round-off.txt", 1.0f},
    {"D031", WriteMethod::BURNER_CLEANING, "poll-round-off.txt", 1.0f},
};

TEST(a_code_written_with_the_function_of_the_clear_or_a_motor_run_under_another_code_is_not_written) {
  for (const OtherCodeWithAnOwnFunction &other : OTHER_CODES_WITH_AN_OWN_FUNCTION) {
    const std::vector<CodeRow> rows = rows_with_changed(other.code, [&](CodeRow &row) { row.write = other.write; });
    const CodeTable table = code_table_with(rows);
    SimulatedBench bench(0, bus_profile(), table);
    start_with_the_power_bit_off(bench, other.round);
    const size_t sent_before = bench.sent.size();
    const std::string what = std::string(other.code) + " with method " + std::to_string(static_cast<int>(other.write));
    for (const float value : {other.value, 5.0f}) {
      check_not_writable(send(bench, other.code, value), what);
    }
    check_no_command_goes_out(bench, sent_before);
    // This refusal comes before the one of a read-only board
    bench.bus.read_only = true;
    check_not_writable(send(bench, other.code, other.value), what + ", read only");
  }
}

TEST(the_clear_and_the_motor_runs_written_another_way_than_with_their_function_are_not_written) {
  for (const char *code : {codes::ALARM, codes::PELLET_LOADING, codes::BURNER_CLEANING}) {
    for (const WriteMethod write : {WriteMethod::REGISTER, WriteMethod::CHRONO, WriteMethod::CLEAR_ALARM,
                                    WriteMethod::PELLET_LOADING, WriteMethod::BURNER_CLEANING}) {
      if (find_code(code_table(), code)->write == write) {
        continue;
      }
      const std::vector<CodeRow> rows = rows_with_changed(code, [&](CodeRow &row) { row.write = write; });
      const CodeTable table = code_table_with(rows);
      SimulatedBench bench(0, bus_profile(), table);
      const bool is_clear = code == std::string(codes::ALARM);
      start_with_the_power_bit_off(bench, is_clear ? "poll-round-alarm.txt" : "poll-round-off.txt");
      const size_t sent_before = bench.sent.size();
      const size_t results_before = bench.results.size();
      if (is_clear) {
        CHECK(!bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE));
      } else {
        CHECK(!bench.stove.send_command(code, 1.0f, bench.now_ms, "test"));
      }
      CHECK_EQUAL(bench.results.size(), results_before + 1);
      check_not_writable(bench.last_result(),
                         std::string(code) + " with method " + std::to_string(static_cast<int>(write)));
      check_no_command_goes_out(bench, sent_before);
    }
  }
}

TEST(a_stove_start_goes_out_only_as_one_bit_written_as_a_register_and_a_stop_still_goes_out) {
  const std::vector<CodeRow> rows = rows_with_a_whole_register(codes::STOVE_POWER);
  const CodeTable table = code_table_with(rows);
  SimulatedBench bench(0, bus_profile(), table);
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: the code cannot be written");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the code cannot be written");
  check_no_command_goes_out(bench, sent_before);
  // This refusal comes before the one of a present alarm
  SimulatedBench alarm_bench(0, bus_profile(), table);
  start_with_the_power_bit_off(alarm_bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(alarm_bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the code cannot be written");
  // The stand-in stove burns: the stop is written
  bench.wire.holding[test_support::POWER_REGISTER] = 1;
  bench.run(POLL_ROUND_WAIT_MS);
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[test_support::POWER_REGISTER], 0u);
  // One bit, but of a chrono program
  const std::vector<CodeRow> chrono_rows = rows_with_changed(codes::STOVE_POWER, [](CodeRow &row) {
    row = *find_code(code_table(), "Z320");
    row.code = codes::STOVE_POWER;
  });
  const CodeTable chrono_table = code_table_with(chrono_rows);
  SimulatedBench chrono_bench(0, bus_profile(), chrono_table);
  start_with_the_power_bit_off(chrono_bench, "poll-round-off.txt");
  const size_t chrono_sent_before = chrono_bench.sent.size();
  CHECK_TEXT(send(chrono_bench, codes::STOVE_POWER, 1.0f), "F000=1 not sent: the code cannot be written");
  check_no_command_goes_out(chrono_bench, chrono_sent_before);
}

TEST(a_stove_stop_goes_out_after_a_held_bus_loop_and_past_the_most_waiting_writes_with_f000_in_a_register) {
  // F000 as one bit or as a whole register, and how the stand-in stove holds it on there
  struct PowerRow {
    std::vector<CodeRow> rows;
    StoveSetter turn_on;
  };
  const PowerRow power_rows[] = {
      {rows_with_changed(codes::STOVE_POWER, [](CodeRow &) {}),
       [](SimulatedBench &bench) { bench.wire.holding[POWER_REGISTER] |= POWER_MASK; }},
      {rows_with_a_whole_register(codes::STOVE_POWER),
       [](SimulatedBench &bench) { bench.wire.holding[POWER_REGISTER] = 1; }},
  };
  for (const PowerRow &power_row : power_rows) {
    const CodeTable table = code_table_with(power_row.rows);
    for (const bool is_queue_full : {false, true}) {
      SimulatedBench bench(0, bus_profile(), table);
      bench.wire.load("poll-round-off.txt");
      bench.wire.load("limits.txt");
      turn_power_bit_off(bench);
      power_row.turn_on(bench);
      bench.run_until_ready();
      CHECK(bench.stove.is_on(codes::STOVE_POWER));
      // As many as any other write may fill
      for (size_t index = 0; is_queue_full && index < bench.bus.max_waiting_writes; index++) {
        CHECK(bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {}));
      }
      const size_t results_before = bench.results.size();
      CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "test"));
      // The next bus loop comes after the stop waited longer than any other write may
      bench.step(bench.bus.command_max_age_ms + 1);
      run_until_result(bench, results_before);
      CHECK_EQUAL(bench.results.size(), results_before + 1);
      CHECK_TEXT(bench.last_result(), "F000=0 confirmed");
      CHECK(!bench.stove.is_on(codes::STOVE_POWER));
    }
  }
}

TEST(a_start_type_code_whose_whole_register_holds_another_start_type_code_is_not_written) {
  size_t codes_checked = 0;
  for (const auto &[start_command, start_row] : start_commands_kept_as_a_bit()) {
    if (!shares_its_register(start_row)) {
      continue;
    }
    const std::vector<CodeRow> rows = rows_with_a_whole_register(start_command.code);
    const CodeTable table = code_table_with(rows);
    SimulatedBench bench(0, bus_profile(), table);
    CHECK(load_for_start(bench, start_command));
    bench.run_until_ready();
    const size_t sent_before = bench.sent.size();
    for (const float value : {0.0f, 1.0f, 7.0f}) {
      check_not_writable(send(bench, start_command.code, value), start_command.code);
    }
    check_no_command_goes_out(bench, sent_before);
    codes_checked += 1;
  }
  CHECK(codes_checked > 0);
}

// One way the row of another start-type code can hold the bit of F000: the change to that row.
struct StartCodeOverTheStovePowerBit {
  const char *form;
  std::function<void(CodeRow &row, const CodeRow &power_row)> change;
};

static const StartCodeOverTheStovePowerBit START_CODES_OVER_THE_STOVE_POWER_BIT[] = {
    {"the same bit",
     [](CodeRow &row, const CodeRow &power_row) {
       row.address = power_row.address;
       row.bit = power_row.bit;
     }},
    {"a whole register at its address",
     [](CodeRow &row, const CodeRow &power_row) {
       row.address = power_row.address;
       row.type = ValueType::UNSIGNED;
       row.bit = NO_BIT;
       row.scale = 1;
     }},
};

// A table that keeps another start-type code over the bit of F000: what it holds, its rows and that other code.
struct TableWithAStartCodeOverTheStovePowerBit {
  std::string what;
  std::vector<CodeRow> rows;
  StartCommand other_command;
};

// The table in use with each other start-type code kept as a bit moved over the bit of F000, in each form, that
// code written as a register and read only.
static std::vector<TableWithAStartCodeOverTheStovePowerBit> tables_with_a_start_code_over_the_stove_power_bit() {
  const CodeRow power_row = *find_code(code_table(), codes::STOVE_POWER);
  std::vector<TableWithAStartCodeOverTheStovePowerBit> tables;
  for (const auto &[other_command, other_row] : start_commands_kept_as_a_bit()) {
    if (other_command.code == std::string(codes::STOVE_POWER)) {
      continue;
    }
    for (const StartCodeOverTheStovePowerBit &form : START_CODES_OVER_THE_STOVE_POWER_BIT) {
      for (const WriteMethod other_write : {WriteMethod::REGISTER, WriteMethod::NONE}) {
        const std::string what = std::string(other_command.code) + " as " + form.form + " as F000" +
                                 (other_write == WriteMethod::NONE ? ", itself not written" : "");
        tables.push_back({what,
                          rows_with_changed(other_command.code,
                                            [&](CodeRow &row) {
                                              form.change(row, power_row);
                                              row.write = other_write;
                                            }),
                          other_command});
      }
    }
  }
  return tables;
}

TEST(a_stove_stop_goes_out_as_one_bit_when_another_start_type_code_is_kept_in_that_bit) {
  const CodeRow power_row = *find_code(code_table(), codes::STOVE_POWER);
  const uint16_t power_mask = static_cast<uint16_t>(1u << power_row.bit);
  const auto tables = tables_with_a_start_code_over_the_stove_power_bit();
  CHECK(tables.size() >= 2 * std::size(START_CODES_OVER_THE_STOVE_POWER_BIT));
  for (const TableWithAStartCodeOverTheStovePowerBit &planted : tables) {
    const CodeTable table = code_table_with(planted.rows);
    SimulatedBench bench(0, bus_profile(), table);
    // An alarm is present and the stand-in stove burns, with another bit of the register on
    CHECK(load_for_start(bench, {codes::ALARM, 0.0f}));
    bench.wire.holding[power_row.address] |= static_cast<uint16_t>(power_mask | 1u << FREE_BIT);
    bench.run_until_ready();
    const uint16_t register_before = bench.wire.holding[power_row.address];
    const size_t sent_before = bench.sent.size();
    // The start, and the other code with either value, stay refused
    CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
    check_not_writable(bench.last_result(), planted.what + ", send_start");
    check_not_writable(send(bench, codes::STOVE_POWER, 1.0f), planted.what + ", F000 = 1");
    for (const float value : {0.0f, 1.0f}) {
      check_not_writable(send(bench, planted.other_command.code, value), planted.what + ", the other code");
    }
    check_no_command_goes_out(bench, sent_before);
    // The stop writes its one bit
    const std::string result = send(bench, codes::STOVE_POWER, 0.0f);
    if (result != "F000=0 confirmed") {
      std::fprintf(stderr, "%s: %s\n", planted.what.c_str(), result.c_str());
    }
    CHECK_TEXT(result, "F000=0 confirmed");
    CHECK_EQUAL(frames_that_act(bench, sent_before), 1u);
    CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
    CHECK_EQUAL(bench.wire.holding[power_row.address], static_cast<uint16_t>(register_before & ~power_mask));
  }
}

TEST(a_stove_stop_goes_out_as_one_bit_when_another_start_type_code_is_also_kept_in_the_last_bit_of_its_register) {
  std::vector<CodeRow> rows = copy_of_code_rows();
  for (const char *code : {codes::STOVE_POWER, codes::MODE}) {
    change_row(rows, code, [](CodeRow &row) {
      row.address = POWER_REGISTER;
      row.bit = LAST_BIT_OF_THE_REGISTER;
    });
  }
  const CodeTable table = code_table_with(rows);
  SimulatedBench bench(0, bus_profile(), table);
  bench.wire.load("poll-round-on.txt");
  bench.wire.load("limits.txt");
  const uint16_t last_bit_mask = 1u << LAST_BIT_OF_THE_REGISTER;
  bench.wire.holding[POWER_REGISTER] |= last_bit_mask;
  bench.run_until_ready();
  const uint16_t register_before = bench.wire.holding[POWER_REGISTER];
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  CHECK_EQUAL(frames_that_act(bench, sent_before), 1u);
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER], static_cast<uint16_t>(register_before & ~last_bit_mask));
}

TEST(a_stove_stop_on_a_table_with_another_start_type_code_in_its_bit_passes_the_other_checks_as_on_any_table) {
  const TableWithAStartCodeOverTheStovePowerBit planted = tables_with_a_start_code_over_the_stove_power_bit().front();
  const CodeTable table = code_table_with(planted.rows);
  // Read only
  SimulatedBench read_only_bench(0, bus_profile(), table);
  read_only_bench.bus.read_only = true;
  start(read_only_bench, "poll-round-on.txt");
  CHECK_TEXT(send(read_only_bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: the board is set to read only");
  // No link
  SimulatedBench silent_bench(0, bus_profile(), table);
  silent_bench.wire.is_silent = true;
  silent_bench.run(1000);
  CHECK(!silent_bench.stove.send_command(codes::STOVE_POWER, 0.0f, silent_bench.now_ms, "test"));
  CHECK_TEXT(silent_bench.last_result(), "F000=0 not sent: no link to the stove");
  // The firmware code not read since the link came up
  SimulatedBench unread_bench(0, bus_profile(), table);
  unread_bench.wire.load("poll-round-on.txt");
  unread_bench.wire.load("limits.txt");
  unread_bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  unread_bench.run_until_connected();
  unread_bench.run(1500);
  CHECK_TEXT(send(unread_bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: the stove's state is not read yet");
  // A firmware code the table does not list: D002 reads 480611_07
  SimulatedBench firmware_bench(0, bus_profile(), table);
  firmware_bench.wire.load("poll-round-on.txt");
  firmware_bench.wire.load("limits.txt");
  firmware_bench.wire.input[0x0003] = 7;
  firmware_bench.run_until_ready();
  CHECK_TEXT(send(firmware_bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: unknown controller firmware");
  for (SimulatedBench *bench : {&read_only_bench, &silent_bench, &unread_bench, &firmware_bench}) {
    bench->run(1500);
    CHECK_EQUAL(frames_that_act(*bench, 0), 0u);
    CHECK_EQUAL(bench->stove.commands_taken_count, 0u);
  }
  // Not 0 or 1
  SimulatedBench value_bench(0, bus_profile(), table);
  start(value_bench, "poll-round-on.txt");
  const size_t sent_before = value_bench.sent.size();
  CHECK_TEXT(send(value_bench, codes::STOVE_POWER, 0.5f), "F000=0.50 not sent: the code cannot be written");
  check_no_command_goes_out(value_bench, sent_before);
}

TEST(a_stove_stop_is_not_written_where_its_row_does_not_write_one_bit_of_a_register_shared_with_a_start_type_code) {
  const CodeRow power_row = *find_code(code_table(), codes::STOVE_POWER);
  // What the row of F000 is, on a table that keeps another start-type code as the same bit of its register
  const std::pair<const char *, std::function<void(CodeRow &row)>> power_rows[] = {
      {"read only", [](CodeRow &row) { row.write = WriteMethod::NONE; }},
      {"a whole register",
       [](CodeRow &row) {
         row.type = ValueType::UNSIGNED;
         row.bit = NO_BIT;
         row.scale = 1;
       }},
      {"a whole register whose row also has a bit number",
       [](CodeRow &row) {
         row.type = ValueType::UNSIGNED;
         row.scale = 1;
       }},
      {"a bit number just past the register", [](CodeRow &row) { row.bit = FIRST_BIT_PAST_THE_REGISTER; }},
      {"no bit number", [](CodeRow &row) { row.bit = NO_BIT; }},
  };
  for (const auto &[what, change] : power_rows) {
    std::vector<CodeRow> rows = rows_with_changed(codes::MODE, [&](CodeRow &row) {
      row.address = power_row.address;
      row.bit = power_row.bit;
    });
    change_row(rows, codes::STOVE_POWER, change);
    const CodeTable table = code_table_with(rows);
    SimulatedBench bench(0, bus_profile(), table);
    start(bench, "poll-round-on.txt");
    const size_t sent_before = bench.sent.size();
    for (const float value : {0.0f, 1.0f}) {
      check_not_writable(send(bench, codes::STOVE_POWER, value), std::string("F000 as ") + what);
    }
    check_no_command_goes_out(bench, sent_before);
  }
}

TEST(a_pair_that_names_the_stove_power_code_is_not_written_where_another_start_type_code_is_kept_in_its_bit) {
  const TableWithAStartCodeOverTheStovePowerBit planted = tables_with_a_start_code_over_the_stove_power_bit().front();
  const CodeRow power_row = *find_code(code_table(), codes::STOVE_POWER);
  for (const bool is_power_code_first : {true, false}) {
    std::vector<CodeRow> rows = planted.rows;
    const int other_address = power_row.address + (is_power_code_first ? 1 : -1);
    rows.push_back({ADDED_CODE, ValueLocation::HOLDING_REGISTER, static_cast<uint16_t>(other_address), 1, NO_BIT, 1,
                    ValueType::UNSIGNED, WriteMethod::REGISTER});
    const CodeTable table = code_table_with(rows);
    SimulatedBench bench(0, bus_profile(), table);
    start(bench, "poll-round-on.txt");
    const size_t sent_before = bench.sent.size();
    const char *first = is_power_code_first ? codes::STOVE_POWER : ADDED_CODE;
    const char *second = is_power_code_first ? ADDED_CODE : codes::STOVE_POWER;
    check_not_writable(send_pair(bench, first, second, 0.0f), planted.what + ", a pair");
    // The refusal of the row of F000 comes before the one of a read-only board
    if (is_power_code_first) {
      bench.bus.read_only = true;
      check_not_writable(send_pair(bench, first, second, 0.0f), planted.what + ", a pair, read only");
    }
    check_no_command_goes_out(bench, sent_before);
  }
}

TEST(a_stove_with_no_one_listening_still_counts_its_commands_and_keeps_the_last_result) {
  SimulatedBench bench;
  bench.stove.on_command_taken = nullptr;
  bench.stove.on_command_result = nullptr;
  start(bench, "poll-round-off.txt");
  const uint16_t held = bench.wire.holding[TARGET_REGISTER];
  CHECK(bench.stove.send_command(codes::TARGET_TEMPERATURE, held + 1.0f, bench.now_ms, "test"));
  CHECK_EQUAL(bench.stove.commands_taken_count, 1u);
  bench.run(1000);
  CHECK_EQUAL(bench.stove.command_result_count, 1u);
  CHECK_TEXT(bench.stove.last_command_result, "E001=" + std::to_string(held + 1) + " confirmed");
  CHECK(bench.results.empty());
}

TEST(the_stove_reads_the_table_it_was_given) {
  const std::vector<CodeRow> rows = copy_of_code_rows();
  const CodeTable table = code_table_with(rows);
  SimulatedBench bench(0, bus_profile(), table);
  CHECK(&bench.stove.table() == &table);
  CHECK_TEXT(bench.stove.table().family, code_table().family);
  CHECK_EQUAL(bench.stove.table().row_count, code_table().row_count);
}

TEST(the_firmware_is_not_known_before_its_code_is_read) {
  SimulatedBench bench;
  CHECK(!bench.stove.is_firmware_known());
  start(bench, "poll-round-off.txt");
  CHECK(bench.stove.is_firmware_known());
}

TEST(a_stop_and_a_setting_are_refused_on_a_table_whose_firmware_code_has_no_register) {
  std::vector<CodeRow> rows_without_firmware = copy_of_code_rows();
  std::erase_if(rows_without_firmware, [](const CodeRow &row) { return row.code == std::string(codes::FIRMWARE); });
  const std::vector<CodeRow> rows_with_chrono_firmware = rows_with_changed(codes::FIRMWARE, [](CodeRow &row) {
    row = {codes::FIRMWARE, ValueLocation::CHRONO, 0, 1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::NONE};
  });
  const std::string refusals[] = {STATE_NOT_READ_TEXT, "not sent: unknown controller firmware"};
  const std::vector<CodeRow> *tables[] = {&rows_without_firmware, &rows_with_chrono_firmware};
  for (size_t index = 0; index < 2; index++) {
    const CodeTable table = code_table_with(*tables[index]);
    SimulatedBench bench(0, bus_profile(), table);
    start(bench, "poll-round-on.txt");
    const size_t sent_before = bench.sent.size();
    CHECK(!bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove"));
    CHECK_TEXT(bench.last_result(), "F000=0 " + refusals[index]);
    CHECK(!bench.stove.send_command(codes::TARGET_TEMPERATURE, 22.0f, bench.now_ms, "test"));
    CHECK_TEXT(bench.last_result(), "E001=22 " + refusals[index]);
    check_no_command_goes_out(bench, sent_before);
  }
}

TEST(a_stop_and_a_setting_are_refused_on_a_profile_with_no_input_block) {
  std::vector<RegisterBlock> holding_blocks;
  for (size_t index = 0; index < bus_profile().poll_block_count; index++) {
    if (bus_profile().poll_blocks[index].kind == RegisterKind::HOLDING_REGISTER) {
      holding_blocks.push_back(bus_profile().poll_blocks[index]);
    }
  }
  const BusProfile profile = bus_profile_with(holding_blocks);
  SimulatedBench bench(0, profile);
  start(bench, "poll-round-on.txt");
  CHECK(!bench.has_sent(INPUT_POLL_PREFIX_HEX));
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=0 " + STATE_NOT_READ_TEXT);
  CHECK_TEXT(bench.last_detail(), "unread: D002");
  CHECK(!bench.stove.send_command(codes::TARGET_TEMPERATURE, 22.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.last_result(), "E001=22 " + STATE_NOT_READ_TEXT);
  check_no_command_goes_out(bench, sent_before);
}

TEST(a_start_is_refused_on_a_table_whose_stove_state_is_a_chrono_row) {
  const std::vector<CodeRow> rows = rows_with_changed(codes::STATE, [](CodeRow &row) {
    row = {codes::STATE, ValueLocation::CHRONO, 0, 1, NO_BIT, 1, ValueType::UNSIGNED, WriteMethod::NONE};
  });
  const CodeTable table = code_table_with(rows);
  SimulatedBench bench(0, bus_profile(), table);
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  CHECK(bench.stove.has_value(codes::STATE));
  CHECK(!bench.stove.send_start(bench.now_ms, "switch Stove"));
  CHECK_TEXT(bench.last_result(), "F000=1 " + STATE_NOT_READ_TEXT);
  CHECK_TEXT(bench.last_detail(), "unread: D009");
  bench.run(300);
  CHECK_EQUAL(power_writes(bench, true), 0u);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
}

TEST(a_motor_run_on_a_table_with_a_numeric_burner_cleaning_code_refuses_a_value_other_than_0_or_1) {
  const std::vector<CodeRow> rows = rows_with_changed(codes::BURNER_CLEANING, [](CodeRow &row) {
    row.type = ValueType::UNSIGNED;
    row.bit = NO_BIT;
    row.scale = 1;
  });
  const CodeTable table = code_table_with(rows);
  SimulatedBench bench(0, bus_profile(), table);
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.stove.send_command(codes::BURNER_CLEANING, 7.0f, bench.now_ms, "switch Burner cleaning"));
  CHECK_TEXT(bench.last_result(), "D104=7 not sent: not a valid value");
  check_no_command_goes_out(bench, sent_before);
}

// PAIRS OF SETTINGS

// The pellet recipe while starting and stopping, and while running: two adjacent holding registers.
constexpr const char *PELLET_RECIPE_START = "E617";
constexpr const char *PELLET_RECIPE_RUN = "E618";

TEST(a_pair_with_a_code_that_cannot_be_written_or_two_registers_apart_is_refused) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send_pair(bench, PELLET_RECIPE_START, codes::STATE, 3.0f),
             "E617+D009=3 not sent: the code cannot be written");
  CHECK_TEXT(send_pair(bench, codes::TARGET_TEMPERATURE, codes::POWER_LEVEL, 3.0f),
             "E001+E600=3 not sent: the code cannot be written");
  CHECK_TEXT(send_pair(bench, codes::TARGET_TEMPERATURE, codes::STOVE_POWER, 1.0f),
             "E001+F000=1 not sent: the code cannot be written");
  check_no_command_goes_out(bench, sent_before);
}

TEST(a_pair_whose_first_row_is_not_one_whole_holding_register_is_refused) {
  const std::vector<CodeRow> rows_in_input_registers = rows_with_changed(
      PELLET_RECIPE_START, [](CodeRow &row) { row.location = ValueLocation::INPUT_REGISTER; });
  const std::vector<CodeRow> rows_of_two_registers =
      rows_with_changed(PELLET_RECIPE_START, [](CodeRow &row) { row.count = 2; });
  for (const std::vector<CodeRow> *rows : {&rows_in_input_registers, &rows_of_two_registers}) {
    const CodeTable table = code_table_with(*rows);
    SimulatedBench bench(0, bus_profile(), table);
    start(bench, "poll-round-off.txt");
    const size_t sent_before = bench.sent.size();
    CHECK_TEXT(send_pair(bench, PELLET_RECIPE_START, PELLET_RECIPE_RUN, 3.0f),
               "E617+E618=3 not sent: the code cannot be written");
    check_no_command_goes_out(bench, sent_before);
  }
}

// SETTINGS AND THE REGISTER IMAGE

TEST(a_setting_asked_back_to_the_held_value_while_a_write_to_it_is_on_the_wire_is_written) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const uint16_t held = bench.wire.holding[TARGET_REGISTER];
  bench.answer_delay_ms = SLOW_ANSWER_MS;
  const size_t sent_before = bench.sent.size();
  CHECK(bench.stove.send_command(codes::TARGET_TEMPERATURE, held + 1.0f, bench.now_ms, "test"));
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent(TARGET_WRITE_PREFIX_HEX, sent_before);
       steps++) {
    bench.step();
  }
  CHECK(bench.results.empty());
  CHECK(bench.stove.send_command(codes::TARGET_TEMPERATURE, held, bench.now_ms, "test"));
  run_until_result(bench, 0);
  run_until_result(bench, 1);
  bench.run(2000);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E001=" + std::to_string(held + 1) + " confirmed");
  CHECK_TEXT(bench.result(1), "E001=" + std::to_string(held) + " confirmed");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 2u);
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], held);
}

TEST(a_setting_is_written_while_its_holding_block_is_stale) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const uint16_t held = bench.wire.holding[TARGET_REGISTER];
  // Without 0x0009 the stand-in answers the block of E001 with an exception; the read-back of E001 alone is answered
  bench.wire.holding.erase(0x0009);
  bench.run(bench.bus.stale_block_ms + POLL_ROUND_WAIT_MS);
  CHECK(!bench.stove.has_value(codes::TARGET_TEMPERATURE));
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::TARGET_TEMPERATURE, held), "E001=" + std::to_string(held) + " confirmed");
  CHECK(bench.has_sent(TARGET_WRITE_PREFIX_HEX, sent_before));
}

// CHRONO

// The days byte of program 0 is bit 0 Sunday to bit 6 Saturday: Z320 to Z326.
constexpr const char *CHRONO_SUNDAY = "Z320";
constexpr const char *CHRONO_TUESDAY = "Z322";
constexpr const char *CHRONO_ROOM_TEMPERATURE = "Z313";
constexpr const char *CHRONO_START = "Z311";

// The program 0 write frame with this days byte, as hex, from the recorded program 0 (00:00 to 00:15, 18 °C, 60 °C,
// power level 1).
static std::string chrono_program_0_write_hex(const char *days_hex) {
  return std::string("01431305000001123c01") + days_hex;
}

TEST(a_chrono_day_bit_on_sets_only_its_bit_and_off_clears_only_it) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, CHRONO_SUNDAY, 1.0f), "Z320=1 confirmed");
  CHECK(bench.has_sent(chrono_program_0_write_hex("01"), sent_before));
  sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, CHRONO_TUESDAY, 1.0f), "Z322=1 confirmed");
  CHECK(bench.has_sent(chrono_program_0_write_hex("05"), sent_before));
  sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, CHRONO_SUNDAY, 0.0f), "Z320=0 confirmed");
  CHECK(bench.has_sent(chrono_program_0_write_hex("04"), sent_before));
  CHECK_EQUAL(bench.stove.get_number(CHRONO_TUESDAY), 1.0f);
  CHECK_EQUAL(bench.stove.get_number(CHRONO_SUNDAY), 0.0f);
}

TEST(a_chrono_value_between_two_steps_is_refused) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, CHRONO_ROOM_TEMPERATURE, 21.5f), "Z313=21.50 not sent: not a valid value");
  bench.run(1000);
  CHECK_EQUAL(frames_that_act(bench, sent_before), 0u);
}

TEST(a_chrono_code_reads_nothing_and_is_not_written_before_the_programs_are_read) {
  SimulatedBench bench;
  // The chrono reads go unanswered; the register reads keep the link up
  bench.wire.silent_function = functions::COMMAND;
  start(bench, "poll-round-off.txt");
  CHECK(!bench.stove.has_value(CHRONO_START));
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, CHRONO_START, 60.0f), "Z311=60 not sent: the code cannot be written");
  bench.run(1000);
  CHECK_EQUAL(frames_that_act(bench, sent_before), 0u);
}

TEST(a_chrono_row_of_a_seventh_program_reads_nothing_and_is_not_written) {
  const std::vector<CodeRow> rows =
      rows_with_changed(CHRONO_START, [](CodeRow &row) { row.address = CHRONO_PROGRAM_COUNT; });
  const CodeTable table = code_table_with(rows);
  SimulatedBench bench(0, bus_profile(), table);
  start(bench, "poll-round-off.txt");
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  CHECK(!bench.stove.has_value(CHRONO_START));
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, CHRONO_START, 60.0f), "Z311=60 not sent: the code cannot be written");
  bench.run(1000);
  CHECK_EQUAL(frames_that_act(bench, sent_before), 0u);
}

TEST(a_chrono_row_whose_byte_is_past_the_program_record_reads_nothing_and_is_not_written) {
  struct ChronoWrite {
    const char *code;
    float value;
    const char *result;
  };
  // A number field and a day bit, each at the first byte past the record
  const ChronoWrite writes[] = {
      {CHRONO_ROOM_TEMPERATURE, 21.0f, "Z313=21 not sent: the code cannot be written"},
      {CHRONO_SUNDAY, 1.0f, "Z320=1 not sent: the code cannot be written"},
  };
  for (const ChronoWrite &write : writes) {
    const std::vector<CodeRow> rows =
        rows_with_changed(write.code, [](CodeRow &row) { row.count = CHRONO_RECORD_SIZE; });
    const CodeTable table = code_table_with(rows);
    SimulatedBench bench(0, bus_profile(), table);
    start(bench, "poll-round-off.txt");
    ChronoPrograms programs;
    CHECK(bench.bus.read_chrono_programs(programs));
    CHECK(!bench.stove.has_value(write.code));
    const size_t sent_before = bench.sent.size();
    CHECK_TEXT(send(bench, write.code, write.value), write.result);
    bench.run(1000);
    CHECK_EQUAL(frames_that_act(bench, sent_before), 0u);
  }
}

// A bench on a table where `code` spans one register more than a row may, the stand-in stove holding every
// register but that ninth one, run until the link is up and a poll round is read.
static void start_with_a_row_of_nine_whose_ninth_register_is_unread(const char *code,
                                                                     const std::function<void(SimulatedBench &)> &check) {
  const CodeRow *row = find_code(code_table(), code);
  const uint16_t ninth_register = static_cast<uint16_t>(row->address + ROW_REGISTERS_MAX);
  const std::vector<CodeRow> rows =
      rows_with_changed(code, [](CodeRow &changed) { changed.count = ROW_REGISTERS_MAX + 1; });
  const CodeTable table = code_table_with(rows);
  const std::vector<RegisterBlock> poll_blocks =
      poll_blocks_with_own_block_for_register(register_kind(row->location), ninth_register);
  const BusProfile profile = bus_profile_with(poll_blocks);
  SimulatedBench bench(0, profile, table);
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // A read of a register the stand-in stove does not hold is answered with an exception
  bench.wire.input.erase(ninth_register);
  bench.run_until_connected();
  bench.run(POLL_ROUND_WAIT_MS);
  uint16_t ninth_value = 0;
  CHECK(!bench.bus.read_register(register_kind(row->location), ninth_register, ninth_value));
  check(bench);
}

TEST(a_row_of_more_registers_than_a_row_may_span_reads_its_first_eight_and_not_the_ninth) {
  start_with_a_row_of_nine_whose_ninth_register_is_unread(codes::FIRMWARE, [](SimulatedBench &bench) {
    CHECK(bench.stove.has_value(codes::FIRMWARE));
    CHECK_TEXT(bench.stove.get_string(codes::FIRMWARE), "480611_06");
    CHECK_TEXT(bench.stove.get_firmware_since_link_up(), "480611_06");
    CHECK(bench.stove.is_firmware_known());
  });
}

TEST(a_start_reads_and_ages_only_the_first_eight_registers_of_an_alarm_row_of_nine) {
  start_with_a_row_of_nine_whose_ninth_register_is_unread(codes::ALARM, [](SimulatedBench &bench) {
    CHECK(bench.stove.has_value(codes::ALARM));
    CHECK_EQUAL(bench.stove.get_number(codes::ALARM), 0.0f);
    const size_t sent_before = bench.sent.size();
    CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
    CHECK(bench.has_sent("011000070001020009", sent_before));
  });
}

// THE CLEAR AND ITS CONFIRMATION

TEST(a_clear_whose_alarm_a_read_shows_cleared_before_the_stove_answers_it_is_confirmed_at_its_answer) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  // A holding read goes unanswered: the input block's poll goes before the clear
  bench.wire.silent_function = functions::READ_HOLDING_REGISTERS;
  const size_t sent_before = bench.sent.size();
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent("0103", sent_before); steps++) {
    bench.step();
  }
  CHECK(bench.has_sent("0103", sent_before));
  CHECK(bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE));
  // The stove clears the alarm by itself; no stove loop runs, so only the clear's answer can end it
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.wire.silent_function = 0;
  bench.runs_stove_loop = false;
  run_until_result(bench, 0);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.last_result(), "D012=0 confirmed");
  const size_t clear = first_sent(bench, "01428011", sent_before);
  CHECK(clear < bench.sent.size());
  CHECK(first_sent(bench, INPUT_POLL_PREFIX_HEX, sent_before) < clear);
}

// STATES

TEST(the_known_states_are_the_five_the_profile_names) {
  const StoveProfile &profile = stove_profile();
  for (const int state : {profile.state_off, profile.state_igniting, profile.state_on, profile.state_extinguishing,
                          profile.state_failure}) {
    CHECK(is_known_state(state));
  }
  CHECK(!is_known_state(0));
  CHECK(!is_known_state(6));
}

// IDLE

TEST(the_stove_is_idle_from_the_first_read_of_the_logic_state_with_no_command_and_no_motor_run) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  // From the first request: the limits come before the block that holds D006
  size_t unread_steps = 0;
  size_t mismatched_steps = 0;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX; steps++) {
    bench.step();
    const bool is_logic_state_read = bench.stove.has_value(codes::LOGIC_STATE);
    unread_steps += is_logic_state_read ? 0 : 1;
    mismatched_steps += bench.stove.is_idle() == is_logic_state_read ? 0 : 1;
  }
  CHECK(unread_steps > 0);
  CHECK_EQUAL(mismatched_steps, 0u);
  CHECK(bench.bus.is_ready());
}

TEST(the_stove_is_not_idle_until_the_rate_limit_of_the_last_start_the_bus_took_is_over) {
  SimulatedBench bench;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  turn_eco_stop_and_room_thermostat_on(bench);
  bench.run_until_ready();
  const uint32_t asked_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::ECO_STOP, 0.0f), "F004=0 confirmed");
  CHECK(!bench.stove.is_idle());
  while (!bench.stove.is_idle() && bench.now_ms - asked_ms < 2 * bench.stove.start_rate_limit_ms) {
    bench.step();
  }
  CHECK(bench.stove.is_idle());
  CHECK(bench.now_ms - asked_ms >= bench.stove.start_rate_limit_ms);
  CHECK(bench.now_ms - asked_ms < bench.stove.start_rate_limit_ms + JUST_AFTER_END_MS);
}

TEST(the_stove_is_not_idle_until_the_wait_after_a_stove_start_that_went_out_is_over) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // A wait longer than the rate limit: only the wait holds the stove busy at its end
  bench.stove.motor_run_after_stove_start_ms = 2 * bench.stove.start_rate_limit_ms;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
  const uint32_t start_ended_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 confirmed");
  const uint32_t wait_ms = bench.stove.motor_run_after_stove_start_ms;
  while (!bench.stove.is_idle() && bench.now_ms - start_ended_ms < 2 * wait_ms) {
    bench.step();
  }
  CHECK(bench.stove.is_idle());
  CHECK(bench.now_ms - start_ended_ms >= wait_ms);
  CHECK(bench.now_ms - start_ended_ms < wait_ms + JUST_AFTER_END_MS);
}

TEST(the_stove_is_not_idle_while_a_write_waits) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(bench.stove.is_idle());
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::TARGET_TEMPERATURE, 20.0f, bench.now_ms, "test"));
  CHECK_EQUAL(bench.sent.size(), sent_before);
  CHECK(!bench.stove.is_idle());
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "E001=20 confirmed");
  CHECK(bench.stove.is_idle());
}

TEST(the_stove_is_not_idle_while_a_write_is_on_the_wire) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::TARGET_TEMPERATURE, 20.0f, bench.now_ms, "test"));
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.has_sent(TARGET_WRITE_PREFIX_HEX, sent_before);
       steps++) {
    bench.step();
  }
  CHECK_TEXT(to_hex(bench.sent.back()).substr(0, TARGET_WRITE_PREFIX_HEX.size()), TARGET_WRITE_PREFIX_HEX);
  CHECK(!bench.stove.is_idle());
  // The read-back follows the write
  const size_t sent_with_write = bench.sent.size();
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.sent.size() == sent_with_write; steps++) {
    bench.step();
  }
  CHECK_TEXT(to_hex(bench.sent.back()).substr(0, 12), "010300080001");
  CHECK(!bench.stove.is_idle());
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "E001=20 confirmed");
  CHECK(bench.stove.is_idle());
}

TEST(the_stove_is_not_idle_during_a_bit_write_of_f000) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(bench.stove.is_idle());
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "test"));
  size_t idle_steps = 0;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.results.size() == results_before; steps++) {
    bench.step();
    idle_steps += bench.results.size() == results_before && bench.stove.is_idle() ? 1 : 0;
  }
  CHECK_TEXT(bench.last_result(), "F000=0 confirmed");
  CHECK_EQUAL(idle_steps, 0u);
}

TEST(the_stove_is_not_idle_while_a_clear_waits_for_the_stoves_report) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  // A rate limit shorter than the wait for the report: only that wait holds the stove busy
  bench.stove.start_rate_limit_ms = SHORT_START_RATE_LIMIT_MS;
  const size_t sent_before = bench.sent.size();
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE));
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX &&
                      (!bench.has_sent("01428011", sent_before) || bench.bus.has_unfinished_write());
       steps++) {
    bench.step();
  }
  CHECK(bench.has_sent("01428011", sent_before));
  CHECK(!bench.bus.has_unfinished_write());
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK(!bench.stove.is_idle());
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "D012=0 not confirmed by the stove");
  CHECK(bench.stove.is_idle());
}

TEST(the_stove_is_not_idle_while_a_motor_run_is_on) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK(bench.stove.is_idle());
  show_motor_run(bench, false);
  CHECK(!bench.bus.has_unfinished_write());
  CHECK(!bench.stove.is_idle());
}

TEST(the_stove_is_not_idle_for_10_s_after_a_motor_run_start_went_out) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // A rate limit shorter than the wait: only the wait holds the stove busy at its end
  bench.stove.start_rate_limit_ms = SHORT_START_RATE_LIMIT_MS;
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.stove.get_number(codes::LOGIC_STATE) != stove_profile().motor_run_logic_state);
  const size_t start_index = first_sent(bench, "0143050100000000", sent_before);
  CHECK(start_index < bench.sent.size());
  const uint32_t start_sent_ms = bench.sent_at_ms[start_index];
  CHECK(!bench.bus.has_unfinished_write());
  CHECK(!bench.stove.is_idle());
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !bench.stove.is_idle(); steps++) {
    bench.step();
  }
  CHECK(bench.stove.is_idle());
  CHECK(bench.now_ms - start_sent_ms >= bench.stove.start_after_motor_run_start_ms);
  CHECK(bench.now_ms - start_sent_ms < bench.stove.start_after_motor_run_start_ms + JUST_AFTER_END_MS);
}

// The start-type lookup and the tables of the stove, as the second source file of this program sees them.
namespace second_source_file {
bool is_start_code(const std::string &code);
const void *start_commands();
const void *start_state_codes();
const void *own_function_codes();
const void *limit_codes();
const void *thermostat_limit_codes();
}  // namespace second_source_file

TEST(each_table_of_the_stove_is_one_object_for_the_whole_program) {
  CHECK(second_source_file::is_start_code(codes::STOVE_POWER));
  CHECK(second_source_file::start_commands() == &START_COMMANDS);
  CHECK(second_source_file::start_state_codes() == &START_STATE_CODES);
  CHECK(second_source_file::own_function_codes() == &OWN_FUNCTION_CODES);
  CHECK(second_source_file::limit_codes() == &LIMIT_CODES);
  CHECK(second_source_file::thermostat_limit_codes() == &THERMOSTAT_LIMIT_CODES);
}
