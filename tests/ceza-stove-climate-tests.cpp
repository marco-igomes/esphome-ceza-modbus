// Host tests of ceza-stove-climate.h: the thermostat's presets, fan modes and action, and the commands
// of one thermostat change. ESPHome's climate_mode.h is the stand-in under stubs/.
#include "test-runner.h"
#include "test-support.h"

#include CEZA_TABLE_HEADER
#include "ceza-stove-climate.h"

using namespace ceza_modbus;
using test_support::MODE_MASK;
using test_support::MODE_REGISTER;
using test_support::POWER_MASK;
using test_support::POWER_REGISTER;
using test_support::STATE_REGISTER;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// The options the tests use unless they name others
constexpr int HIGHEST_POWER_LEVEL = 5;
constexpr int ROOM_FAN_AUTOMATIC_LEVEL = 6;
constexpr float TARGET_TEMPERATURE_MIN = 5.0f;
constexpr float TARGET_TEMPERATURE_MAX = 40.0f;

TEST(a_power_preset_reads_its_level) {
  CHECK_EQUAL(preset_to_power_level("PL1", HIGHEST_POWER_LEVEL), 1);
  CHECK_EQUAL(preset_to_power_level("PL5", HIGHEST_POWER_LEVEL), 5);
  CHECK_TEXT(power_level_to_preset(3), "PL3");
}

TEST(a_preset_outside_the_power_levels_reads_no_level) {
  CHECK_EQUAL(preset_to_power_level("PL6", HIGHEST_POWER_LEVEL), 0);
  CHECK_EQUAL(preset_to_power_level("PL0", HIGHEST_POWER_LEVEL), 0);
  CHECK_EQUAL(preset_to_power_level("PL", HIGHEST_POWER_LEVEL), 0);
  CHECK_EQUAL(preset_to_power_level("PL10", HIGHEST_POWER_LEVEL), 0);
  CHECK_EQUAL(preset_to_power_level("XL3", HIGHEST_POWER_LEVEL), 0);
  CHECK_EQUAL(preset_to_power_level("", HIGHEST_POWER_LEVEL), 0);
}

TEST(a_preset_with_a_character_past_9_for_its_level_reads_no_level) {
  CHECK_EQUAL(preset_to_power_level("PL:", HIGHEST_POWER_LEVEL), 0);
  CHECK_EQUAL(preset_to_power_level("PLA", HIGHEST_POWER_LEVEL), 0);
}

TEST(a_room_fan_mode_reads_its_level) {
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("1", ROOM_FAN_AUTOMATIC_LEVEL), 1);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("5", ROOM_FAN_AUTOMATIC_LEVEL), 5);
  CHECK_TEXT(room_fan_level_to_custom_fan_mode(4), "4");
}

