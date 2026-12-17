// Host tests of core/stove/ceza-stove.h: reading a code, and each kind of command with its result, its source
// and the safety rules. The stove is a stand-in from test-support.h, loaded with a recorded round.
#include "test-runner.h"
#include "test-support.h"

#include <cmath>
#include <span>

#include CEZA_TABLE_HEADER
#include "ceza-stove.h"

using namespace ceza_modbus;
using test_support::BOARD_BUS_LOOP_INTERVAL_MS;
using test_support::BOARD_STOVE_LOOP_INTERVAL_MS;
using test_support::POLL_ROUND_WAIT_MS;
using test_support::STOVE_ANSWER_DELAY_MS;
using test_support::to_hex;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// A bench whose stand-in stove holds a recorded round and the recorded limits, read by the master.
static void start(SimulatedBench &bench, const char *round) {
  bench.wire.load(round);
  bench.wire.load("limits.txt");
  bench.run_until_ready();
}

// Sends one value to a pair of settings and runs until its result is in.
static std::string bench_send_pair(SimulatedBench &bench, const char *first_code, const char *second_code,
                                   float value) {
  const size_t results_before = bench.results.size();
  bench.stove.send_command_pair(first_code, second_code, value, bench.now_ms, "test");
  for (int steps = 0; steps < 4000 && bench.results.size() == results_before; steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  return bench.results.back();
}

// Sends a command and runs until its result is in.
static std::string send(SimulatedBench &bench, const char *code, float value) {
  const size_t results_before = bench.results.size();
  bench.stove.send_command(code, value, bench.now_ms, "test");
  for (int steps = 0; steps < 4000 && bench.results.size() == results_before; steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  return bench.results.back();
}

// Presses "Clear alarm and start" and runs until its first result is in.
static std::string clear_alarm_and_start(SimulatedBench &bench) {
  const size_t results_before = bench.results.size();
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  for (int steps = 0; steps < 4000 && bench.results.size() == results_before; steps++) {
    bench.step();
  }
  CHECK(bench.results.size() > results_before);
  return bench.results[results_before];
}

// The F000 register with the stove's power bit (bit 0) cleared, so a start writes it.
constexpr uint16_t POWER_REGISTER = 0x0007;
constexpr uint16_t POWER_BIT = 1;
// The D009 register, an input register, and its value for "extinguishing".
constexpr uint16_t STATE_REGISTER = 0x0013;
constexpr uint16_t STATE_EXTINGUISHING = 4;

// The F000 writes that set the power bit, from the frame with this index on.
static size_t start_writes(const SimulatedBench &bench, size_t first_index = 0) {
  size_t count = 0;
  for (size_t index = first_index; index < bench.sent.size(); index++) {
    const Frame &frame = bench.sent[index];
    const bool is_power_write = frame[1] == functions::WRITE_REGISTERS && frame[2] == 0x00 && frame[3] == 0x07;
    count += is_power_write && (frame[8] & POWER_BIT) != 0 ? 1 : 0;
  }
  return count;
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
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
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
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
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
  CHECK_TEXT(bench.results[0], "F001=1 confirmed");
  CHECK_TEXT(bench.results[1], "F004=1 confirmed");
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
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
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
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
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
  CHECK_TEXT(bench_send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed");
  CHECK(bench.has_sent("0110001d00020400030003", sent_before));
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  CHECK_EQUAL(bench.stove.get_number("E617"), 3.0f);
  CHECK_EQUAL(bench.stove.get_number("E618"), 3.0f);
}

TEST(a_pair_is_already_set_only_when_both_hold_the_value) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(bench_send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed");
  CHECK_TEXT(bench_send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed: already set");
  bench.wire.holding[0x001D] = 0;
  bench.run(1500);
  CHECK_TEXT(bench_send_pair(bench, "E617", "E618", 3.0f), "E617+E618=3 confirmed");
}

TEST(a_pair_outside_the_limits_of_either_setting_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(bench_send_pair(bench, "E617", "E618", 11.0f), "E617+E618=11 not sent: outside the stove's limits");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_pair_of_registers_that_are_not_adjacent_is_not_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(bench_send_pair(bench, "E600", "E618", 1.0f), "E600+E618=1 not sent: the code cannot be written");
}

TEST(a_value_queued_behind_another_write_of_its_register_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  // E600 holds 1: the second command is not "already set" while the first one waits
  bench.stove.send_command("E600", 2.0f, bench.now_ms, "test");
  bench.stove.send_command("E600", 1.0f, bench.now_ms, "test");
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.results[0], "E600=2 confirmed");
  CHECK_TEXT(bench.results[1], "E600=1 confirmed");
  CHECK_EQUAL(bench.stove.get_number("E600"), 1.0f);
}

// SOURCE

TEST(a_command_logs_its_source_when_sent_and_with_its_result) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.stove.send_command("E600", 2.0f, bench.now_ms, "number Power level");
  bench.run(1500);
  CHECK_EQUAL(bench.taken_lines.size(), 1u);
  CHECK_TEXT(bench.taken_lines[0], "E600=2 from number Power level: sent");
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
  // No Stove::loop in this step: the check of the command alone decides, not the loop that ends the limit
  bench.runs_stove_loop = false;
  bench.step();
  CHECK_EQUAL(bench.now_ms - start_taken_ms, bench.stove.start_rate_limit_ms);
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  bench.runs_stove_loop = true;
  run_until_result(bench, results_before);
  CHECK_TEXT(bench.last_result(), "F000=1 confirmed");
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
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_BIT);
  bench.run_until_ready();
  CHECK(!bench.stove.send_start(bench.now_ms, "test"));
  CHECK_TEXT(bench.results.back(), "F000=1 not sent: alarm present, clear it first");
  // The alarm clears at the stove
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(1500);
  bench.stove.send_start(bench.now_ms, "test");
  bench.run(1500);
  CHECK_TEXT(bench.results.back(), "F000=1 confirmed");
}

TEST(a_start_the_master_did_not_take_does_not_count_toward_the_rate_limit) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0430, {1}, bench.now_ms, [](WriteResult) {});
  }
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  CHECK_TEXT(bench.results.back(), "F000=1 not sent: too many commands waiting");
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

