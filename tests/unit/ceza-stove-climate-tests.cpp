// Host tests of ceza-stove-climate.h: the thermostat's presets, fan modes and action, and the commands
// of one thermostat change. ESPHome's climate_mode.h is the stand-in under stubs/.
#include "test-runner.h"
#include "test-support.h"

#include CEZA_TABLE_HEADER
#include "ceza-stove-climate.h"

using namespace ceza_modbus;
using test_support::LINK_LOST_AFTER_MS;
using test_support::MODE_MASK;
using test_support::MODE_REGISTER;
using test_support::POWER_MASK;
using test_support::POWER_REGISTER;
using test_support::read_bench_limits;
using test_support::STATE_REGISTER;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// The levels of the stand-in stove's recorded limits: E600 1 to 5, E601 1 to 6
constexpr int HIGHEST_POWER_LEVEL = 5;
constexpr int ROOM_FAN_AUTOMATIC_LEVEL = 6;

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
  CHECK(to_climate_action(profile.state_extinguishing) == esphome::climate::CLIMATE_ACTION_FAN);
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

// Sends one thermostat change with `limits` and runs until every command of it ended.
static void send_change(SimulatedBench &bench, const ClimateChange &change, const StoveLimits *limits) {
  send_climate_change(bench.stove, change, limits, bench.now_ms, "thermostat");
  bench.run(RUN_AFTER_A_CHANGE_MS);
}

// The same with the limits the bench's master read, as the hub hands them in after a boot that read them.
static void send_change(SimulatedBench &bench, const ClimateChange &change) {
  const StoveLimits limits = read_bench_limits(bench);
  send_change(bench, change, &limits);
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
  // A thermostat that took one power level above the stove's highest at boot
  const int level_above_highest = HIGHEST_POWER_LEVEL + 1;
  change.custom_preset = "PL" + std::to_string(level_above_highest);
  StoveLimits boot_limits = read_bench_limits(bench);
  test_support::range_of(boot_limits, codes::POWER_LEVEL).maximum = level_above_highest;
  send_change(bench, change, &boot_limits);
  CHECK_TEXT(bench.last_result(), "E600=0 not sent: the stove's limits changed, restart the board");
  CHECK_EQUAL(first_write_to(bench, MODE_REGISTER), bench.sent.size());
}

TEST(a_preset_whose_power_level_the_board_does_not_take_sends_no_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  bench.bus.read_only = true;
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E600=3 not sent: the board is set to read only");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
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

TEST(the_preset_other_level_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = OTHER_LEVEL;
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E600=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
}

TEST(the_fan_mode_other_level_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = OTHER_LEVEL;
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 2);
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

// THERMOSTAT CHANGE WITH OTHER LIMITS

// Levels unlike the recorded limits, two apart from each other
constexpr int OTHER_HIGHEST_POWER_LEVEL = 3;
constexpr int OTHER_ROOM_FAN_AUTOMATIC_LEVEL = 5;

// Loads the off round into a stand-in stove that gives E600 1 to 3 and E601 1 to 5.
static void load_with_other_levels(SimulatedBench &bench) {
  load(bench, "poll-round-off.txt");
  bench.wire.set_limits(POWER_LEVEL_REGISTER, 1, OTHER_HIGHEST_POWER_LEVEL);
  bench.wire.set_limits(ROOM_FAN_LEVEL_REGISTER, 1, OTHER_ROOM_FAN_AUTOMATIC_LEVEL);
}

TEST(fan_auto_writes_the_room_fan_automatic_level_given) {
  SimulatedBench bench;
  load_with_other_levels(bench);
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.is_fan_auto = true;
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=5 confirmed");
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 5);
}

TEST(the_fan_modes_from_1_to_below_the_room_fan_automatic_level_given_write_their_room_fan_level) {
  SimulatedBench bench;
  load_with_other_levels(bench);
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = "1";
  send_change(bench, change);
  change.custom_fan_mode = "4";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E601=1 confirmed");
  CHECK_TEXT(bench.result(1), "E601=4 confirmed");
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 4);
}

TEST(a_fan_mode_at_the_room_fan_automatic_level_given_sends_nothing) {
  SimulatedBench bench;
  load_with_other_levels(bench);
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_fan_mode = "5";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 2);
}

TEST(the_lowest_power_preset_given_writes_level_1_then_manual_mode) {
  SimulatedBench bench;
  load_with_other_levels(bench);
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL1";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=1 confirmed");
  CHECK_TEXT(bench.result(1), "F001=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 1);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, 0);
}

