// Host tests of ceza-stove-limits.h: the limits read from the stove, the choice the hub makes at boot, and the
// commands of the entities that take them.
#include "test-runner.h"
#include "test-support.h"

#include CEZA_TABLE_HEADER
#include "ceza-stove-limits.h"

using namespace ceza_modbus;
using test_support::BOARD_BUS_LOOP_INTERVAL_MS;
using test_support::BOARD_LIMITS_LOOP_INTERVAL_MS;
using test_support::BOARD_STOVE_LOOP_INTERVAL_MS;
using test_support::LINK_LOST_AFTER_MS;
using test_support::range_of;
using test_support::read_bench_limits;
using test_support::RESULT_WAIT_STEPS_MAX;
using test_support::STOVE_ANSWER_DELAYS_MS;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// The holding registers of the Ph2 table whose limits or values a test sets.
constexpr uint16_t POWER_LEVEL_REGISTER = 0x0430;
constexpr uint16_t ROOM_FAN_LEVEL_REGISTER = 0x0431;
constexpr uint16_t COMBUSTION_AIR_OFFSET_REGISTER = 0x0020;
constexpr uint16_t COMBUSTION_AIR_OFFSET_STARTING_REGISTER = 0x001F;
constexpr uint16_t SERVICE_INTERVAL_REGISTER = 0x013F;
constexpr uint16_t HOURS_SINCE_SERVICE_REGISTER = 0x0140;
// The first register of the limit block that holds E001.
constexpr uint16_t TARGET_TEMPERATURE_LIMIT_BLOCK = 0x0000;

// A bench whose stand-in stove holds the recorded limits, with the master not yet asked for them.
static void load_limits(SimulatedBench &bench) {
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
}

// A bench whose stand-in stove holds the recorded limits, read by the master; `before_read` changes the stand-in
// first.
static void start(SimulatedBench &bench, const std::function<void(SimulatedBench &)> &before_read = nullptr) {
  load_limits(bench);
  if (before_read) {
    before_read(bench);
  }
  bench.run_until_ready();
}

// Limits a test chooses with: every code set, the highest power level as given.
static StoveLimits made_up_limits(int highest_power_level) {
  StoveLimits limits;
  for (LimitRange &range : limits.ranges) {
    range = {0, 10, true};
  }
  range_of(limits, codes::POWER_LEVEL) = {1, highest_power_level, true};
  range_of(limits, codes::ROOM_FAN_LEVEL) = {1, 6, true};
  return limits;
}

// The codes of LIMIT_CODES other than `code` that have a set range.
static size_t other_set_codes(const StoveLimits &limits, const char *code) {
  size_t count = 0;
  for (const char *other : LIMIT_CODES) {
    count += std::string(other) != code && limits.find(other) != nullptr ? 1 : 0;
  }
  return count;
}

// The codes of `limit_codes` whose limits the stove gave.
template<size_t N>
static size_t read_codes(const SimulatedBench &bench, const std::array<const char *, N> &limit_codes) {
  size_t count = 0;
  LimitRange range;
  for (const char *code : limit_codes) {
    count += read_limit(bench.bus, code_table(), code, range) != LimitsProblem::NOT_READ ? 1 : 0;
  }
  return count;
}

// READ

TEST(the_recorded_stove_gives_every_limit_the_entities_take) {
  SimulatedBench bench;
  start(bench);
  const StoveLimits limits = read_bench_limits(bench);
  CHECK_EQUAL(LIMIT_CODES.size(), 6u);
  CHECK(*limits.find("E001") == (LimitRange{5, 40, true}));
  CHECK(*limits.find("E600") == (LimitRange{1, 5, true}));
  CHECK(*limits.find("E601") == (LimitRange{1, 6, true}));
  CHECK(*limits.find("E616") == (LimitRange{-10, 10, true}));
  CHECK(*limits.find("E618") == (LimitRange{-10, 10, true}));
  CHECK(*limits.find("C101") == (LimitRange{0, 50000, true}));
  CHECK_EQUAL(limits.highest_power_level(), 5);
  CHECK_EQUAL(limits.room_fan_automatic_level(), 6);
  CHECK(limits.find("E615") == nullptr);
  CHECK(thermostat_limits_problem(limits) == LimitsProblem::NONE);
}

TEST(every_code_of_the_limits_is_one_whole_holding_register) {
  for (const char *code : LIMIT_CODES) {
    const CodeRow *row = find_code(code_table(), code);
    CHECK(row != nullptr);
    CHECK(row->location == ValueLocation::HOLDING_REGISTER);
    CHECK(row->count == 1);
    CHECK(row->scale == 1);
  }
}