// STARTS AND ALARMS

TEST(a_start_is_refused_while_an_alarm_is_present) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.stove.send_start(bench.now_ms, "thermostat");
  bench.run(1500);
  CHECK_TEXT(bench.results.back(), "F000=1 not sent: alarm present, clear it first");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(a_start_is_refused_while_the_alarm_is_unread) {
  SimulatedBench bench;
  // The firmware code is read in the same block as the alarm
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
  bench.stove.send_start(bench.now_ms, "thermostat");
  CHECK_TEXT(bench.results.back(), "F000=1 not sent: the alarm is not read yet");
}

TEST(a_start_with_no_alarm_is_sent) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.stove.send_start(bench.now_ms, "switch Stove");
  bench.run(1500);
  CHECK_TEXT(bench.results.back(), "F000=1 confirmed");
}

TEST(a_clear_is_not_sent_while_the_alarm_is_unread) {
  SimulatedBench bench;
  bench.stove.allow_unknown_firmware = true;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
  bench.stove.send_clear_alarm_and_start(bench.now_ms, "test");
  CHECK_TEXT(bench.results.back(), "D012=0 not sent: the alarm is not read yet");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(clear_alarm_and_start_writes_no_start_when_the_power_bit_stays_on) {
  SimulatedBench bench;
  // The recorded stove keeps F000 on during its alarm
  start(bench, "poll-round-alarm.txt");
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.results[0], "D012=0 confirmed");
  CHECK_TEXT(bench.results[1], "F000=1 confirmed: already set");
  CHECK_TEXT(bench.sources[1], "button Clear alarm and start");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK(!bench.stove.has_alarm());
}

TEST(clear_alarm_and_start_clears_the_alarm_then_writes_the_start) {
  SimulatedBench bench;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_BIT);
  bench.run_until_ready();
  const size_t sent_before = bench.sent.size();
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.results[0], "D012=0 confirmed");
  CHECK_TEXT(bench.results[1], "F000=1 confirmed");
  CHECK(bench.has_sent("0110000700010200", sent_before));
  CHECK_EQUAL(start_writes(bench, sent_before), 1u);
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
}

TEST(clear_alarm_and_start_writes_the_start_after_a_clear_the_stove_reports_late) {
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
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "D012=0 confirmed");
  CHECK_TEXT(bench.result(1), "F000=1 confirmed");
  CHECK_EQUAL(start_writes(bench, sent_before), 1u);
}

TEST(clear_alarm_and_start_pressed_twice_starts_once) {
  SimulatedBench bench;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_BIT);
  bench.run_until_ready();
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 3u);
  CHECK_TEXT(bench.results[0], "D012=0 not sent: repeated too soon");
  CHECK_TEXT(bench.results[1], "D012=0 confirmed");
  CHECK_TEXT(bench.results[2], "F000=1 confirmed");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
  CHECK_EQUAL(start_writes(bench), 1u);
}