TEST(a_fan_mode_at_or_past_the_room_fan_automatic_level_reads_no_level) {
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("6", ROOM_FAN_AUTOMATIC_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("9", ROOM_FAN_AUTOMATIC_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("0", ROOM_FAN_AUTOMATIC_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("10", ROOM_FAN_AUTOMATIC_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("a", ROOM_FAN_AUTOMATIC_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("", ROOM_FAN_AUTOMATIC_LEVEL), 0);
}

TEST(a_level_is_listed_only_when_it_is_whole_and_from_1_to_the_highest) {
  CHECK(is_listed_level(1.0f, HIGHEST_POWER_LEVEL));
  CHECK(is_listed_level(5.0f, HIGHEST_POWER_LEVEL));
  CHECK(!is_listed_level(0.0f, HIGHEST_POWER_LEVEL));
  CHECK(!is_listed_level(-1.0f, HIGHEST_POWER_LEVEL));
  CHECK(!is_listed_level(6.0f, HIGHEST_POWER_LEVEL));
  CHECK(!is_listed_level(2.5f, HIGHEST_POWER_LEVEL));
  CHECK(!is_listed_level(NAN, HIGHEST_POWER_LEVEL));
}

TEST(the_action_follows_the_stove_state) {
  const StoveProfile &profile = stove_profile();
  CHECK(to_climate_action(profile.state_igniting) == esphome::climate::CLIMATE_ACTION_HEATING);
  CHECK(to_climate_action(profile.state_on) == esphome::climate::CLIMATE_ACTION_HEATING);
  CHECK(to_climate_action(profile.state_extinguishing) == esphome::climate::CLIMATE_ACTION_COOLING);
  CHECK(to_climate_action(profile.state_off) == esphome::climate::CLIMATE_ACTION_OFF);
  CHECK(to_climate_action(profile.state_failure) == esphome::climate::CLIMATE_ACTION_OFF);
  CHECK(to_climate_action(0) == esphome::climate::CLIMATE_ACTION_OFF);
}

// THERMOSTAT CHANGE

// The holding registers of E001, E600 and E601
constexpr uint16_t TARGET_REGISTER = 0x0008;
constexpr uint16_t POWER_LEVEL_REGISTER = 0x0430;
constexpr uint16_t ROOM_FAN_LEVEL_REGISTER = 0x0431;

// Loads a recorded round into the stand-in stove; the test may change its registers before the master reads them.
static void load(SimulatedBench &bench, const char *round) {
  bench.wire.load(round);
  bench.wire.load("limits.txt");
}

constexpr uint32_t RUN_AFTER_A_CHANGE_MS = 3000;

// Sends one thermostat change and runs until every command of it ended.
static void send_change(SimulatedBench &bench, const ClimateChange &change,
                        int highest_power_level = HIGHEST_POWER_LEVEL,
                        int room_fan_automatic_level = ROOM_FAN_AUTOMATIC_LEVEL,
                        float target_temperature_min = TARGET_TEMPERATURE_MIN,
                        float target_temperature_max = TARGET_TEMPERATURE_MAX) {
  send_climate_change(bench.stove, change, highest_power_level, room_fan_automatic_level, target_temperature_min,
                      target_temperature_max, bench.now_ms, "thermostat");
  bench.run(RUN_AFTER_A_CHANGE_MS);
}

// The index of the first write (function 0x10) to `address`; the number of frames sent when there is none.
static size_t first_write_to(const SimulatedBench &bench, uint16_t address) {
  for (size_t index = 0; index < bench.sent.size(); index++) {
    const Frame &frame = bench.sent[index];
    if (frame[1] == functions::WRITE_REGISTERS && (frame[2] << 8 | frame[3]) == address) {
      return index;
    }
  }
  return bench.sent.size();
}

TEST(heat_with_an_alarm_present_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-alarm.txt");
  bench.run_until_ready();
  ClimateChange change;
  change.is_heat = true;
  send_change(bench, change);
  CHECK_TEXT(bench.last_result(), "F000=1 not sent: alarm present, clear it first");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(target_and_heat_in_one_change_write_the_target_before_the_start) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_MASK);
  bench.run_until_ready();
  ClimateChange change;
  change.is_heat = true;
  change.target_temperature = 25.0f;
  send_change(bench, change);
  CHECK_EQUAL(bench.taken_lines.size(), 2u);
  CHECK_TEXT(bench.taken_lines[0], "E001=25 from thermostat: taken");
  CHECK_TEXT(bench.taken_lines[1], "F000=1 from thermostat: taken");
  const size_t target_write = first_write_to(bench, TARGET_REGISTER);
  const size_t start_write = first_write_to(bench, POWER_REGISTER);
  CHECK(start_write < bench.sent.size());
  CHECK(target_write < start_write);
}

TEST(off_and_target_in_one_change_write_the_stop_first) {
  SimulatedBench bench;
  load(bench, "poll-round-on.txt");
  bench.run_until_ready();
  ClimateChange change;
  change.is_off = true;
  change.target_temperature = 25.0f;
  send_change(bench, change);
  CHECK_EQUAL(bench.taken_lines.size(), 2u);
  CHECK_TEXT(bench.taken_lines[0], "F000=0 from thermostat: taken");
  const size_t stop_write = first_write_to(bench, POWER_REGISTER);
  const size_t target_write = first_write_to(bench, TARGET_REGISTER);
  CHECK(stop_write < bench.sent.size());
  CHECK(target_write < bench.sent.size());
  CHECK(stop_write < target_write);
}

TEST(off_is_sent_while_the_input_registers_are_stale_and_a_target_with_it_is_not) {
  SimulatedBench bench;
  load(bench, "poll-round-on.txt");
  bench.run_until_ready();
  // The firmware code (D002) is an input register: its block goes stale; the holding registers still answer
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(bench.bus.stale_block_ms + 500);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.stove.has_value(codes::FIRMWARE));
  ClimateChange change;
  change.is_off = true;
  change.target_temperature = 25.0f;
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E001=25 not sent: the stove's state is not read yet");
  CHECK_TEXT(bench.result(1), "F000=0 confirmed");
  CHECK(first_write_to(bench, POWER_REGISTER) < bench.sent.size());
  CHECK_EQUAL(first_write_to(bench, TARGET_REGISTER), bench.sent.size());
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_MASK, 0);
}

TEST(a_preset_outside_the_stove_limits_sends_no_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL6";
  // A thermostat that lists one power level above the stove's highest
  const int highest_power_level = HIGHEST_POWER_LEVEL + 1;
  send_change(bench, change, highest_power_level);
  CHECK_TEXT(bench.last_result(), "E600=6 not sent: outside the stove's limits");
  CHECK_EQUAL(first_write_to(bench, MODE_REGISTER), bench.sent.size());
}

TEST(a_preset_the_stove_already_holds_sends_only_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 3;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=3 confirmed: already set");
  CHECK_TEXT(bench.result(1), "F001=0 confirmed");
  CHECK_EQUAL(first_write_to(bench, POWER_LEVEL_REGISTER), bench.sent.size());
  CHECK(first_write_to(bench, MODE_REGISTER) < bench.sent.size());
}

TEST(preset_none_sets_automatic_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] &= static_cast<uint16_t>(~MODE_MASK);
  bench.run_until_ready();
  ClimateChange change;
  change.is_preset_none = true;
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "F001=1 confirmed");
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
  CHECK_EQUAL(first_write_to(bench, POWER_LEVEL_REGISTER), bench.sent.size());
}

