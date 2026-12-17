// Host tests of core/stove/ceza-stove-climate.h: the thermostat's presets, fan modes and action, and the commands
// of one thermostat change. ESPHome's climate_mode.h is the stand-in under stubs/.
#include "test-runner.h"
#include "test-support.h"

#include CEZA_TABLE_HEADER
#include "ceza-stove-climate.h"

using namespace ceza_modbus;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// The highest power level and the automatic room fan level of the stove file's substitutions
constexpr int HIGHEST_POWER_LEVEL = 5;
constexpr int AUTOMATIC_ROOM_FAN_LEVEL = 6;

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

TEST(a_room_fan_mode_reads_its_level) {
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("1", AUTOMATIC_ROOM_FAN_LEVEL), 1);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("5", AUTOMATIC_ROOM_FAN_LEVEL), 5);
  CHECK_TEXT(room_fan_level_to_custom_fan_mode(4), "4");
}

TEST(a_fan_mode_at_or_past_the_automatic_level_reads_no_level) {
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("6", AUTOMATIC_ROOM_FAN_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("9", AUTOMATIC_ROOM_FAN_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("0", AUTOMATIC_ROOM_FAN_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("10", AUTOMATIC_ROOM_FAN_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("a", AUTOMATIC_ROOM_FAN_LEVEL), 0);
  CHECK_EQUAL(custom_fan_mode_to_room_fan_level("", AUTOMATIC_ROOM_FAN_LEVEL), 0);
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

// The holding registers of F000, F001 (bit 0 of 0x0006), E001, E600 and E601
constexpr uint16_t POWER_REGISTER = 0x0007;
constexpr uint16_t MODE_REGISTER = 0x0006;
constexpr uint16_t TARGET_REGISTER = 0x0008;
constexpr uint16_t POWER_LEVEL_REGISTER = 0x0430;
constexpr uint16_t ROOM_FAN_LEVEL_REGISTER = 0x0431;

// Loads a recorded round into the stand-in stove; the test may change its registers before the master reads them.
static void load(SimulatedBench &bench, const char *round) {
  bench.wire.load(round);
  bench.wire.load("limits.txt");
}

// Sends one thermostat change and runs until every command of it ended.
static void send_change(SimulatedBench &bench, const ClimateChange &change) {
  send_climate_change(bench.stove, change, HIGHEST_POWER_LEVEL, AUTOMATIC_ROOM_FAN_LEVEL, bench.now_ms, "thermostat");
  bench.run(3000);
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
  bench.wire.holding[POWER_REGISTER] &= static_cast<uint16_t>(~1u);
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
  CHECK_EQUAL(bench.wire.holding[POWER_REGISTER] & 1u, 0u);
}

TEST(a_preset_outside_the_stove_limits_sends_no_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= 1u;
  bench.run_until_ready();
  ClimateChange change;
  change.custom_preset = "PL6";
  send_climate_change(bench.stove, change, 6, AUTOMATIC_ROOM_FAN_LEVEL, bench.now_ms, "thermostat");
  bench.run(3000);
  CHECK_TEXT(bench.last_result(), "E600=6 not sent: outside the stove's limits");
  CHECK_EQUAL(first_write_to(bench, MODE_REGISTER), bench.sent.size());
}

TEST(a_preset_the_stove_already_holds_sends_only_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= 1u;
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
  bench.wire.holding[MODE_REGISTER] &= static_cast<uint16_t>(~1u);
  bench.run_until_ready();
  ClimateChange change;
  change.is_preset_none = true;
  send_change(bench, change);
  CHECK_EQUAL(bench.results.size(), 1u);
  CHECK_TEXT(bench.result(0), "F001=1 confirmed");
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & 1u, 1u);
  CHECK_EQUAL(first_write_to(bench, POWER_LEVEL_REGISTER), bench.sent.size());
}

TEST(a_power_preset_writes_the_level_then_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= 1u;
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
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & 1u, 0u);
}

TEST(a_power_preset_the_stove_does_not_keep_still_sends_manual_mode) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= 1u;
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
  bench.wire.holding[MODE_REGISTER] |= 1u;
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

TEST(a_preset_that_is_no_power_level_sends_nothing) {
  SimulatedBench bench;
  load(bench, "poll-round-off.txt");
  bench.wire.holding[MODE_REGISTER] |= 1u;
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
  CHECK_EQUAL(bench.wire.holding[MODE_REGISTER] & 1u, 1u);
}

TEST(fan_auto_writes_the_automatic_room_fan_level) {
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

// THE AGE OF THE ALARM READ AT THE WIRE'S SPEED

// How long the test watches the alarm read after the change.
constexpr uint32_t WATCHED_AFTER_A_CHANGE_MS = 5000;
// The oldest the alarm read gets in the 5 s after one thermostat change, at the wire's speed and the board's loop
// periods, over every bus loop of one round the change can come in.
constexpr uint32_t OLDEST_ALARM_READ_AFTER_A_CHANGE_MS = 1590;

TEST(the_oldest_alarm_read_after_one_thermostat_change_at_the_wire_speed) {
  uint32_t oldest_read_age_ms = 0;
  for (uint32_t offset_ms = 0; offset_ms < test_support::POLL_ROUND_WAIT_MS;
       offset_ms += test_support::BOARD_BUS_LOOP_INTERVAL_MS) {
    SimulatedBench bench;
    bench.use_wire_speed(test_support::STOVE_ANSWER_DELAY_MS);
    bench.use_board_loop_timing(test_support::BOARD_BUS_LOOP_INTERVAL_MS, false);
    load(bench, "poll-round-off.txt");
    bench.wire.holding[POWER_LEVEL_REGISTER] = 2;
    bench.wire.holding[ROOM_FAN_LEVEL_REGISTER] = 2;
    bench.run_until_ready();
    bench.run(offset_ms);
    ClimateChange change;
    change.target_temperature = 25.0f;
    change.custom_fan_mode = "3";
    change.custom_preset = "PL3";
    send_climate_change(bench.stove, change, HIGHEST_POWER_LEVEL, AUTOMATIC_ROOM_FAN_LEVEL, bench.now_ms, "thermostat");
    const uint32_t change_ms = bench.now_ms;
    while (bench.now_ms - change_ms < WATCHED_AFTER_A_CHANGE_MS) {
      bench.step();
      uint32_t read_ms = 0;
      CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, test_support::ALARM_REGISTER, read_ms));
      oldest_read_age_ms = std::max(oldest_read_age_ms, bench.now_ms - read_ms);
    }
    CHECK_EQUAL(bench.taken_lines.size(), 4u);
  }
  std::printf("oldest alarm read after one thermostat change: %u ms\n", static_cast<unsigned>(oldest_read_age_ms));
  CHECK_EQUAL(oldest_read_age_ms, OLDEST_ALARM_READ_AFTER_A_CHANGE_MS);
}