TEST(the_highest_power_preset_given_writes_its_level_then_manual_mode) {
  SimulatedBench bench;
  load_with_other_levels(bench);
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 2u);
  CHECK_TEXT(bench.result(0), "E600=3 confirmed");
  CHECK_TEXT(bench.result(1), "F001=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 3);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, 0);
}

TEST(a_preset_one_past_the_highest_power_level_given_sends_nothing) {
  SimulatedBench bench;
  load_with_other_levels(bench);
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL4";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E600=0 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 2);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
}

// A target range unlike the recorded limits (E001 5 to 40)
constexpr float OTHER_TARGET_TEMPERATURE_MIN = 10.0f;
constexpr float OTHER_TARGET_TEMPERATURE_MAX = 30.0f;

// Loads the off round into a stand-in stove that gives E001 10 to 30.
static void load_with_other_target_range(SimulatedBench &bench) {
  load(bench, "poll-round-off.txt");
  bench.wire.set_limits(TARGET_REGISTER, static_cast<uint16_t>(OTHER_TARGET_TEMPERATURE_MIN),
                        static_cast<uint16_t>(OTHER_TARGET_TEMPERATURE_MAX));
}

// Sends a target and runs until every command of it ended.
static void send_target_in_other_range(SimulatedBench &bench, float target_temperature) {
  ClimateChange change;
  change.target_temperature = target_temperature;
  send_change(bench, change);
}

TEST(a_target_below_the_stove_minimum_sends_nothing) {
  SimulatedBench bench;
  load_with_other_target_range(bench);
  bench.run_until_ready();
  const uint16_t target_before = bench.wire.holding[TARGET_REGISTER];
  send_target_in_other_range(bench, OTHER_TARGET_TEMPERATURE_MIN - 1.0f);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E001=9 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], target_before);
}

TEST(a_target_above_the_stove_maximum_sends_nothing) {
  SimulatedBench bench;
  load_with_other_target_range(bench);
  bench.run_until_ready();
  const uint16_t target_before = bench.wire.holding[TARGET_REGISTER];
  send_target_in_other_range(bench, OTHER_TARGET_TEMPERATURE_MAX + 1.0f);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E001=31 not sent: not a valid value");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], target_before);
}

TEST(a_target_at_the_stove_minimum_or_maximum_is_written) {
  SimulatedBench bench;
  load_with_other_target_range(bench);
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

TEST(a_target_outside_the_range_given_still_lets_the_start_fan_mode_and_preset_of_its_change_go) {
  SimulatedBench bench;
  load_with_other_target_range(bench);
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_MASK);
  bench.wire.holding[MODE_REGISTER] |= MODE_MASK;
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  const uint16_t target_before = bench.wire.holding[TARGET_REGISTER];
  ClimateChange change;
  change.is_heat = true;
  change.target_temperature = OTHER_TARGET_TEMPERATURE_MIN - 1.0f;
  change.custom_fan_mode = "3";
  change.custom_preset = "PL3";
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 5u);
  CHECK_TEXT(bench.result(0), "E001=9 not sent: not a valid value");
  CHECK_TEXT(bench.result(1), "F000=1 confirmed");
  CHECK_TEXT(bench.result(2), "E601=3 confirmed");
  CHECK_TEXT(bench.result(3), "E600=3 confirmed");
  CHECK_TEXT(bench.result(4), "F001=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], target_before);
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_MASK, POWER_MASK);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 3);
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 3);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, 0);
}

// THERMOSTAT CHANGE WITHOUT THE LIMITS TAKEN AT BOOT

TEST(fan_auto_with_no_limits_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange change;
  change.is_fan_auto = true;
  send_change(bench, change, nullptr);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E601=0 not sent: the stove's limits are not read yet");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 2);
}

TEST(a_target_of_0_with_no_limits_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.run_until_ready();
  const uint16_t target_before = bench.wire.holding[TARGET_REGISTER];
  ClimateChange change;
  change.target_temperature = 0.0f;
  send_change(bench, change, nullptr);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "E001=0 not sent: the stove's limits are not read yet");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], target_before);
}