TEST(a_power_preset_writes_the_level_then_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=3 confirmed");
  CHECK_TEXT(bench.result(1), "F001=0 confirmed");
  CHECK(first_write_to(bench, MODE_REGISTER) < bench.sent.size());
  CHECK(first_write_to(bench, POWER_LEVEL_REGISTER) < first_write_to(bench, MODE_REGISTER));
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 3);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, 0);
}

TEST(a_power_preset_the_stove_does_not_keep_still_sends_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  bench.wire.keeps_writes = false;
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=3 not kept by the stove");
  CHECK_TEXT(bench.result(1), "F001=0 not kept by the stove");
  const size_t mode_write = first_write_to(bench, MODE_REGISTER);
  CHECK(mode_write < bench.sent.size());
  CHECK_EQUAL(bench.sent[mode_write][8] & 1u, 0u);
}

TEST(a_power_preset_the_stove_refuses_still_sends_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  bench.wire.refuses_writes = true;
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=3 refused by the stove (exception 3)");
  CHECK_TEXT(bench.result(1), "F001=0 refused by the stove (exception 3)");
  CHECK(first_write_to(bench, MODE_REGISTER) < bench.sent.size());
}

TEST(power_presets_while_the_stove_burns_in_manual_write_the_level_and_nothing_for_the_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-on.txt");
  bench.wire.holding[MODE_REGISTER] &= static_cast<uint16_t>(~MODE_MASK);
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  // A second one within 30 s: manual already set does not count toward the rate limit
  change.custom_preset = "PL4";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 4u);
  CHECK_TEXT(bench.result(0), "E600=3 confirmed");
  CHECK_TEXT(bench.result(1), "F001=0 confirmed: already set");
  CHECK_TEXT(bench.result(2), "E600=4 confirmed");
  CHECK_TEXT(bench.result(3), "F001=0 confirmed: already set");
  CHECK_EQUAL(first_write_to(bench, MODE_REGISTER), bench.sent.size());
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 4);
}