TEST(a_stove_command_before_the_clear_is_confirmed_cancels_its_start) {
  SimulatedBench bench;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_BIT);
  bench.run_until_ready();
  bench.wire.keeps_alarm = true;
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(1000);
  CHECK_EQUAL(bench.results.size(), 0u);
  bench.stove.send_command(codes::STOVE_POWER, 0.0f, bench.now_ms, "switch Stove");
  // The stove clears its alarm late, within the confirmation time
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(3000);
  CHECK_EQUAL(bench.results.size(), 3u);
  CHECK_TEXT(bench.results[0], "F000=0 confirmed: already set");
  CHECK_TEXT(bench.results[1], "D012=0 confirmed");
  CHECK_TEXT(bench.results[2], "F000=1 not sent: cancelled by a later stove command");
  CHECK_EQUAL(start_writes(bench), 0u);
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

TEST(a_start_sent_as_a_plain_command_is_refused_while_an_alarm_is_present) {
  SimulatedBench bench;
  bench.wire.load("poll-round-alarm.txt");
  bench.wire.load("limits.txt");
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_BIT);
  bench.run_until_ready();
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
  CHECK_TEXT(bench.results.back(), "F000=1 not sent: the board is set to read only");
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
  CHECK_TEXT(bench.results.back(), "F000=1 not sent: unknown controller firmware");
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
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_BIT);
  bench.wire.is_silent = true;
  bench.run(1000);
  CHECK(!bench.stove.send_start(bench.now_ms, "test"));
  CHECK_TEXT(bench.results.back(), "F000=1 not sent: no link to the stove");
  CHECK_TEXT(clear_alarm(bench), "D012=0 not sent: no link to the stove");
  const size_t results_before = bench.results.size();
  // The link comes back and the stove clears its alarm by itself
  bench.wire.is_silent = false;
  bench.run_until_ready();
  bench.wire.input[test_support::ALARM_REGISTER] = 0;
  bench.run(bench.stove.confirmation_timeout_ms + 2000);
  CHECK_EQUAL(bench.results.size(), results_before);
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  CHECK_EQUAL(start_writes(bench), 0u);
}

TEST(clear_alarm_and_start_with_no_alarm_only_starts) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(1500);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.results[0], "F000=1 confirmed");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(clear_alarm_and_start_does_not_start_when_the_alarm_stays) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  bench.stove.send_clear_alarm(bench.now_ms, CLEAR_ALARM_SOURCE);
  bench.run(bench.stove.confirmation_timeout_ms + 2000);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.results[0], "D012=0 not confirmed by the stove");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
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
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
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
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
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
  // Only the master runs: Stove::loop has not run since the firmware code was read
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

// Runs `run_one` for each late time of `stove_loop_late_ms`, every place the stove loop can fall after a bus
// loop, and both orders.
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

// At the board's periods: for every line-up of the two loops, with the next Stove::loop late by each of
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
  bench.delay_next_stove_loop(200);
  const size_t loops_before = bench.stove_loop_ms.size();
  bench.run(500);
  CHECK(loops_before >= 1);
  CHECK(bench.stove_loop_ms.size() >= loops_before + 2);
  CHECK_EQUAL(bench.stove_loop_ms[loops_before] - bench.stove_loop_ms[loops_before - 1],
              BOARD_STOVE_LOOP_INTERVAL_MS + 200);
  CHECK_EQUAL(bench.stove_loop_ms[loops_before + 1] - bench.stove_loop_ms[loops_before],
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
        while (bench.bus.is_connected(bench.now_ms + BOARD_BUS_LOOP_INTERVAL_MS)) {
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
        CHECK_EQUAL(start_writes(bench), 0u);
      });
}

TEST(the_wait_after_a_motor_run_start_holds_until_10_s_after_its_frame_at_the_board_loop_timings) {
  SimulatedBench bench;
  start_with_the_power_bit_off(bench, "poll-round-off.txt");
  bench.use_board_loop_timing(BOARD_BUS_LOOP_INTERVAL_MS, false);
  bench.run(BOARD_TIMING_FIRST_RUN_MS);
  // The start waits in the queue behind a request the stove answers late; the requests after it are answered
  // at once
  bench.answer_delay_ms = SLOW_ANSWER_MS;
  while (bench.sent_at_ms.back() != bench.now_ms) {
    bench.step();
  }
  bench.answer_delay_ms = 0;
  const uint32_t asked_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  bool is_frame_found = false;
  uint32_t frame_sent_ms = 0;
  for (size_t index = 0; index < bench.sent.size() && !is_frame_found; index++) {
    is_frame_found = to_hex(bench.sent[index]).compare(0, 8, "01430501") == 0;
    frame_sent_ms = bench.sent_at_ms[index];
  }
  CHECK(is_frame_found);
  CHECK(frame_sent_ms - asked_ms > JUST_BEFORE_END_MS);
  const uint32_t wait_end_ms = frame_sent_ms + bench.stove.start_after_motor_run_start_ms;
  while (bench.now_ms + JUST_BEFORE_END_MS < wait_end_ms) {
    bench.step();
  }
  check_no_stove_start_is_sent(bench, "not sent: pellet loading or burner cleaning is on");
  while (bench.now_ms < wait_end_ms + JUST_BEFORE_END_MS) {
    bench.step();
  }
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 1.0f), "F000=1 confirmed");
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
        return bench.has_sent("0142", sent_before) || start_writes(bench, sent_before) != 0;
      });
}