TEST(no_limits_are_read_before_the_master_asked_for_them) {
  SimulatedBench bench;
  CHECK(!read_stove_limits(bench.bus, code_table()).has_value());
  LimitRange range;
  CHECK(read_limit(bench.bus, code_table(), "E001", range) == LimitsProblem::NOT_READ);
}

TEST(no_limits_are_read_while_some_codes_are_unread) {
  SimulatedBench bench;
  load_limits(bench);
  // The stove answers no limits request until the master asked for every block once
  bench.wire.silent_function = functions::LIMITS;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX &&
                      bench.wire.requests_with_function(functions::LIMITS).size() < bus_profile().limit_block_count;
       steps++) {
    bench.step();
  }
  bench.wire.silent_function = 0;
  int partial_steps = 0;
  int partial_steps_with_limits = 0;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && read_codes(bench, LIMIT_CODES) < LIMIT_CODES.size();
       steps++) {
    bench.step();
    const size_t count = read_codes(bench, LIMIT_CODES);
    if (count > 0 && count < LIMIT_CODES.size()) {
      partial_steps++;
      partial_steps_with_limits += read_stove_limits(bench.bus, code_table()).has_value() ? 1 : 0;
    }
  }
  CHECK(partial_steps > 0);
  CHECK_EQUAL(partial_steps_with_limits, 0);
  CHECK(read_stove_limits(bench.bus, code_table()).has_value());
}

TEST(a_limit_given_as_the_whole_range_leaves_only_its_code_unset) {
  SimulatedBench bench;
  start(bench, [](SimulatedBench &changed) { changed.wire.set_limits(POWER_LEVEL_REGISTER, 0, 0xFFFF); });
  const StoveLimits limits = read_bench_limits(bench);
  CHECK(limits.find("E600") == nullptr);
  CHECK_EQUAL(other_set_codes(limits, "E600"), 5u);
  LimitRange range;
  CHECK(read_limit(bench.bus, code_table(), "E600", range) == LimitsProblem::WHOLE_RANGE);
}

TEST(a_minimum_not_below_its_maximum_leaves_only_its_code_unset) {
  SimulatedBench equal;
  start(equal, [](SimulatedBench &changed) { changed.wire.set_limits(POWER_LEVEL_REGISTER, 5, 5); });
  const StoveLimits equal_limits = read_bench_limits(equal);
  CHECK(equal_limits.find("E600") == nullptr);
  CHECK_EQUAL(other_set_codes(equal_limits, "E600"), 5u);
  LimitRange range;
  CHECK(read_limit(equal.bus, code_table(), "E600", range) == LimitsProblem::EMPTY_RANGE);

  SimulatedBench reversed;
  start(reversed, [](SimulatedBench &changed) { changed.wire.set_limits(SERVICE_INTERVAL_REGISTER, 4, 2); });
  const StoveLimits reversed_limits = read_bench_limits(reversed);
  CHECK(reversed_limits.find("C101") == nullptr);
  CHECK_EQUAL(other_set_codes(reversed_limits, "C101"), 5u);
  CHECK(read_limit(reversed.bus, code_table(), "C101", range) == LimitsProblem::EMPTY_RANGE);
}

TEST(a_code_the_table_does_not_hold_has_no_limits) {
  SimulatedBench bench;
  start(bench);
  LimitRange range;
  CHECK(read_limit(bench.bus, code_table(), "Z999", range) == LimitsProblem::NOT_IN_TABLE);
  CHECK(read_bench_limits(bench).find("Z999") == nullptr);
}

TEST(a_highest_power_level_above_9_hides_the_thermostat_and_keeps_the_number) {
  SimulatedBench bench;
  start(bench, [](SimulatedBench &changed) { changed.wire.set_limits(POWER_LEVEL_REGISTER, 1, 10); });
  const StoveLimits limits = read_bench_limits(bench);
  CHECK(*limits.find("E600") == (LimitRange{1, 10, true}));
  const LimitsProblem problem = thermostat_limits_problem(limits);
  CHECK(problem == LimitsProblem::TOO_MANY_POWER_LEVELS);
  CHECK_TEXT(std::string(limits_problem_to_string(problem)), "the stove's highest power level is above 9");

  SimulatedBench highest_listed;
  start(highest_listed, [](SimulatedBench &changed) { changed.wire.set_limits(POWER_LEVEL_REGISTER, 1, 9); });
  CHECK(thermostat_limits_problem(read_bench_limits(highest_listed)) == LimitsProblem::NONE);
}