// Sends a target, fan auto and a PL preset with limits the thermostat cannot take, as a device file's automation
// can while the thermostat is hidden: each ends at once and nothing is written.
static void check_no_ranged_part_is_sent(SimulatedBench &bench, const StoveLimits &limits) {
  ClimateChange change;
  change.target_temperature = 21.0f;
  change.is_fan_auto = true;
  change.custom_preset = "PL2";
  send_change(bench, change, &limits);
  CHECK_EQUAL(bench.results.size(), 3u);
  CHECK_TEXT(bench.result(0), "E001=21 not sent: the stove's limits are not read yet");
  CHECK_TEXT(bench.result(1), "E601=0 not sent: the stove's limits are not read yet");
  CHECK_TEXT(bench.result(2), "E600=0 not sent: the stove's limits are not read yet");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(a_thermostat_change_with_no_room_fan_range_sends_no_ranged_part) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.run_until_ready();
  StoveLimits limits = read_bench_limits(bench);
  test_support::range_of(limits, codes::ROOM_FAN_LEVEL).is_set = false;
  check_no_ranged_part_is_sent(bench, limits);
}

TEST(a_thermostat_change_with_more_than_9_power_levels_sends_no_ranged_part) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.run_until_ready();
  StoveLimits limits = read_bench_limits(bench);
  test_support::range_of(limits, codes::POWER_LEVEL).maximum = HIGHEST_LISTED_POWER_LEVEL + 1;
  check_no_ranged_part_is_sent(bench, limits);
}

TEST(off_heat_and_preset_none_go_with_no_limits) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_MASK);
  bench.wire.holding[MODE_REGISTER] &= static_cast<uint16_t>(~MODE_MASK);
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  ClimateChange start;
  start.is_heat = true;
  start.custom_fan_mode = "3";
  start.is_preset_none = true;
  send_change(bench, start, nullptr);
  CHECK_EQUAL(bench.results.size(), 3u);
  CHECK_TEXT(bench.result(0), "E601=0 not sent: the stove's limits are not read yet");
  CHECK_TEXT(bench.result(1), "F000=1 confirmed");
  CHECK_TEXT(bench.result(2), "F001=1 confirmed");
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_MASK, POWER_MASK);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 2);
  ClimateChange stop;
  stop.is_off = true;
  send_change(bench, stop, nullptr);
  CHECK_TEXT(bench.last_result(), "F000=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & POWER_MASK, 0);
}

TEST(a_thermostat_change_after_the_stove_changed_a_range_sends_only_off_heat_and_preset_none) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~POWER_MASK);
  bench.wire.holding[MODE_REGISTER] &= static_cast<uint16_t>(~MODE_MASK);
  bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
  bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
  bench.run_until_ready();
  const uint16_t target_before = bench.wire.holding[TARGET_REGISTER];
  StoveLimits boot_limits = read_bench_limits(bench);
  test_support::range_of(boot_limits, codes::ROOM_FAN_LEVEL).maximum = ROOM_FAN_AUTOMATIC_LEVEL + 1;
  ClimateChange start;
  start.is_heat = true;
  start.target_temperature = 22.0f;
  start.custom_fan_mode = "3";
  start.custom_preset = "PL3";
  send_change(bench, start, &boot_limits);
  CHECK_EQUAL(bench.results.size(), 4u);
  CHECK_TEXT(bench.result(0), "E001=22 not sent: the stove's limits changed, restart the board");
  CHECK_TEXT(bench.result(1), "E601=0 not sent: the stove's limits changed, restart the board");
  CHECK_TEXT(bench.result(2), "E600=0 not sent: the stove's limits changed, restart the board");
  CHECK_TEXT(bench.result(3), "F000=1 confirmed");
  ClimateChange fan_auto;
  fan_auto.is_fan_auto = true;
  send_change(bench, fan_auto, &boot_limits);
  CHECK_TEXT(bench.last_result(), "E601=0 not sent: the stove's limits changed, restart the board");
  ClimateChange stop;
  stop.is_off = true;
  stop.is_preset_none = true;
  send_change(bench, stop, &boot_limits);
  CHECK_EQUAL(bench.results.size(), 7u);
  CHECK_TEXT(bench.result(5), "F000=0 confirmed");
  CHECK_TEXT(bench.result(6), "F001=1 confirmed");
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], target_before);
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 2);
  CHECK_EQUAL(bench.wire.holding[ROOM_FAN_LEVEL_REGISTER], 2);
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & MODE_MASK, MODE_MASK);
}

// WHAT THE THERMOSTAT SHOWS