TEST(a_stove_start_taken_before_the_firmware_code_read_another_code_is_not_sent_with_a_late_stove_loop) {
  for_every_board_loop_timing(
      "poll-round-off.txt",
      [](SimulatedBench &bench) { CHECK(bench.stove.send_start(bench.now_ms, "switch Stove")); },
      "F000=1 not sent: controller firmware unread or unknown",
      [](const SimulatedBench &bench, size_t sent_before) { return start_writes(bench, sent_before) != 0; });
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
    if (to_hex(bench.sent[index]).compare(0, prefix_hex.size(), prefix_hex) == 0) {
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
  // The answer to the last read of the input registers arrived one step after its request
  uint32_t input_read_ms = 0;
  for (size_t index = 0; index < bench.sent.size(); index++) {
    if (bench.sent[index][1] == functions::READ_INPUT_REGISTERS) {
      input_read_ms = bench.sent_at_ms[index] + test_support::STEP_MS;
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
  CHECK(bench.has_sent("01102004", sent_before));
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
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_BIT, 0);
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
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_BIT, 0);
}

// The frame of the input block's poll.
static const std::string INPUT_POLL_HEX = "010400000074";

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
  CHECK_TEXT(sent[4].substr(0, INPUT_POLL_HEX.size()), INPUT_POLL_HEX);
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
  CHECK_TEXT(sent[1].substr(0, INPUT_POLL_HEX.size()), INPUT_POLL_HEX);
  CHECK_TEXT(sent[2].substr(0, 8), "01100008");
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
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_BIT, 0);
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
  CHECK_EQUAL(start_writes(bench), 1u);
  // A command asked for now is refused: the firmware code is no longer read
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
  while (!bench.bus.is_connected(bench.now_ms)) {
    bench.step();
  }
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
  CHECK_EQUAL(start_writes(bench), 0u);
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
}

// WORDS

TEST(every_command_result_has_its_own_text) {
  const CommandResult results[] = {
      CommandResult::CONFIRMED,        CommandResult::ALREADY_SET,    CommandResult::NOT_CONFIRMED,
      CommandResult::NOT_KEPT,         CommandResult::REFUSED,        CommandResult::NO_ANSWER,
      CommandResult::NOT_READ_BACK,    CommandResult::NOT_CONNECTED,  CommandResult::READ_ONLY,
      CommandResult::EXPIRED,          CommandResult::BUSY,           CommandResult::RATE_LIMITED,
      CommandResult::UNKNOWN_FIRMWARE, CommandResult::ALARM_PRESENT,  CommandResult::ALARM_UNKNOWN,
      CommandResult::STOVE_NOT_OFF,    CommandResult::OUT_OF_LIMITS,  CommandResult::LIMITS_UNKNOWN,
      CommandResult::INVALID_VALUE,    CommandResult::NOT_WRITABLE,   CommandResult::STATE_UNKNOWN,
      CommandResult::CANCELLED,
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
  CHECK(to_command_result(WriteResult::BLOCKED) == CommandResult::UNKNOWN_FIRMWARE);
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

TEST(recipe_steps_convert_to_percent_with_a_step_for_each_side_of_zero) {
  CHECK_EQUAL(pellet_recipe_to_percent(0.0f), 0.0f);
  CHECK(std::fabs(pellet_recipe_to_percent(-3.0f) - -10.0f) < 0.001f);
  CHECK(std::fabs(pellet_recipe_to_percent(6.0f) - 10.0f) < 0.001f);
  CHECK(std::fabs(combustion_air_offset_to_percent(3.0f) - 10.0f) < 0.001f);
  CHECK(std::fabs(combustion_air_offset_to_percent(-6.0f) - -10.0f) < 0.001f);
  CHECK(std::isnan(pellet_recipe_to_percent(NAN)));
  CHECK(std::isnan(combustion_air_offset_to_percent(NAN)));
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
}

// ON TIME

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

