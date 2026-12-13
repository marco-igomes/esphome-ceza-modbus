// Host tests of core/stove/ceza-stove.h: reading a code, and each kind of command with its result. The stove
// is a stand-in from test-support.h, loaded with a recorded round.
#include "test-runner.h"
#include "test-support.h"

#include <cmath>

#include "ceza-ph2-registers.h"
#include "ceza-stove.h"

using namespace ceza_modbus;
using test_support::to_hex;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// A bench whose stand-in stove holds a recorded round and the recorded limits, read by the master.
static void start(SimulatedBench &bench, const char *round) {
  bench.wire.load(round);
  bench.wire.load("limits.txt");
  bench.run_until_ready();
}

// Sends a command and runs until its result is in.
static std::string send(SimulatedBench &bench, const char *code, float value) {
  const size_t results_before = bench.results.size();
  bench.stove.send_command(code, value, bench.now_ms);
  for (int steps = 0; steps < 4000 && bench.results.size() == results_before; steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  return bench.results.back();
}

// STATUSES

TEST(a_code_reads_nothing_before_the_stove_was_read) {
  SimulatedBench bench;
  CHECK(!bench.stove.has_status("D508"));
  CHECK(std::isnan(bench.stove.get_number("D508")));
  CHECK_TEXT(bench.stove.get_string("D508"), "");
  CHECK(!bench.stove.is_on("F000"));
  CHECK(!bench.stove.has_alarm());
}

TEST(a_code_reads_its_value_once_the_stove_was_read) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(bench.stove.has_status("D508"));
  CHECK_EQUAL(bench.stove.get_number("D508"), 21.0f);
  CHECK_TEXT(bench.stove.get_string("D508"), "21.0");
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), static_cast<float>(states::ON));
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  CHECK_TEXT(bench.stove.get_string("D002"), "480611_06");
  CHECK(std::isnan(bench.stove.get_number("D002")));
}

TEST(a_code_the_table_does_not_hold_reads_nothing) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(!bench.stove.has_status("Q123"));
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
  CHECK_EQUAL(bench.stove.get_number(codes::STATE), static_cast<float>(states::FAILURE));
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
  CHECK_EQUAL(bench.stove.commands_sent_count, 1u);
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
  CHECK_EQUAL(bench.stove.commands_sent_count, 0u);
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
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 refused by the stove");
}

TEST(a_setting_with_no_answer_is_reported_and_not_sent_again) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  bench.wire.is_silent = true;
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 no answer from the stove");
  bench.run(3000);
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
  bench.stove.send_command("F001", 1.0f, bench.now_ms);
  bench.stove.send_command("F004", 1.0f, bench.now_ms);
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

TEST(clear_alarm_sends_nothing_with_no_alarm) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, codes::ALARM, 0.0f), "D012=0 confirmed: already set");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(clear_alarm_is_confirmed_when_the_stove_reports_no_alarm) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(bench, codes::ALARM, 0.0f), "D012=0 confirmed");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
  CHECK(!bench.stove.has_alarm());
}

TEST(clear_alarm_is_not_confirmed_when_the_stove_keeps_the_alarm) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  bench.wire.keeps_alarm = true;
  const uint32_t sent_at_ms = bench.now_ms;
  CHECK_TEXT(send(bench, codes::ALARM, 0.0f), "D012=0 not confirmed by the stove");
  CHECK(bench.now_ms - sent_at_ms >= ACKNOWLEDGE_TIMEOUT_MS);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 1u);
}

TEST(the_alarm_code_takes_no_value_but_zero) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(bench, codes::ALARM, 3.0f), "D012=3 not sent: not a valid value");
}

// MANUAL RUNS

TEST(pellet_loading_starts_with_the_stove_off_and_is_confirmed_by_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.stove.is_manual_run_on(codes::PELLET_LOADING));
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 confirmed");
  CHECK(bench.has_sent("0143050100000000", sent_before));
  CHECK(bench.stove.is_manual_run_on(codes::PELLET_LOADING));
  CHECK(!bench.stove.is_manual_run_on(codes::BURNER_CLEANING));
}

TEST(pellet_loading_stops_and_is_confirmed_by_the_end_of_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  send(bench, codes::PELLET_LOADING, 1.0f);
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 0.0f), "D100=0 confirmed");
  CHECK(bench.has_sent("0143050000000000", sent_before));
  CHECK(!bench.stove.is_manual_run_on(codes::PELLET_LOADING));
}

TEST(burner_cleaning_starts_with_the_stove_off_and_is_confirmed_by_the_run) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  const size_t sent_before = bench.sent.size();
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 confirmed");
  CHECK(bench.has_sent("0143060100000000", sent_before));
  CHECK(bench.stove.is_manual_run_on(codes::BURNER_CLEANING));
  CHECK(!bench.stove.is_manual_run_on(codes::PELLET_LOADING));
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 confirmed");
}

TEST(a_manual_run_is_not_started_while_the_stove_is_not_off) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK_TEXT(send(bench, codes::PELLET_LOADING, 1.0f), "D100=1 not sent: the stove is not off");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: the stove is not off");
  CHECK(!bench.has_sent("01430501"));
  CHECK(!bench.has_sent("01430601"));
}