TEST(a_power_preset_with_an_alarm_present_writes_the_level_and_refuses_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-alarm.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "F001=0 not sent: alarm present, clear it first");
  CHECK_TEXT(bench.result(1), "E600=3 confirmed");
  CHECK_EQUAL(first_write_to(bench, MODE_REGISTER), bench.sent.size());
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
  // Preset none is a setting: sent with the alarm present
  ClimateChange none;
  none.is_preset_none = true;
  send_change(bench, none);
  CHECK_TEXT(bench.last_result(), "F001=1 confirmed: already set");
}

TEST(a_power_preset_from_automatic_within_30_s_of_the_last_manual_writes_the_level_and_refuses_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  ClimateChange none;
  none.is_preset_none = true;
  send_change(bench, none);
  change.custom_preset = "PL4";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 5u);
  CHECK_TEXT(bench.result(1), "F001=0 confirmed");
  CHECK_TEXT(bench.result(2), "F001=1 confirmed");
  // The refusal ends at once, before the level's write
  CHECK_TEXT(bench.result(3), "F001=0 not sent: repeated too soon");
  CHECK_TEXT(bench.result(4), "E600=4 confirmed");
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
  bench.run(bench.stove.start_rate_limit_ms);
  send_change(bench, change);
  CHECK_TEXT(bench.last_result(), "F001=0 confirmed");
}

TEST(a_preset_that_is_no_power_level_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.run_until_ready();
  const size_t sent_before = bench.sent.size();
  ClimateChange change;
  change.custom_preset = "PL9";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E600=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  // Not even the read that begins a mode change
  CHECK(!bench.has_sent("010300060001", sent_before));
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
}

TEST(a_preset_one_past_the_highest_power_level_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL6";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E600=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
}

TEST(fan_auto_writes_the_room_fan_automatic_level) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.is_fan_auto = true;
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=6 confirmed");
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 6);
}

TEST(a_fan_mode_writes_its_room_fan_level) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = "3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=3 confirmed");
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 3);
}

TEST(a_fan_mode_that_is_no_room_fan_level_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = "turbo";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 2);
}

TEST(the_highest_fixed_fan_mode_writes_its_room_fan_level) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = "5";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=5 confirmed");
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 5);
}

TEST(a_fan_mode_at_the_room_fan_automatic_level_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = "6";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 2);
}

// THERMOSTAT CHANGE WITH OTHER OPTIONS

// Options unlike the defaults, two apart from each other, inside the stand-in stove's limits (E600 1 to 5, E601 1 to 6)
constexpr int OTHER_HIGHEST_POWER_LEVEL = 3;
constexpr int OTHER_ROOM_FAN_AUTOMATIC_LEVEL = 5;

TEST(fan_auto_writes_the_room_fan_automatic_level_given) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.is_fan_auto = true;
  send_change(bench, change, OTHER_HIGHEST_POWER_LEVEL, OTHER_ROOM_FAN_AUTOMATIC_LEVEL);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=5 confirmed");
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 5);
}

TEST(the_fan_modes_from_1_to_below_the_room_fan_automatic_level_given_write_their_room_fan_level) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = "1";
  send_change(bench, change, OTHER_HIGHEST_POWER_LEVEL, OTHER_ROOM_FAN_AUTOMATIC_LEVEL);
  change.custom_fan_mode = "4";
  send_change(bench, change, OTHER_HIGHEST_POWER_LEVEL, OTHER_ROOM_FAN_AUTOMATIC_LEVEL);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E601=1 confirmed");
  CHECK_TEXT(bench.result(1), "E601=4 confirmed");
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 4);
}

TEST(a_fan_mode_at_the_room_fan_automatic_level_given_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = "5";
  send_change(bench, change, OTHER_HIGHEST_POWER_LEVEL, OTHER_ROOM_FAN_AUTOMATIC_LEVEL);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 2);
}

TEST(the_lowest_power_preset_given_writes_level_1_then_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL1";
  send_change(bench, change, OTHER_HIGHEST_POWER_LEVEL, OTHER_ROOM_FAN_AUTOMATIC_LEVEL);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=1 confirmed");
  CHECK_TEXT(bench.result(1), "F001=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 1);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, 0);
}

TEST(the_highest_power_preset_given_writes_its_level_then_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change, OTHER_HIGHEST_POWER_LEVEL, OTHER_ROOM_FAN_AUTOMATIC_LEVEL);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=3 confirmed");
  CHECK_TEXT(bench.result(1), "F001=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 3);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, 0);
}

TEST(a_preset_one_past_the_highest_power_level_given_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL4";
  send_change(bench, change, OTHER_HIGHEST_POWER_LEVEL, OTHER_ROOM_FAN_AUTOMATIC_LEVEL);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E600=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 2);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
}