TEST(a_room_fan_automatic_level_above_10_hides_the_thermostat_and_keeps_the_number) {
  SimulatedBench bench;
  start(bench, [](SimulatedBench &changed) { changed.wire.set_limits(ROOM_FAN_LEVEL_REGISTER, 1, 11); });
  const StoveLimits limits = read_bench_limits(bench);
  CHECK(*limits.find("E601") == (LimitRange{1, 11, true}));
  const LimitsProblem problem = thermostat_limits_problem(limits);
  CHECK(problem == LimitsProblem::TOO_MANY_ROOM_FAN_LEVELS);
  CHECK_TEXT(std::string(limits_problem_to_string(problem)), "the stove's room fan automatic level is above 10");

  SimulatedBench highest_listed;
  start(highest_listed, [](SimulatedBench &changed) { changed.wire.set_limits(ROOM_FAN_LEVEL_REGISTER, 1, 10); });
  CHECK(thermostat_limits_problem(read_bench_limits(highest_listed)) == LimitsProblem::NONE);
}

TEST(the_thermostat_needs_its_three_ranges) {
  for (const char *code : THERMOSTAT_LIMIT_CODES) {
    StoveLimits limits = made_up_limits(5);
    range_of(limits, code) = {};
    CHECK(thermostat_limits_problem(limits) == LimitsProblem::NO_THERMOSTAT_RANGE);
  }
  StoveLimits without_service_interval = made_up_limits(5);
  range_of(without_service_interval, SERVICE_INTERVAL_CODE) = {};
  CHECK(thermostat_limits_problem(without_service_interval) == LimitsProblem::NONE);
}

// WORDS

TEST(every_problem_has_its_text) {
  const LimitsProblem problems[] = {
      LimitsProblem::NOT_READ,           LimitsProblem::NO_THERMOSTAT_RANGE,   LimitsProblem::NOT_IN_TABLE,
      LimitsProblem::WHOLE_RANGE,        LimitsProblem::EMPTY_RANGE,           LimitsProblem::TOO_MANY_POWER_LEVELS,
      LimitsProblem::TOO_MANY_ROOM_FAN_LEVELS,
  };
  std::vector<std::string> texts;
  for (const LimitsProblem problem : problems) {
    const std::string text = limits_problem_to_string(problem);
    CHECK(!text.empty());
    for (const std::string &other : texts) {
      CHECK(text != other);
    }
    texts.push_back(text);
  }
  CHECK_TEXT(std::string(limits_problem_to_string(LimitsProblem::NO_THERMOSTAT_RANGE)), "no usable limits read");
  CHECK_TEXT(std::string(limits_problem_to_string(LimitsProblem::NOT_IN_TABLE)), "the table has no such code");
  CHECK_TEXT(std::string(limits_problem_to_string(LimitsProblem::WHOLE_RANGE)), "the stove gives no limit for it");
  CHECK_TEXT(std::string(limits_problem_to_string(LimitsProblem::EMPTY_RANGE)),
             "the stove gave a minimum that is not below its maximum");
  CHECK_TEXT(std::string(limits_problem_to_string(LimitsProblem::NONE)), "");
  CHECK_TEXT(std::string(limits_problem_to_string(static_cast<LimitsProblem>(0xFE))), "");
}

TEST(the_limits_read_as_one_line) {
  SimulatedBench bench;
  start(bench);
  CHECK_TEXT(stove_limits_to_string(read_bench_limits(bench)),
             "power levels 1 to 5, room fan levels 1 to 5 and automatic, target 5 to 40 °C, combustion air offset "
             "-10 to 10, pellet recipe -10 to 10, service interval 0 to 50000 h");
}

TEST(a_code_with_no_range_reads_none_in_the_line) {
  StoveLimits limits = made_up_limits(5);
  range_of(limits, SERVICE_INTERVAL_CODE) = {};
  CHECK_TEXT(stove_limits_to_string(limits),
             "power levels 1 to 5, room fan levels 1 to 5 and automatic, target 0 to 10 °C, combustion air offset "
             "0 to 10, pellet recipe 0 to 10, service interval none");
  for (const char *code : THERMOSTAT_LIMIT_CODES) {
    range_of(limits, code) = {};
  }
  CHECK_TEXT(stove_limits_to_string(limits),
             "power levels none, room fan levels none, target none, combustion air offset 0 to 10, pellet recipe 0 "
             "to 10, service interval none");
}

TEST(no_range_at_all_reads_none) {
  const StoveLimits limits;
  CHECK(!limits.has_any_range());
  CHECK_TEXT(stove_limits_to_string(limits), "none");
}

// THE CHOICE AT BOOT

TEST(the_boot_waits_10_s_for_the_limits) { CHECK_EQUAL(LIMITS_WAIT_MS, 10000u); }