TEST(a_manual_run_is_not_started_while_the_stove_has_an_alarm) {
  SimulatedBench bench;
  start(bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 1.0f), "D104=1 not sent: the stove is not off");
}

TEST(a_manual_run_stop_is_sent_whatever_the_state) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  bench.stove.send_command(codes::PELLET_LOADING, 0.0f, bench.now_ms);
  bench.run(300);
  CHECK(bench.has_sent("0143050000000000"));
}

TEST(the_motors_of_a_burning_stove_are_not_a_manual_run) {
  SimulatedBench bench;
  start(bench, "poll-round-on.txt");
  CHECK(bench.stove.is_on(codes::PELLET_LOADING));
  CHECK(bench.stove.is_on(codes::BURNER_CLEANING));
  CHECK(!bench.stove.is_manual_run_on(codes::PELLET_LOADING));
  CHECK(!bench.stove.is_manual_run_on(codes::BURNER_CLEANING));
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
  CHECK(!bench.stove.send_command("E600", 2.0f, bench.now_ms));
  CHECK_TEXT(bench.stove.last_command_result, "E600=2 not sent: no link to the stove");
  CHECK(!bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms));
  CHECK(!bench.stove.send_command(codes::ALARM, 0.0f, bench.now_ms));
  CHECK_EQUAL(bench.stove.commands_sent_count, 0u);
}

TEST(a_read_only_board_sends_no_command) {
  SimulatedBench bench;
  bench.bus.read_only = true;
  start(bench, "poll-round-alarm.txt");
  CHECK_TEXT(send(bench, "E600", 2.0f), "E600=2 not sent: the board is set to read only");
  CHECK_TEXT(send(bench, codes::STOVE_POWER, 0.0f), "F000=0 not sent: the board is set to read only");
  CHECK_TEXT(send(bench, codes::ALARM, 0.0f), "D012=0 not sent: the board is set to read only");
  CHECK_TEXT(send(bench, codes::BURNER_CLEANING, 0.0f), "D104=0 not sent: the board is set to read only");
  CHECK_TEXT(send(bench, "Z312", 120.0f), "Z312=120 not sent: the board is set to read only");
  bench.run(2000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  CHECK_EQUAL(bench.stove.commands_sent_count, 0u);
}

TEST(a_value_with_decimals_shows_them_in_its_result) {
  SimulatedBench bench;
  start(bench, "poll-round-off.txt");
  CHECK_TEXT(send(bench, "D508", 20.5f), "D508=20.50 not sent: the code cannot be written");
}

// WORDS

TEST(every_command_result_has_its_own_text) {
  const CommandResult results[] = {
      CommandResult::ACKNOWLEDGED,  CommandResult::ALREADY_SET,   CommandResult::ACKNOWLEDGE_TIMEOUT,
      CommandResult::NOT_KEPT,      CommandResult::REFUSED,       CommandResult::NO_ANSWER,
      CommandResult::NOT_CONNECTED, CommandResult::READ_ONLY,     CommandResult::STOVE_NOT_OFF,
      CommandResult::OUT_OF_LIMITS, CommandResult::LIMITS_UNKNOWN, CommandResult::INVALID_VALUE,
      CommandResult::NOT_WRITABLE,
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
  CHECK(to_command_result(WriteResult::CONFIRMED) == CommandResult::ACKNOWLEDGED);
  CHECK(to_command_result(WriteResult::ALREADY_SET) == CommandResult::ALREADY_SET);
  CHECK(to_command_result(WriteResult::NOT_KEPT) == CommandResult::NOT_KEPT);
  CHECK(to_command_result(WriteResult::REFUSED) == CommandResult::REFUSED);
  CHECK(to_command_result(WriteResult::NO_ANSWER) == CommandResult::NO_ANSWER);
  CHECK(to_command_result(WriteResult::NOT_CONNECTED) == CommandResult::NOT_CONNECTED);
  CHECK(to_command_result(WriteResult::READ_ONLY) == CommandResult::READ_ONLY);
}

TEST(a_state_reads_as_a_word_and_an_unknown_state_as_its_number) {
  CHECK_TEXT(state_to_string(states::OFF), "off");
  CHECK_TEXT(state_to_string(states::IGNITING), "igniting");
  CHECK_TEXT(state_to_string(states::ON), "on");
  CHECK_TEXT(state_to_string(states::EXTINGUISHING), "extinguishing");
  CHECK_TEXT(state_to_string(states::FAILURE), "failure");
  CHECK_TEXT(state_to_string(9), "9");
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
  CHECK(!is_burning_state(states::OFF));
  CHECK(is_burning_state(states::IGNITING));
  CHECK(is_burning_state(states::ON));
  CHECK(is_burning_state(states::EXTINGUISHING));
  CHECK(!is_burning_state(states::FAILURE));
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

TEST(pellet_loading_and_burner_cleaning_are_the_manual_run_codes) {
  CHECK(is_manual_run_code(codes::PELLET_LOADING));
  CHECK(is_manual_run_code(codes::BURNER_CLEANING));
  CHECK(!is_manual_run_code(codes::STOVE_POWER));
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