// A target range unlike the defaults, inside the stand-in stove's limits (E001 5 to 40)
constexpr float OTHER_TARGET_TEMPERATURE_MIN = 10.0f;
constexpr float OTHER_TARGET_TEMPERATURE_MAX = 30.0f;

// Sends a target with the other target range and runs until every command of it ended.
static void send_target_in_other_range(SimulatedBench &bench, float target_temperature) {
  ClimateChange change;
  change.target_temperature = target_temperature;
  send_change(bench, change, HIGHEST_POWER_LEVEL, ROOM_FAN_AUTOMATIC_LEVEL, OTHER_TARGET_TEMPERATURE_MIN,
              OTHER_TARGET_TEMPERATURE_MAX);
}

TEST(a_target_below_the_target_temperature_min_given_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.run_until_ready();
  const uint16_t target_before = bench.wire.holding[TARGET_REGISTER];
  send_target_in_other_range(bench, OTHER_TARGET_TEMPERATURE_MIN - 1.0f);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E001=9 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], target_before);
}

TEST(a_target_above_the_target_temperature_max_given_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.run_until_ready();
  const uint16_t target_before = bench.wire.holding[TARGET_REGISTER];
  send_target_in_other_range(bench, OTHER_TARGET_TEMPERATURE_MAX + 1.0f);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E001=31 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], target_before);
}

TEST(a_target_at_the_target_temperature_min_or_max_given_is_written) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.run_until_ready();
  send_target_in_other_range(bench, OTHER_TARGET_TEMPERATURE_MIN);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E001=10 confirmed");
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], 10);
  send_target_in_other_range(bench, OTHER_TARGET_TEMPERATURE_MAX);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(1), "E001=30 confirmed");
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], 30);
}

// WHAT THE THERMOSTAT SHOWS

// The input register of D508 (scale 2)
constexpr uint16_t ROOM_TEMPERATURE_REGISTER = 0x0010;
// Past the time with no valid answer after which the link is down.
constexpr uint32_t LINK_LOST_AFTER_MS = 11000;

// A stove read once: on or off, the mode bit, target 21, room temperature 21.5, the power and fan levels, `state`.
static void read_stove(SimulatedBench &bench, bool is_on, bool is_automatic, uint16_t power_level,
                       uint16_t room_fan_level, uint16_t state) {
  load(bench, "poll-round-off.txt");
  bench.wire.holding[POWER_REGISTER] = static_cast<uint16_t>(
      is_on ? bench.wire.holding[POWER_REGISTER] | POWER_MASK : bench.wire.holding[POWER_REGISTER] & ~POWER_MASK);
  bench.wire.holding[MODE_REGISTER] = static_cast<uint16_t>(
      is_automatic ? bench.wire.holding[MODE_REGISTER] | MODE_MASK : bench.wire.holding[MODE_REGISTER] & ~MODE_MASK);
  bench.wire.holding[TARGET_REGISTER] = 21;
  bench.wire.holding[POWER_LEVEL_REGISTER] = power_level;
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = room_fan_level;
  bench.wire.input[ROOM_TEMPERATURE_REGISTER] = 43;
  bench.wire.input[STATE_REGISTER] = state;
  bench.run_until_ready();
}

// What the thermostat shows with the default options.
static ClimateState read_with_default_options(const SimulatedBench &bench) {
  return read_climate_state(bench.stove, HIGHEST_POWER_LEVEL, ROOM_FAN_AUTOMATIC_LEVEL, bench.now_ms);
}

TEST(nothing_read_shows_nothing) {
  SimulatedBench bench;
  const ClimateState state = read_with_default_options(bench);
  CHECK(!state.is_heat.has_value());
  CHECK(!state.target_temperature.has_value());
  CHECK(std::isnan(state.current_temperature));
  CHECK(!state.is_fan_auto);
  CHECK(!state.custom_fan_mode.has_value());
  CHECK(!state.is_preset_none);
  CHECK(!state.custom_preset.has_value());
  CHECK(!state.action.has_value());
  CHECK(state == ClimateState{});
}