TEST(the_boot_waits_while_the_stove_gives_no_limits) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  const LimitsStep step = chooser.update(std::nullopt, LIMITS_WAIT_MS - 1, true);
  CHECK(chooser.source() == LimitsSource::WAITING);
  CHECK(!step.is_applied);
  CHECK(!step.is_status_changed);
  CHECK(!chooser.has_limits());
  CHECK(!chooser.is_same_as_stove());
}

TEST(limits_read_in_time_are_applied) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  const StoveLimits read = made_up_limits(5);
  const LimitsStep step = chooser.update(read, 2000, true);
  CHECK(chooser.source() == LimitsSource::STOVE);
  CHECK(chooser.has_limits());
  CHECK(chooser.is_same_as_stove());
  CHECK(step.is_applied);
  CHECK(step.is_status_changed);
  CHECK(!step.is_reboot_due);
  CHECK(!step.is_restart_needed);
  CHECK(!step.is_changed);
  CHECK(chooser.limits() == read);
}

TEST(a_boot_read_with_no_usable_range_is_taken_and_asks_no_restart) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  const LimitsStep step = chooser.update(StoveLimits{}, 2000, true);
  CHECK(chooser.source() == LimitsSource::STOVE);
  CHECK(step.is_applied);
  CHECK(!step.is_reboot_due);
  CHECK(!step.is_restart_needed);
  CHECK(chooser.limits() == StoveLimits{});
  const LimitsStep later = chooser.update(made_up_limits(5), 3000, true);
  CHECK(!later.is_applied);
  CHECK(!later.is_reboot_due);
  CHECK(!later.is_restart_needed);
  CHECK(chooser.limits() == StoveLimits{});
}

TEST(a_read_at_the_end_of_the_wait_wins_over_the_time) {
  for (const uint32_t elapsed_ms : {LIMITS_WAIT_MS, LIMITS_WAIT_MS + 1}) {
    LimitsChooser chooser(LIMITS_WAIT_MS, true);
    const StoveLimits read = made_up_limits(5);
    CHECK(chooser.source() == LimitsSource::WAITING);
    const LimitsStep step = chooser.update(read, elapsed_ms, true);
    CHECK(chooser.source() == LimitsSource::STOVE);
    CHECK(step.is_applied);
    CHECK(chooser.limits() == read);
  }
}

TEST(a_late_stove_gives_the_entities_no_limits) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  const LimitsStep step = chooser.update(std::nullopt, LIMITS_WAIT_MS, true);
  CHECK(chooser.source() == LimitsSource::NONE);
  CHECK(!chooser.has_limits());
  CHECK(!chooser.is_same_as_stove());
  CHECK(step.is_applied);
  CHECK(step.is_status_changed);
  CHECK(!step.is_reboot_due);
}

TEST(a_boot_with_no_limits_waits_for_a_read) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  chooser.update(std::nullopt, LIMITS_WAIT_MS, true);
  const LimitsStep step = chooser.update(std::nullopt, LIMITS_WAIT_MS + 100, true);
  CHECK(!step.is_applied);
  CHECK(!step.is_reboot_due);
  CHECK(!step.is_restart_needed);
  CHECK(!step.is_status_changed);
  CHECK(chooser.source() == LimitsSource::NONE);
}

TEST(limits_read_after_a_boot_with_none_ask_one_restart) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  chooser.update(std::nullopt, LIMITS_WAIT_MS, true);
  const StoveLimits read = made_up_limits(5);
  const LimitsStep step = chooser.update(read, LIMITS_WAIT_MS + 5000, true);
  CHECK(step.is_reboot_due);
  CHECK(!step.is_restart_needed);
  CHECK(!step.is_applied);
  CHECK(!step.is_status_changed);
  CHECK(chooser.source() == LimitsSource::NONE);
  const LimitsStep again = chooser.update(read, LIMITS_WAIT_MS + 5100, true);
  CHECK(!again.is_reboot_due);
  CHECK(!again.is_restart_needed);
}

TEST(no_restart_is_asked_while_a_command_is_unfinished) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  chooser.update(std::nullopt, LIMITS_WAIT_MS, true);
  const StoveLimits read = made_up_limits(5);
  const LimitsStep busy = chooser.update(read, LIMITS_WAIT_MS + 100, false);
  CHECK(!busy.is_reboot_due);
  CHECK(!busy.is_restart_needed);
  const LimitsStep idle = chooser.update(read, LIMITS_WAIT_MS + 200, true);
  CHECK(idle.is_reboot_due);
}