// The input register of D508 (scale 2)
constexpr uint16_t ROOM_TEMPERATURE_REGISTER = 0x0010;

// A stove read once: on or off, the mode bit, target 21, room temperature 21.5, the power and fan levels, `state`.
// `before_read` changes the stand-in first.
static void read_stove(SimulatedBench &bench, bool is_on, bool is_automatic, uint16_t power_level,
                       uint16_t room_fan_level, uint16_t state,
                       const std::function<void(SimulatedBench &)> &before_read = nullptr) {
  load(bench, "poll-round-off.txt");
  if (before_read) {
    before_read(bench);
  }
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

// The limits the thermostat took at boot: the recorded ones, as a bench that read them gives them.
static StoveLimits recorded_limits() {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.run_until_ready();
  return read_bench_limits(bench);
}

// What the thermostat shows with the recorded limits taken at boot.
static ClimateState read_with_recorded_limits(const SimulatedBench &bench) {
  const StoveLimits limits = recorded_limits();
  return read_climate_state(bench.stove, &limits, bench.now_ms);
}

TEST(the_thermostat_shows_other_level_once_the_stove_changed_a_range) {
  SimulatedBench bench;
  read_stove(bench, true, false, 3, 2, stove_profile().state_on);
  StoveLimits boot_limits = recorded_limits();
  test_support::range_of(boot_limits, codes::POWER_LEVEL).maximum = HIGHEST_POWER_LEVEL + 1;
  const ClimateState manual = read_climate_state(bench.stove, &boot_limits, bench.now_ms);
  CHECK(manual.custom_fan_mode == std::optional<std::string>("other level"));
  CHECK(!manual.is_fan_auto);
  CHECK(manual.custom_preset == std::optional<std::string>("other level"));
  CHECK(manual.is_heat == std::optional<bool>(true));
  CHECK(manual.target_temperature == std::optional<float>(21.0f));

  SimulatedBench automatic;
  read_stove(automatic, true, true, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  const ClimateState state = read_climate_state(automatic.stove, &boot_limits, automatic.now_ms);
  CHECK(state.is_preset_none);
  CHECK(!state.custom_preset.has_value());
  CHECK(!state.is_fan_auto);
  CHECK(state.custom_fan_mode == std::optional<std::string>("other level"));
}

TEST(the_thermostat_keeps_its_fan_mode_and_preset_while_the_limits_are_unread) {
  SimulatedBench bench;
  read_stove(bench, true, false, 3, 2, stove_profile().state_on,
             [](SimulatedBench &changed) { changed.wire.silent_function = functions::LIMITS; });
  CHECK(!read_stove_limits(bench.bus, code_table()).has_value());
  const StoveLimits boot_limits = recorded_limits();
  const ClimateState state = read_climate_state(bench.stove, &boot_limits, bench.now_ms);
  CHECK(!state.custom_fan_mode.has_value());
  CHECK(!state.is_fan_auto);
  CHECK(!state.custom_preset.has_value());
  CHECK(!state.is_preset_none);
  CHECK(state.is_heat == std::optional<bool>(true));
  CHECK(state.target_temperature == std::optional<float>(21.0f));
}

TEST(a_fan_level_of_0_with_no_limits_is_not_shown_as_auto) {
  SimulatedBench bench;
  read_stove(bench, true, false, 3, 0, stove_profile().state_on);
  const ClimateState state = read_climate_state(bench.stove, nullptr, bench.now_ms);
  CHECK(!state.is_fan_auto);
  CHECK(!state.custom_fan_mode.has_value());
  CHECK(!state.custom_preset.has_value());
  CHECK(state.is_heat == std::optional<bool>(true));
}

TEST(nothing_read_shows_nothing) {
  SimulatedBench bench;
  const ClimateState state = read_with_recorded_limits(bench);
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
  const ClimateState state = read_with_recorded_limits(bench);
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
  const ClimateState state = read_with_recorded_limits(bench);
  CHECK(state.is_heat == std::optional<bool>(false));
  CHECK(!state.is_preset_none);
  CHECK(state.custom_preset == std::optional<std::string>("PL3"));
  CHECK(!state.is_fan_auto);
  CHECK(state.custom_fan_mode == std::optional<std::string>("2"));
  CHECK(state.action == std::optional<esphome::climate::ClimateAction>(esphome::climate::CLIMATE_ACTION_OFF));
}

TEST(fan_auto_follows_the_room_fan_automatic_level_given) {
  SimulatedBench bench;
  read_stove(bench, false, true, 1, 4, stove_profile().state_off,
             [](SimulatedBench &changed) { changed.wire.set_limits(ROOM_FAN_LEVEL_REGISTER, 1, 4); });
  const StoveLimits limits = read_bench_limits(bench);
  CHECK(read_climate_state(bench.stove, &limits, bench.now_ms).is_fan_auto);
  SimulatedBench recorded;
  read_stove(recorded, false, true, 1, 4, stove_profile().state_off);
  CHECK(read_with_recorded_limits(recorded).custom_fan_mode == std::optional<std::string>("4"));
}

TEST(extinguishing_shows_fan) {
  SimulatedBench bench;
  read_stove(bench, true, true, 1, 1, stove_profile().state_extinguishing);
  CHECK(read_with_recorded_limits(bench).action ==
        std::optional<esphome::climate::ClimateAction>(esphome::climate::CLIMATE_ACTION_FAN));
}

TEST(a_state_outside_the_known_ones_shows_no_action) {
  for (const uint16_t unknown_state : {0, 6, 9}) {
    SimulatedBench bench;
    read_stove(bench, true, true, 1, 1, unknown_state);
    CHECK(!read_with_recorded_limits(bench).action.has_value());
  }
}

TEST(with_the_link_lost_every_property_reads_unread_and_the_current_temperature_unknown) {
  SimulatedBench bench;
  read_stove(bench, true, true, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  const ClimateState before = read_with_recorded_limits(bench);
  bench.wire.is_silent = true;
  bench.run(LINK_LOST_AFTER_MS);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  const ClimateState after = read_with_recorded_limits(bench);
  CHECK(after == ClimateState{});
  CHECK(!(after == before));
}

TEST(two_reads_of_the_same_values_compare_equal_and_a_change_does_not) {
  SimulatedBench bench;
  read_stove(bench, true, true, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  const ClimateState first = read_with_recorded_limits(bench);
  bench.run(test_support::POLL_ROUND_WAIT_MS);
  CHECK(read_with_recorded_limits(bench) == first);
  bench.wire.holding[TARGET_REGISTER] = 22;
  bench.run(test_support::POLL_ROUND_WAIT_MS);
  CHECK(!(read_with_recorded_limits(bench) == first));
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
      [](ClimateState &state) { state.custom_fan_mode = OTHER_LEVEL; },
      [](ClimateState &state) { state.is_preset_none = true; },
      [](ClimateState &state) { state.custom_preset = "PL4"; },
      [](ClimateState &state) { state.custom_preset = OTHER_LEVEL; },
      [](ClimateState &state) { state.action = esphome::climate::CLIMATE_ACTION_FAN; },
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
  CHECK(read_with_recorded_limits(bench).custom_preset == std::optional<std::string>("PL3"));
  // Without 0x0401 the stand-in answers the block of E600 with an exception; F001 stays read
  bench.wire.holding.erase(0x0401);
  bench.run(bench.bus.stale_block_ms + test_support::POLL_ROUND_WAIT_MS);
  CHECK(!bench.stove.has_value(codes::POWER_LEVEL));
  CHECK(bench.stove.has_value(codes::MODE));
  const ClimateState state = read_with_recorded_limits(bench);
  CHECK(!state.is_preset_none);
  CHECK(!state.custom_preset.has_value());
  CHECK(state.is_heat == std::optional<bool>(true));
}

TEST(the_mode_unread_with_the_power_level_read_shows_no_preset) {
  SimulatedBench bench;
  read_stove(bench, true, false, 3, ROOM_FAN_AUTOMATIC_LEVEL, stove_profile().state_on);
  CHECK(read_with_recorded_limits(bench).custom_preset == std::optional<std::string>("PL3"));
  // Without 0x0006 the stand-in answers the block of F001 with an exception; E600 stays read
  bench.wire.holding.erase(MODE_REGISTER);
  bench.run(bench.bus.stale_block_ms + test_support::POLL_ROUND_WAIT_MS);
  CHECK(!bench.stove.has_value(codes::MODE));
  CHECK(bench.stove.has_value(codes::POWER_LEVEL));
  const ClimateState state = read_with_recorded_limits(bench);
  CHECK(!state.is_preset_none);
  CHECK(!state.custom_preset.has_value());
}

TEST(a_room_fan_level_the_fan_modes_do_not_list_shows_other_level_until_a_listed_one_is_back) {
  for (const uint16_t unlisted_level : {0, 7, 9}) {
    SimulatedBench bench;
    read_stove(bench, true, false, 3, 3, stove_profile().state_on);
    const ClimateState listed = read_with_recorded_limits(bench);
    CHECK(listed.custom_fan_mode == std::optional<std::string>("3"));

    bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = unlisted_level;
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const ClimateState unlisted = read_with_recorded_limits(bench);
    CHECK(unlisted.custom_fan_mode == std::optional<std::string>("other level"));
    CHECK(!unlisted.is_fan_auto);
    CHECK(!(unlisted == listed));

    bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 3;
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const ClimateState back = read_with_recorded_limits(bench);
    CHECK(back == listed);
    CHECK(!(back == unlisted));
  }
}

TEST(a_power_level_the_presets_do_not_list_shows_other_level_until_a_listed_one_is_back) {
  for (const uint16_t unlisted_level : {0, 6, 9}) {
    SimulatedBench bench;
    read_stove(bench, true, false, 3, 2, stove_profile().state_on);
    const ClimateState listed = read_with_recorded_limits(bench);
    CHECK(listed.custom_preset == std::optional<std::string>("PL3"));

    bench.wire.holding[POWER_LEVEL_REGISTER] = unlisted_level;
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const ClimateState unlisted = read_with_recorded_limits(bench);
    CHECK(unlisted.custom_preset == std::optional<std::string>("other level"));
    CHECK(!unlisted.is_preset_none);
    CHECK(!(unlisted == listed));

    bench.wire.holding[POWER_LEVEL_REGISTER] = 3;
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const ClimateState back = read_with_recorded_limits(bench);
    CHECK(back == listed);
    CHECK(!(back == unlisted));
  }
}

TEST(automatic_with_a_power_level_the_presets_do_not_list_shows_preset_none) {
  SimulatedBench bench;
  read_stove(bench, true, true, 6, 2, stove_profile().state_on);
  const ClimateState state = read_with_recorded_limits(bench);
  CHECK(state.is_preset_none);
  CHECK(!state.custom_preset.has_value());
}

TEST(the_listed_levels_follow_the_limits_read) {
  SimulatedBench bench;
  read_stove(bench, true, false, 5, 5, stove_profile().state_on);
  const ClimateState recorded = read_with_recorded_limits(bench);
  CHECK(recorded.custom_preset == std::optional<std::string>("PL5"));
  CHECK(recorded.custom_fan_mode == std::optional<std::string>("5"));
  // E600 and E601 read 5: past a highest power level of 4, or past the fixed levels below an automatic level of 4
  SimulatedBench four_power_levels;
  read_stove(four_power_levels, true, false, 5, 5, stove_profile().state_on,
             [](SimulatedBench &changed) { changed.wire.set_limits(POWER_LEVEL_REGISTER, 1, 4); });
  const StoveLimits fewer_power_levels = read_bench_limits(four_power_levels);
  const ClimateState fewer_presets =
      read_climate_state(four_power_levels.stove, &fewer_power_levels, four_power_levels.now_ms);
  CHECK(fewer_presets.custom_preset == std::optional<std::string>("other level"));
  CHECK(fewer_presets.custom_fan_mode == std::optional<std::string>("5"));
  SimulatedBench automatic_at_4;
  read_stove(automatic_at_4, true, false, 5, 5, stove_profile().state_on, [](SimulatedBench &changed) {
    changed.wire.set_limits(POWER_LEVEL_REGISTER, 1, 9);
    changed.wire.set_limits(ROOM_FAN_LEVEL_REGISTER, 1, 4);
  });
  const StoveLimits fewer_room_fan_levels = read_bench_limits(automatic_at_4);
  const ClimateState fewer_fan_modes =
      read_climate_state(automatic_at_4.stove, &fewer_room_fan_levels, automatic_at_4.now_ms);
  CHECK(fewer_fan_modes.custom_preset == std::optional<std::string>("PL5"));
  CHECK(fewer_fan_modes.custom_fan_mode == std::optional<std::string>("other level"));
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
          const StoveLimits limits = read_bench_limits(bench);
          send_climate_change(bench.stove, change, &limits, bench.now_ms, "thermostat");
          CHECK_EQUAL(bench.taken_lines.size(), 4u);
        }));
  }
}