TEST(a_burning_stove_in_automatic_shows_heat_its_target_fan_auto_and_preset_none) {
  SimulatedBench bench;
  read_stove(bench, true, true, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  const ClimateState state = read_with_default_options(bench);
  CHECK(state.is_heat == std::optional<bool>(true));
  CHECK(state.target_temperature == std::optional<float>(21.0f));
  CHECK_EQUAL(state.current_temperature, 21.5f);
  CHECK(state.is_fan_auto);
  CHECK(!state.custom_fan_mode.has_value());
  CHECK(state.is_preset_none);
  CHECK(!state.custom_preset.has_value());
  CHECK(state.action == std::optional<esphome::climate::ClimateAction>(esphome::climate::CLIMATE_ACTION_HEATING));
}

TEST(manual_shows_the_power_level_as_a_preset_and_a_fixed_fan_level_as_a_fan_mode) {
  SimulatedBench bench;
  read_stove(bench, false, false, 3, 2, stove_profile().state_off);
  const ClimateState state = read_with_default_options(bench);
  CHECK(state.is_heat == std::optional<bool>(false));
  CHECK(!state.is_preset_none);
  CHECK(state.custom_preset == std::optional<std::string>("PL3"));
  CHECK(!state.is_fan_auto);
  CHECK(state.custom_fan_mode == std::optional<std::string>("2"));
  CHECK(state.action == std::optional<esphome::climate::ClimateAction>(esphome::climate::CLIMATE_ACTION_OFF));
}

TEST(fan_auto_follows_the_room_fan_automatic_level_given) {
  SimulatedBench bench;
  read_stove(bench, false, true, 1, 4, stove_profile().state_off);
  CHECK(read_climate_state(bench.stove, HIGHEST_POWER_LEVEL, 4, bench.now_ms).is_fan_auto);
  CHECK(read_with_default_options(bench).custom_fan_mode == std::optional<std::string>("4"));
}

TEST(extinguishing_shows_cooling) {
  SimulatedBench bench;
  read_stove(bench, true, true, 1, 1, stove_profile().state_extinguishing);
  CHECK(read_with_default_options(bench).action ==
        std::optional<esphome::climate::ClimateAction>(esphome::climate::CLIMATE_ACTION_COOLING));
}

TEST(a_state_outside_the_known_ones_shows_no_action) {
  for (const uint16_t unknown_state : {0, 6, 9}) {
    SimulatedBench bench;
    read_stove(bench, true, true, 1, 1, unknown_state);
    CHECK(!read_with_default_options(bench).action.has_value());
  }
}

TEST(with_the_link_lost_every_property_reads_unread_and_the_current_temperature_unknown) {
  SimulatedBench bench;
  read_stove(bench, true, true, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  const ClimateState before = read_with_default_options(bench);
  bench.wire.is_silent = true;
  bench.run(LINK_LOST_AFTER_MS);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  const ClimateState after = read_with_default_options(bench);
  CHECK(after == ClimateState{});
  CHECK(!(after == before));
}

TEST(two_reads_of_the_same_values_compare_equal_and_a_change_does_not) {
  SimulatedBench bench;
  read_stove(bench, true, true, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  const ClimateState first = read_with_default_options(bench);
  bench.run(test_support::POLL_ROUND_WAIT_MS);
  CHECK(read_with_default_options(bench) == first);
  bench.wire.holding[TARGET_REGISTER] = 22;
  bench.run(test_support::POLL_ROUND_WAIT_MS);
  CHECK(!(read_with_default_options(bench) == first));
}

TEST(two_unknown_current_temperatures_compare_equal) {
  ClimateState first;
  ClimateState second;
  CHECK(first == second);
  second.current_temperature = 20.0f;
  CHECK(!(first == second));
}

TEST(a_state_that_differs_in_one_shown_property_is_not_the_same) {
  ClimateState shown;
  shown.is_heat = true;
  shown.target_temperature = 21.0f;
  shown.current_temperature = 21.5f;
  shown.custom_fan_mode = "2";
  shown.custom_preset = "PL3";
  shown.action = esphome::climate::CLIMATE_ACTION_HEATING;
  CHECK(shown == shown);
  const std::function<void(ClimateState &)> changes[] = {
      [](ClimateState &state) { state.is_heat = false; },
      [](ClimateState &state) { state.is_heat.reset(); },
      [](ClimateState &state) { state.target_temperature = 22.0f; },
      [](ClimateState &state) { state.target_temperature.reset(); },
      [](ClimateState &state) { state.current_temperature = 22.0f; },
      [](ClimateState &state) { state.current_temperature = NAN; },
      [](ClimateState &state) { state.is_fan_auto = true; },
      [](ClimateState &state) { state.custom_fan_mode = "3"; },
      [](ClimateState &state) { state.has_no_fan_mode = true; },
      [](ClimateState &state) { state.is_preset_none = true; },
      [](ClimateState &state) { state.custom_preset = "PL4"; },
      [](ClimateState &state) { state.has_no_preset = true; },
      [](ClimateState &state) { state.action = esphome::climate::CLIMATE_ACTION_COOLING; },
  };
  for (const auto &change : changes) {
    ClimateState changed = shown;
    change(changed);
    CHECK(!(changed == shown));
    CHECK(!(shown == changed));
  }
}

TEST(an_unread_mode_and_a_mode_read_as_off_are_not_the_same) {
  const ClimateState unread;
  ClimateState off;
  off.is_heat = false;
  CHECK(!(unread == off));
  CHECK(!(off == unread));
}

TEST(manual_with_the_power_level_unread_shows_no_preset) {
  SimulatedBench bench;
  read_stove(bench, true, false, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  CHECK(read_with_default_options(bench).custom_preset == std::optional<std::string>("PL3"));
  // Without 0x0401 the stand-in answers the block of E600 with an exception; F001 stays read
  bench.wire.holding.erase(0x0401);
  bench.run(bench.bus.stale_block_ms + test_support::POLL_ROUND_WAIT_MS);
  CHECK(!bench.stove.has_value(codes::POWER_LEVEL));
  CHECK(bench.stove.has_value(codes::MODE));
  const ClimateState state = read_with_default_options(bench);
  CHECK(!state.is_preset_none);
  CHECK(!state.custom_preset.has_value());
  CHECK(state.is_heat == std::optional<bool>(true));
}

TEST(the_mode_unread_with_the_power_level_read_shows_no_preset) {
  SimulatedBench bench;
  read_stove(bench, true, false, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  CHECK(read_with_default_options(bench).custom_preset == std::optional<std::string>("PL3"));
  // Without 0x0006 the stand-in answers the block of F001 with an exception; E600 stays read
  bench.wire.holding.erase(MODE_REGISTER);
  bench.run(bench.bus.stale_block_ms + test_support::POLL_ROUND_WAIT_MS);
  CHECK(!bench.stove.has_value(codes::MODE));
  CHECK(bench.stove.has_value(codes::POWER_LEVEL));
  const ClimateState state = read_with_default_options(bench);
  CHECK(!state.is_preset_none);
  CHECK(!state.custom_preset.has_value());
}

TEST(a_room_fan_level_the_fan_modes_do_not_list_shows_no_fan_mode_until_a_listed_one_is_back) {
  for (const uint16_t unlisted_level : {0, 7, 9}) {
    SimulatedBench bench;
    read_stove(bench, true, false, 3, 3, stove_profile().state_on);
    const ClimateState listed = read_with_default_options(bench);
    CHECK(listed.custom_fan_mode == std::optional<std::string>("3"));
    CHECK(!listed.has_no_fan_mode);

    bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = unlisted_level;
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const ClimateState unlisted = read_with_default_options(bench);
    CHECK(unlisted.has_no_fan_mode);
    CHECK(!unlisted.custom_fan_mode.has_value());
    CHECK(!unlisted.is_fan_auto);
    CHECK(!(unlisted == listed));

    bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 3;
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const ClimateState back = read_with_default_options(bench);
    CHECK(back == listed);
    CHECK(!(back == unlisted));
  }
}

TEST(a_power_level_the_presets_do_not_list_shows_no_preset_until_a_listed_one_is_back) {
  for (const uint16_t unlisted_level : {0, 6, 9}) {
    SimulatedBench bench;
    read_stove(bench, true, false, 3, 2, stove_profile().state_on);
    const ClimateState listed = read_with_default_options(bench);
    CHECK(listed.custom_preset == std::optional<std::string>("PL3"));
    CHECK(!listed.has_no_preset);

    bench.wire.holding[POWER_LEVEL_REGISTER] = unlisted_level;
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const ClimateState unlisted = read_with_default_options(bench);
    CHECK(unlisted.has_no_preset);
    CHECK(!unlisted.custom_preset.has_value());
    CHECK(!unlisted.is_preset_none);
    CHECK(!(unlisted == listed));

    bench.wire.holding[POWER_LEVEL_REGISTER] = 3;
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const ClimateState back = read_with_default_options(bench);
    CHECK(back == listed);
    CHECK(!(back == unlisted));
  }
}

TEST(automatic_with_a_power_level_the_presets_do_not_list_shows_preset_none) {
  SimulatedBench bench;
  read_stove(bench, true, true, 6, 2, stove_profile().state_on);
  const ClimateState state = read_with_default_options(bench);
  CHECK(state.is_preset_none);
  CHECK(!state.has_no_preset);
}

TEST(the_listed_levels_follow_the_options_given) {
  SimulatedBench bench;
  read_stove(bench, true, false, 5, 5, stove_profile().state_on);
  const ClimateState default_options = read_with_default_options(bench);
  CHECK(default_options.custom_preset == std::optional<std::string>("PL5"));
  CHECK(default_options.custom_fan_mode == std::optional<std::string>("5"));
  // E600 and E601 read 5: past a highest power level of 4, or past the fixed levels below an automatic level of 4
  const ClimateState fewer_presets = read_climate_state(bench.stove, 4, 6, bench.now_ms);
  CHECK(fewer_presets.has_no_preset);
  CHECK(fewer_presets.custom_fan_mode == std::optional<std::string>("5"));
  const ClimateState fewer_fan_modes = read_climate_state(bench.stove, 9, 4, bench.now_ms);
  CHECK(fewer_fan_modes.custom_preset == std::optional<std::string>("PL5"));
  CHECK(fewer_fan_modes.has_no_fan_mode);
}

// THE AGE OF THE ALARM READ AT THE WIRE'S SPEED

// How long the test watches the alarm read after the change.
constexpr uint32_t WATCHED_AFTER_A_CHANGE_MS = 5000;
// The offsets the test asks at span one poll round: longer than a round at the wire's speed.
constexpr uint32_t ASKED_OFFSETS_SPAN_MS = 1500;

TEST(a_start_asked_where_the_alarm_read_is_oldest_after_one_thermostat_change_is_refused_then_taken_at_the_next_read) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    const uint32_t loop_count = WATCHED_AFTER_A_CHANGE_MS / test_support::BOARD_BUS_LOOP_INTERVAL_MS;
    CHECK(!test_support::ask_a_start_where_the_alarm_read_is_oldest(
        ASKED_OFFSETS_SPAN_MS, loop_count, [stove_delay_ms](SimulatedBench &bench, uint32_t offset_ms) {
          bench.use_wire_speed(stove_delay_ms);
          bench.use_board_loop_timing(test_support::BOARD_BUS_LOOP_INTERVAL_MS, false);
          load(bench, "poll-round-off.txt");
          bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_MASK);
          bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
          bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
          bench.run_until_ready();
          bench.run(offset_ms);
          ClimateChange change;
          change.target_temperature = 25.0f;
          change.custom_fan_mode = "3";
          change.custom_preset = "PL3";
          send_climate_change(bench.stove, change, HIGHEST_POWER_LEVEL, ROOM_FAN_AUTOMATIC_LEVEL,
                              TARGET_TEMPERATURE_MIN, TARGET_TEMPERATURE_MAX, bench.now_ms, "thermostat");
          CHECK_EQUAL(bench.taken_lines.size(), 4u);
        }));
  }
}