TEST(no_restart_is_asked_after_a_software_restart) {
  LimitsChooser chooser(LIMITS_WAIT_MS, false);
  chooser.update(std::nullopt, LIMITS_WAIT_MS, true);
  const StoveLimits read = made_up_limits(5);
  const LimitsStep step = chooser.update(read, LIMITS_WAIT_MS + 100, true);
  CHECK(!step.is_reboot_due);
  CHECK(step.is_restart_needed);
  const LimitsStep again = chooser.update(read, LIMITS_WAIT_MS + 200, true);
  CHECK(!again.is_reboot_due);
  CHECK(!again.is_restart_needed);
}

TEST(no_restart_is_asked_for_limits_with_no_usable_range) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  chooser.update(std::nullopt, LIMITS_WAIT_MS, true);
  const LimitsStep step = chooser.update(StoveLimits{}, LIMITS_WAIT_MS + 100, true);
  CHECK(!step.is_reboot_due);
  CHECK(!step.is_restart_needed);
  CHECK(chooser.update(made_up_limits(5), LIMITS_WAIT_MS + 200, true).is_reboot_due);
}

TEST(other_limits_read_after_boot_change_nothing_the_entities_have) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  const StoveLimits first = made_up_limits(5);
  chooser.update(first, 2000, true);
  const LimitsStep step = chooser.update(made_up_limits(3), 3000, true);
  CHECK(!step.is_applied);
  CHECK(!step.is_reboot_due);
  CHECK(chooser.source() == LimitsSource::STOVE);
  CHECK(chooser.limits() == first);
}

TEST(other_limits_read_after_boot_are_reported_once) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  const StoveLimits first = made_up_limits(5);
  chooser.update(first, 2000, true);
  CHECK(chooser.update(made_up_limits(3), 3000, true).is_changed);
  CHECK(!chooser.update(made_up_limits(3), 3100, true).is_changed);
  chooser.update(first, 3200, true);
  CHECK(!chooser.update(made_up_limits(4), 3300, true).is_changed);
}

TEST(the_limits_are_the_stoves_only_while_it_gives_the_same) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  const StoveLimits first = made_up_limits(5);
  chooser.update(first, 2000, true);

  const LimitsStep same = chooser.update(first, 2100, true);
  CHECK(chooser.is_same_as_stove());
  CHECK(!same.is_status_changed);

  const LimitsStep link_lost = chooser.update(std::nullopt, 2200, true);
  CHECK(!chooser.is_same_as_stove());
  CHECK(link_lost.is_status_changed);
  CHECK(!link_lost.is_changed);

  const LimitsStep other = chooser.update(made_up_limits(3), 2300, true);
  CHECK(!chooser.is_same_as_stove());
  CHECK(!other.is_status_changed);
  CHECK(other.is_changed);

  const LimitsStep same_again = chooser.update(first, 2400, true);
  CHECK(chooser.is_same_as_stove());
  CHECK(same_again.is_status_changed);
  CHECK(chooser.has_limits());
}

// ESPHome starts an interval up to half a period after the boot.
constexpr uint32_t BOARD_LIMITS_LOOP_LATEST_START_MS = BOARD_LIMITS_LOOP_INTERVAL_MS / 2 - 1;
// One bus loop held this late, once, early in the boot.
constexpr uint32_t LATE_BUS_LOOP_MS = 500;
constexpr uint32_t LATE_BUS_LOOP_AT_MS = 300;

// The time from the boot to the first run of the hub's limits loop that finds every limit read.
static uint32_t boot_to_limits_read_ms(uint32_t stove_delay_ms, uint32_t stove_loop_phase_ms, bool has_late_loop) {
  SimulatedBench bench;
  bench.use_wire_speed(stove_delay_ms);
  bench.use_board_loop_timing(stove_loop_phase_ms, false);
  load_limits(bench);
  uint32_t next_limits_loop_ms = BOARD_LIMITS_LOOP_LATEST_START_MS;
  bool is_late_loop_done = !has_late_loop;
  while (bench.now_ms < 2 * LIMITS_WAIT_MS) {
    if (!is_late_loop_done && bench.now_ms >= LATE_BUS_LOOP_AT_MS) {
      is_late_loop_done = true;
      bench.step(LATE_BUS_LOOP_MS);
    } else {
      bench.step();
    }
    if (bench.now_ms < next_limits_loop_ms) {
      continue;
    }
    if (read_stove_limits(bench.bus, code_table()).has_value()) {
      return bench.now_ms;
    }
    next_limits_loop_ms += BOARD_LIMITS_LOOP_INTERVAL_MS;
  }
  return bench.now_ms;
}

TEST(a_boot_at_the_boards_loop_periods_reads_the_limits_within_the_wait) {
  for (const uint32_t stove_delay_ms : STOVE_ANSWER_DELAYS_MS) {
    for (const uint32_t phase_ms : {BOARD_BUS_LOOP_INTERVAL_MS, BOARD_STOVE_LOOP_INTERVAL_MS}) {
      for (const bool has_late_loop : {false, true}) {
        const uint32_t read_ms = boot_to_limits_read_ms(stove_delay_ms, phase_ms, has_late_loop);
        CHECK(read_ms < LIMITS_WAIT_MS);
      }
    }
  }
}

