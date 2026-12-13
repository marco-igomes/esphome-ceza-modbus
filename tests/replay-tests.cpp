// Replays recorded exchanges of one stove through the master and the stove layer, and checks the value of
// every code of the table against values decoded apart from this project's code (fixtures/*.expected.txt).
#include "test-runner.h"
#include "test-support.h"

#include <set>

#include "ceza-ph2-registers.h"
#include "ceza-stove.h"

using namespace ceza_modbus;

using RecordedBench = test_support::Bench<test_support::RecordedStove>;

// Replays a recorded round and the recorded limits, with nothing written to the stand-in stove.
static void replay(RecordedBench &bench, const char *round) {
  bench.bus.read_only = true;
  bench.wire.load(round);
  bench.wire.load("limits.txt");
  bench.run_until_ready();
}

// Checks every code of the table against the expected values of a round.
static void check_every_code(const char *round, const char *expected_values) {
  RecordedBench bench;
  replay(bench, round);
  CHECK_EQUAL(bench.bus.failed_request_count, 0u);
  std::set<std::string> checked;
  for (const auto &[code, expected] : test_support::load_expected(expected_values)) {
    CHECK(bench.stove.has_status(code.c_str()));
    const std::string actual = bench.stove.get_string(code.c_str());
    if (actual != expected) {
      std::fprintf(stderr, "%s: read \"%s\", expected \"%s\"\n", code.c_str(), actual.c_str(), expected.c_str());
      std::exit(1);
    }
    checked.insert(code);
  }
  const CodeTable &table = code_table();
  for (size_t index = 0; index < table.row_count; index++) {
    CHECK(checked.count(table.rows[index].code) == 1);
  }
  CHECK_EQUAL(checked.size(), table.row_count);
}

TEST(every_code_reads_its_expected_value_with_the_fire_on) {
  check_every_code("poll-round-on.txt", "poll-round-on.expected.txt");
}

TEST(every_code_reads_its_expected_value_with_an_alarm) {
  check_every_code("poll-round-alarm.txt", "poll-round-alarm.expected.txt");
}

TEST(every_code_reads_its_expected_value_with_the_stove_off) {
  check_every_code("poll-round-off.txt", "poll-round-off.expected.txt");
}

TEST(the_readings_of_the_fire_on_round_are_the_ones_recorded) {
  RecordedBench bench;
  replay(bench, "poll-round-on.txt");
  CHECK_TEXT(state_to_string(static_cast<int>(bench.stove.get_number(codes::STATE))), "on");
  CHECK_EQUAL(bench.stove.get_number("D508"), 21.0f);
  CHECK_EQUAL(bench.stove.get_number("D507"), 152.0f);
  CHECK_EQUAL(bench.stove.get_number("D506"), 1602.0f);
  CHECK_EQUAL(bench.stove.get_number("D155"), 1600.0f);
  CHECK_EQUAL(bench.stove.get_number("D152"), 600.0f);
  CHECK_EQUAL(bench.stove.get_number("D154"), 160.0f);
  CHECK_EQUAL(bench.stove.get_number("D005"), 8556.0f);
  CHECK_EQUAL(bench.stove.get_number("D004"), 8556.0f);
  CHECK_EQUAL(bench.stove.get_number("C101"), 2100.0f);
  CHECK_EQUAL(bench.stove.get_number("E001"), 22.0f);
  CHECK_EQUAL(bench.stove.get_number("E600"), 1.0f);
  CHECK_EQUAL(bench.stove.get_number("E601"), 6.0f);
  CHECK_EQUAL(bench.stove.get_number("E616"), 10.0f);
  CHECK_EQUAL(bench.stove.get_number("E618"), -8.0f);
  CHECK_TEXT(bench.stove.get_string("D520"), "0.60");
  CHECK_TEXT(bench.stove.get_string("C300"), "BRAND");
  CHECK_TEXT(bench.stove.get_string("D011"), "30300001");
  CHECK(bench.stove.is_on(codes::STOVE_POWER));
  CHECK(!bench.stove.is_on(codes::MODE));
  CHECK(!bench.stove.has_alarm());
}

TEST(the_alarm_round_reads_alarm_5_and_the_failure_state) {
  RecordedBench bench;
  replay(bench, "poll-round-alarm.txt");
  CHECK(bench.stove.has_alarm());
  CHECK_TEXT(alarm_to_string(static_cast<int>(bench.stove.get_number(codes::ALARM))), "Fumes pressure switch");
  CHECK_TEXT(state_to_string(static_cast<int>(bench.stove.get_number(codes::STATE))), "failure");
}

TEST(the_off_round_reads_the_stove_off) {
  RecordedBench bench;
  replay(bench, "poll-round-off.txt");
  CHECK_TEXT(state_to_string(static_cast<int>(bench.stove.get_number(codes::STATE))), "off");
  CHECK(!bench.stove.is_on(codes::STOVE_POWER));
  CHECK(!bench.stove.is_manual_run_on(codes::PELLET_LOADING));
  CHECK(!bench.stove.is_manual_run_on(codes::BURNER_CLEANING));
}

TEST(the_board_address_in_the_fixtures_is_the_placeholder) {
  RecordedBench bench;
  replay(bench, "poll-round-on.txt");
  CHECK_TEXT(bench.stove.get_string("C203"), "192.0.2.10");
}

TEST(the_recorded_limits_are_the_ones_the_entities_of_the_stove_use) {
  RecordedBench bench;
  replay(bench, "poll-round-off.txt");
  struct Expected {
    const char *code;
    int32_t minimum;
    int32_t maximum;
    uint8_t step;
  };
  const Expected expected[] = {
      {"E001", 5, 40, 1},    {"E600", 1, 5, 1},     {"E601", 1, 6, 1},      {"E615", -10, 10, 1},
      {"E616", -10, 10, 1},  {"E617", -10, 10, 1},  {"E618", -10, 10, 1},   {"C101", 0, 50000, 100},
  };
  for (const Expected &setting : expected) {
    RegisterLimits limits;
    CHECK(bench.bus.read_limits(find_code(code_table(), setting.code)->address, limits));
    CHECK_EQUAL(limits.minimum, setting.minimum);
    CHECK_EQUAL(limits.maximum, setting.maximum);
    CHECK_EQUAL(limits.step, setting.step);
  }
  RegisterLimits hours_limits;
  CHECK(bench.bus.read_limits(find_code(code_table(), "D005")->address, hours_limits));
  CHECK(hours_limits.is_whole_range());
}

TEST(a_replay_sends_only_requests_the_recording_holds) {
  RecordedBench bench;
  replay(bench, "poll-round-on.txt");
  bench.run(3000);
  for (const ceza_modbus::Frame &request : bench.sent) {
    CHECK(bench.wire.answers.count(request) == 1);
  }
}
