// Host tests of a second register table: the master and the stove, unchanged, on the made-up table of fixtures/.
#undef CEZA_TABLE_HEADER
#define CEZA_TABLE_HEADER "fixtures/ceza-made-up-registers.h"
#include "test-support.h"

#include "ceza-stove-limits.h"

using namespace ceza_modbus;
using test_support::POLL_ROUND_WAIT_MS;
using test_support::RESULT_WAIT_STEPS_MAX;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// The made-up table's poll blocks, as the stand-in stove holds them.
constexpr uint16_t HOLDING_FIRST = 0x0100;
constexpr uint16_t HOLDING_COUNT = 8;
constexpr uint16_t INPUT_FIRST = 0x0000;
constexpr uint16_t INPUT_COUNT = 16;
// E001 in the made-up table, and in the Ph2 table.
constexpr uint16_t TARGET_REGISTER = 0x0100;
constexpr uint16_t PH2_TARGET_REGISTER = 0x0008;
// D002 takes four input registers from 0x0000, one number each.
constexpr uint16_t FIRMWARE_REGISTER = 0x0000;
constexpr uint16_t PH2_FIRMWARE[] = {48, 6, 11, 6};
constexpr uint16_t MADE_UP_FIRMWARE[] = {0, 0, 0, 0};

// A stand-in stove that holds every register of the made-up table's poll blocks, with D002 set to `firmware`.
static void load_made_up_stove(SimulatedBench &bench, const uint16_t (&firmware)[4]) {
  for (uint16_t index = 0; index < HOLDING_COUNT; index++) {
    bench.wire.holding[HOLDING_FIRST + index] = 0;
  }
  for (uint16_t index = 0; index < INPUT_COUNT; index++) {
    bench.wire.input[INPUT_FIRST + index] = 0;
  }
  for (uint16_t index = 0; index < 4; index++) {
    bench.wire.input[FIRMWARE_REGISTER + index] = firmware[index];
  }
  bench.wire.holding[TARGET_REGISTER] = 21;
}

// Sends a command and runs until its result is in.
static std::string send(SimulatedBench &bench, const char *code, float value) {
  const size_t results_before = bench.results.size();
  bench.stove.send_command(code, value, bench.now_ms, "test");
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.results.size() == results_before; steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.results.size(), results_before + 1);
  return bench.last_result();
}

TEST(the_table_functions_give_the_picked_table) {
  CHECK_TEXT(code_table().family, "Made-up");
  CHECK_EQUAL(stove_profile().state_on, 7);
  CHECK_EQUAL(bus_profile().poll_block_count, 2u);
}

TEST(the_first_poll_request_reads_the_picked_table_block) {
  SimulatedBench bench;
  load_made_up_stove(bench, MADE_UP_FIRMWARE);
  for (int steps = 0; steps < RESULT_WAIT_STEPS_MAX && bench.sent.empty(); steps++) {
    bench.step();
  }
  CHECK(!bench.sent.empty());
  CHECK_TEXT(test_support::to_hex(bench.sent[0]).substr(0, 12), "010301000008");
}

TEST(a_code_is_read_from_the_register_of_the_picked_table) {
  SimulatedBench bench;
  load_made_up_stove(bench, MADE_UP_FIRMWARE);
  bench.wire.holding[PH2_TARGET_REGISTER] = 30;
  bench.run_until_ready();
  CHECK(bench.stove.has_value(codes::TARGET_TEMPERATURE));
  CHECK_EQUAL(bench.stove.get_number(codes::TARGET_TEMPERATURE), 21.0f);
  CHECK(!bench.has_sent("01030008"));
}

TEST(writes_follow_the_firmware_list_of_the_picked_table) {
  SimulatedBench bench;
  load_made_up_stove(bench, PH2_FIRMWARE);
  bench.run_until_ready();
  CHECK_TEXT(bench.stove.get_string(codes::FIRMWARE), "480611_06");
  CHECK(!bench.stove.is_firmware_known());
  CHECK_TEXT(send(bench, codes::TARGET_TEMPERATURE, 22.0f), "E001=22 not sent: unknown controller firmware");
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);

  for (uint16_t index = 0; index < 4; index++) {
    bench.wire.input[FIRMWARE_REGISTER + index] = MADE_UP_FIRMWARE[index];
  }
  bench.run(POLL_ROUND_WAIT_MS);
  CHECK(bench.stove.is_firmware_known());
  CHECK_TEXT(send(bench, codes::TARGET_TEMPERATURE, 22.0f), "E001=22 confirmed");
  CHECK(bench.has_sent("01100100"));
  CHECK_EQUAL(bench.wire.holding[TARGET_REGISTER], 22u);
}

TEST(a_code_the_table_does_not_hold_is_unset_and_does_not_hold_back_the_read) {
  SimulatedBench bench;
  load_made_up_stove(bench, MADE_UP_FIRMWARE);
  bench.wire.set_limits(TARGET_REGISTER, 5, 40);
  bench.run_until_ready();
  const std::optional<StoveLimits> limits = read_stove_limits(bench.bus, code_table());
  CHECK(limits.has_value());
  CHECK(*limits->find(codes::TARGET_TEMPERATURE) == (LimitRange{5, 40, true}));
  CHECK(limits->find("C101") == nullptr);
  LimitRange range;
  CHECK(read_limit(bench.bus, code_table(), "C101", range) == LimitsProblem::NOT_IN_TABLE);
  CHECK(read_limit(bench.bus, code_table(), codes::POWER_LEVEL, range) == LimitsProblem::WHOLE_RANGE);
}