// The stove loop due when the wait ends runs this late.
constexpr uint32_t LATE_STOVE_LOOP_MS = 200;

// Where the wait before a late restart counts from: the ask of the stove start, or its result.
enum class WaitCountsFrom { THE_ASK, THE_RESULT };

// When a late restart came due after a stove start, and the time it counts from.
struct RestartAfterAStoveStart {
  uint32_t wait_start_ms = 0;
  uint32_t due_ms = 0;
  bool is_reboot_due = false;
};

// Sends a stove start while a late limits choice waits for the board to be idle, and runs the hub's limits loop at
// its board period, from `limits_loop_offset_ms` after the ask, until the restart is due. The wait of `wait_ms`
// counts from `counts_from`; the stove loop due at its end runs LATE_STOVE_LOOP_MS late.
static RestartAfterAStoveStart restart_after_a_stove_start(SimulatedBench &bench, uint32_t wait_ms,
                                                           WaitCountsFrom counts_from, uint32_t limits_loop_offset_ms) {
  LimitsChooser chooser(LIMITS_WAIT_MS, true);
  chooser.update(std::nullopt, LIMITS_WAIT_MS, true);
  const size_t results_before = bench.results.size();
  CHECK(bench.stove.send_command(codes::STOVE_POWER, 1.0f, bench.now_ms, "test"));
  RestartAfterAStoveStart restart;
  const uint32_t asked_ms = bench.now_ms;
  bool is_wait_start_known = counts_from == WaitCountsFrom::THE_ASK;
  restart.wait_start_ms = asked_ms;
  bool is_stove_loop_held = false;
  uint32_t next_limits_loop_ms = bench.now_ms + limits_loop_offset_ms;
  while (!restart.is_reboot_due && bench.now_ms - asked_ms < 4 * wait_ms) {
    if (is_wait_start_known && !is_stove_loop_held &&
        bench.now_ms + BOARD_BUS_LOOP_INTERVAL_MS >= restart.wait_start_ms + wait_ms) {
      is_stove_loop_held = true;
      bench.delay_next_stove_loop(LATE_STOVE_LOOP_MS);
    }
    bench.step();
    if (!is_wait_start_known && bench.results.size() > results_before) {
      is_wait_start_known = true;
      restart.wait_start_ms = bench.now_ms;
    }
    if (bench.now_ms < next_limits_loop_ms) {
      continue;
    }
    next_limits_loop_ms += BOARD_LIMITS_LOOP_INTERVAL_MS;
    const std::optional<StoveLimits> read = read_stove_limits(bench.bus, code_table());
    restart.is_reboot_due = chooser.update(read, LIMITS_WAIT_MS + bench.now_ms, bench.stove.is_idle()).is_reboot_due;
  }
  CHECK_TEXT(bench.results.at(results_before), "F000=1 confirmed");
  CHECK(is_stove_loop_held);
  restart.due_ms = bench.now_ms;
  return restart;
}

// The restart came no sooner than the end of the wait, and within the late stove loop and one limits loop after it.
static void check_restart_after_the_wait(const RestartAfterAStoveStart &restart, uint32_t wait_ms) {
  CHECK(restart.is_reboot_due);
  CHECK(restart.due_ms - restart.wait_start_ms >= wait_ms);
  CHECK(restart.due_ms - restart.wait_start_ms <=
        wait_ms + BOARD_STOVE_LOOP_INTERVAL_MS + LATE_STOVE_LOOP_MS + BOARD_LIMITS_LOOP_INTERVAL_MS);
}

// The start offsets of the hub's limits loop after the ask: none, and half its period.
constexpr uint32_t LIMITS_LOOP_OFFSETS_MS[] = {0, BOARD_LIMITS_LOOP_INTERVAL_MS / 2};

TEST(a_late_limits_restart_waits_for_the_wait_after_a_stove_start_at_the_boards_loop_periods) {
  for (const uint32_t phase_ms : {BOARD_BUS_LOOP_INTERVAL_MS, BOARD_STOVE_LOOP_INTERVAL_MS}) {
    for (const uint32_t limits_loop_offset_ms : LIMITS_LOOP_OFFSETS_MS) {
      SimulatedBench bench;
      bench.use_board_loop_timing(phase_ms, false);
      start(bench);
      // A wait longer than the rate limit: only the wait holds the restart at its end
      bench.stove.motor_run_after_stove_start_ms = 2 * bench.stove.start_rate_limit_ms;
      const uint32_t wait_ms = bench.stove.motor_run_after_stove_start_ms;
      check_restart_after_the_wait(
          restart_after_a_stove_start(bench, wait_ms, WaitCountsFrom::THE_RESULT, limits_loop_offset_ms), wait_ms);
    }
  }
}

TEST(a_late_limits_restart_waits_for_the_rate_limit_of_the_last_start_at_the_boards_loop_periods) {
  for (const uint32_t phase_ms : {BOARD_BUS_LOOP_INTERVAL_MS, BOARD_STOVE_LOOP_INTERVAL_MS}) {
    for (const uint32_t limits_loop_offset_ms : LIMITS_LOOP_OFFSETS_MS) {
      SimulatedBench bench;
      bench.use_board_loop_timing(phase_ms, false);
      start(bench);
      // A rate limit longer than the wait after a stove start: only the rate limit holds the restart at its end
      bench.stove.start_rate_limit_ms = 2 * bench.stove.motor_run_after_stove_start_ms;
      const uint32_t wait_ms = bench.stove.start_rate_limit_ms;
      check_restart_after_the_wait(
          restart_after_a_stove_start(bench, wait_ms, WaitCountsFrom::THE_ASK, limits_loop_offset_ms), wait_ms);
    }
  }
}

// RANGED COMMANDS

// Sends a number's value through send_number and runs until its result is in.
static std::string send_number_and_wait(SimulatedBench &bench, const StoveLimits *limits, const char *range_code,
                                        const char *code, const char *second_code, float value) {
  const size_t results_before = bench.results.size();
  send_number(bench.stove, limits, range_code, code, second_code, value, bench.now_ms, "number Test");
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.results.size() == results_before; steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  return bench.last_result();
}

static size_t writes(const SimulatedBench &bench) {
  return bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
}

// A bench with E600 at 2, E615 and E616 at 0, D005 at 100.
static void start_with_settings(SimulatedBench &bench) {
  start(bench, [](SimulatedBench &changed) {
    changed.wire.holding[POWER_LEVEL_REGISTER] = 2;
    changed.wire.holding[COMBUSTION_AIR_OFFSET_STARTING_REGISTER] = 0;
    changed.wire.holding[COMBUSTION_AIR_OFFSET_REGISTER] = 0;
    changed.wire.holding[HOURS_SINCE_SERVICE_REGISTER] = 100;
  });
}

TEST(a_ranged_command_goes_while_the_stove_gives_the_same_range) {
  SimulatedBench bench;
  start_with_settings(bench);
  const StoveLimits limits = read_bench_limits(bench);
  CHECK_TEXT(send_number_and_wait(bench, &limits, "E600", "E600", nullptr, 3.0f), "E600=3 confirmed");
  CHECK_EQUAL(bench.wire.holding[POWER_LEVEL_REGISTER], 3);
  CHECK_TEXT(bench.sources.back(), "number Test");
}

TEST(a_ranged_command_is_not_sent_while_the_stoves_limits_are_unread) {
  SimulatedBench bench;
  start_with_settings(bench);
  const StoveLimits limits = read_bench_limits(bench);
  bench.wire.is_silent = true;
  bench.run(LINK_LOST_AFTER_MS);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  const size_t sent_before = bench.sent.size();
  CHECK(!send_number(bench.stove, &limits, "E600", "E600", nullptr, 3.0f, bench.now_ms, "number Test"));
  CHECK_TEXT(bench.last_result(), "E600=3 not sent: the stove's limits are not read yet");
  CHECK_EQUAL(bench.stove.commands_taken_count, 0u);
  bench.wire.is_silent = false;
  bench.run(test_support::POLL_ROUND_WAIT_MS);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(writes(bench), 0u);
  CHECK(bench.sent.size() > sent_before);
}

TEST(a_ranged_command_is_not_sent_once_the_stove_gives_another_range) {
  SimulatedBench bench;
  start_with_settings(bench);
  StoveLimits boot_limits = read_bench_limits(bench);
  range_of(boot_limits, codes::POWER_LEVEL).maximum = 4;
  CHECK_TEXT(send_number_and_wait(bench, &boot_limits, "E600", "E600", nullptr, 3.0f),
             "E600=3 not sent: the stove's limits changed, restart the board");
  StoveLimits other_minimum = read_bench_limits(bench);
  range_of(other_minimum, codes::POWER_LEVEL).minimum = 2;
  CHECK_TEXT(send_number_and_wait(bench, &other_minimum, "E600", "E600", nullptr, 3.0f),
             "E600=3 not sent: the stove's limits changed, restart the board");

  SimulatedBench unusable;
  start(unusable, [](SimulatedBench &changed) { changed.wire.set_limits(POWER_LEVEL_REGISTER, 0, 0xFFFF); });
  StoveLimits read_before = read_bench_limits(unusable);
  range_of(read_before, codes::POWER_LEVEL) = {1, 5, true};
  CHECK_TEXT(send_number_and_wait(unusable, &read_before, "E600", "E600", nullptr, 3.0f),
             "E600=3 not sent: the stove's limits changed, restart the board");
  CHECK_EQUAL(writes(bench) + writes(unusable), 0u);
}

TEST(a_ranged_command_is_not_sent_with_no_range_at_boot) {
  SimulatedBench bench;
  start_with_settings(bench);
  CHECK_TEXT(send_number_and_wait(bench, nullptr, "E600", "E600", nullptr, 3.0f),
             "E600=3 not sent: the stove's limits are not read yet");
  StoveLimits without_power_level = read_bench_limits(bench);
  range_of(without_power_level, codes::POWER_LEVEL) = {};
  CHECK_TEXT(send_number_and_wait(bench, &without_power_level, "E600", "E600", nullptr, 3.0f),
             "E600=3 not sent: the stove's limits are not read yet");
  CHECK_EQUAL(writes(bench), 0u);
}

TEST(a_changed_thermostat_range_wins_over_one_unread) {
  SimulatedBench bench;
  load_limits(bench);
  // Each of the three ranges differs from the recorded stove's
  StoveLimits boot_limits = made_up_limits(4);
  range_of(boot_limits, codes::ROOM_FAN_LEVEL) = {1, 7, true};
  bool is_part_read = false;
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && !is_part_read; steps++) {
    bench.step();
    const size_t count = read_codes(bench, THERMOSTAT_LIMIT_CODES);
    is_part_read = count > 0 && count < THERMOSTAT_LIMIT_CODES.size();
  }
  CHECK(is_part_read);
  CHECK(thermostat_limits_refusal(bench.bus, code_table(), &boot_limits) == CommandResult::LIMITS_CHANGED);

  // E001 unread, its limit block not answered; E600 read and changed, E601 read and the same
  SimulatedBench recorded;
  start(recorded);
  StoveLimits power_level_changed = read_bench_limits(recorded);
  range_of(power_level_changed, codes::POWER_LEVEL).maximum += 1;
  SimulatedBench first_block_silent;
  load_limits(first_block_silent);
  first_block_silent.wire.silent_limit_block = TARGET_TEMPERATURE_LIMIT_BLOCK;
  const size_t codes_after_the_first = THERMOSTAT_LIMIT_CODES.size() - 1;
  for (int steps = 0;
       steps < RESULT_WAIT_STEPS_MAX && read_codes(first_block_silent, THERMOSTAT_LIMIT_CODES) < codes_after_the_first;
       steps++) {
    first_block_silent.step();
  }
  LimitRange range;
  CHECK(read_limit(first_block_silent.bus, code_table(), codes::TARGET_TEMPERATURE, range) == LimitsProblem::NOT_READ);
  CHECK_EQUAL(read_codes(first_block_silent, THERMOSTAT_LIMIT_CODES), codes_after_the_first);
  CHECK(thermostat_limits_refusal(first_block_silent.bus, code_table(), &power_level_changed) ==
        CommandResult::LIMITS_CHANGED);
}

TEST(a_number_with_a_fixed_range_is_always_sent) {
  SimulatedBench bench;
  start_with_settings(bench);
  CHECK_TEXT(send_number_and_wait(bench, nullptr, nullptr, "D005", nullptr, 0.0f), "D005=0 confirmed");
  CHECK_EQUAL(bench.wire.holding[HOURS_SINCE_SERVICE_REGISTER], 0);
}

TEST(a_number_of_two_codes_sends_both_in_one_write) {
  SimulatedBench bench;
  start_with_settings(bench);
  const StoveLimits limits = read_bench_limits(bench);
  CHECK_TEXT(send_number_and_wait(bench, &limits, "E616", "E615", "E616", 3.0f), "E615+E616=3 confirmed");
  CHECK_EQUAL(writes(bench), 1u);
  CHECK_EQUAL(bench.wire.holding[COMBUSTION_AIR_OFFSET_STARTING_REGISTER], 3);
  CHECK_EQUAL(bench.wire.holding[COMBUSTION_AIR_OFFSET_REGISTER], 3);
  CHECK_TEXT(send_number_and_wait(bench, nullptr, "E616", "E615", "E616", 4.0f),
             "E615+E616=4 not sent: the stove's limits are not read yet");
  CHECK_EQUAL(writes(bench), 1u);
}
