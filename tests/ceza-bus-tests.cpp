// Host tests of core/bus/ceza-bus.h: the poll round and its pacing, the link state, the register image, writes
// with their read-back, and the board's own values. The stove is a stand-in from test-support.h.
#include "test-runner.h"
#include "test-support.h"

#include "ceza-bus.h"
#include "ceza-ph2-registers.h"

using namespace ceza_modbus;
using test_support::from_hex;
using test_support::INPUT_POLL_HEX;
using test_support::to_hex;
using test_support::with_crc;

using SimulatedBench = test_support::Bench<test_support::SimulatedStove>;

// A bench whose stand-in stove holds the recorded round with the stove off, and the recorded limits.
static void load_stove_off(SimulatedBench &bench) {
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
}

// Starts a bench at the wire's speed and the board's loop periods, the stove off and read.
static void start_at_the_wire_speed(SimulatedBench &bench, uint32_t stove_delay_ms) {
  bench.use_wire_speed(stove_delay_ms);
  bench.use_board_loop_timing(test_support::BOARD_BUS_LOOP_INTERVAL_MS, false);
  load_stove_off(bench);
  bench.run_until_ready();
}

// Runs `check` on a bench at the bench's own step, then at the wire's speed and the board's loop periods with each
// stove delay; each bench starts with the stove off and read.
static void for_each_bench_timing(const std::function<void(SimulatedBench &)> &check) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  check(bench);
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench board_bench;
    start_at_the_wire_speed(board_bench, stove_delay_ms);
    check(board_bench);
  }
}

static BoardInfo example_board_info() {
  BoardInfo info;
  info.is_wifi_connected = true;
  info.ip_address = {192, 0, 2, 10};
  info.ssid = "Example WiFi";
  info.signal_dbm = -52;
  info.local_time = 0x6B1DFC22;
  return info;
}

// The results of the writes a test started, in order.
struct Results {
  std::vector<WriteResult> ended;
  WriteHandler handler() {
    return [this](WriteResult result) { ended.push_back(result); };
  }
};

// The clock lines the master reported, in order, each with the log level ceza-bus-esphome.h gives it.
struct ClockLog {
  std::vector<std::string> lines;
  void listen(Bus &bus) {
    bus.on_clock_result = [this](bool is_set, const std::string &text) {
      lines.push_back((is_set ? "INFO " : "WARNING ") + text);
    };
    bus.on_stove_clock_read = [this](const std::string &text) { lines.push_back("INFO " + text); };
  }
};

// The most steps a test waits for a frame to go out: 10 s of the bench's clock.
constexpr int FRAME_WAIT_STEPS_MAX = 2000;

// Runs until a frame starting with these bytes has just gone out.
static void run_until_sent(SimulatedBench &bench, const std::string &prefix_hex) {
  const size_t sent_before = bench.sent.size();
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && !bench.has_sent(prefix_hex, sent_before); steps++) {
    bench.step();
  }
  CHECK(bench.has_sent(prefix_hex, sent_before));
  CHECK_TEXT(to_hex(bench.sent.back()).substr(0, prefix_hex.size()), prefix_hex);
  CHECK_EQUAL(bench.sent_at_ms.back(), bench.now_ms);
}

// The local time of example_board_info(), as the clock lines show it.
static const std::string EXAMPLE_LOCAL_TIME = "2026-12-13 02:00:02";

static size_t clock_write_count(const SimulatedBench &bench) {
  size_t count = 0;
  for (const Frame &request : bench.sent) {
    const bool is_clock = request[1] == 0x43 && request[2] == 0x13 && request[3] == 0x0A;
    count += is_clock ? 1 : 0;
  }
  return count;
}

// Sends the board info without the clock: Home Assistant's time has not come yet.
static void send_board_info_without_clock(SimulatedBench &bench) {
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  BoardInfo info = example_board_info();
  info.local_time = 0;
  bench.bus.set_board_info(info);
  bench.run_until_ready();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
  CHECK_EQUAL(clock_write_count(bench), 0u);
}

// TIMINGS

TEST(the_timings_and_the_queue_size_of_the_master_are_the_approved_ones) {
  const Bus bus(bus_profile());
  CHECK_EQUAL(bus.poll_interval_ms, 1000u);
  CHECK_EQUAL(bus.answer_timeout_ms, 500u);
  CHECK_EQUAL(bus.silent_interval_ms, 50u);
  CHECK_EQUAL(bus.late_answer_wait_ms, 200u);
  CHECK_EQUAL(bus.stale_block_ms, 5000u);
  CHECK_EQUAL(bus.input_block_max_age_ms, 2000u);
  CHECK_EQUAL(bus.connection_timeout_ms, 10000u);
  CHECK_EQUAL(bus.command_max_age_ms, 2000u);
  CHECK_EQUAL(bus.max_waiting_writes, 8u);
  CHECK_EQUAL(bus.board_info_interval_ms, 15u * 60u * 1000u);
}

// POLL ROUND

TEST(the_first_requests_are_the_recorded_poll_round_in_its_order) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.read_only = true;
  bench.run(1000);
  const std::vector<test_support::Exchange> recorded = test_support::load_exchanges("poll-round-off.txt");
  // The limits requests go out once the first answer arrived: only the polls are compared.
  std::vector<std::string> polls;
  for (const Frame &request : bench.sent) {
    if (request[1] != functions::LIMITS) {
      polls.push_back(to_hex(request));
    }
  }
  CHECK(polls.size() >= recorded.size());
  for (size_t index = 0; index < recorded.size(); index++) {
    CHECK_TEXT(polls[index], to_hex(recorded[index].request));
  }
}

TEST(a_request_waits_for_the_answer_to_the_one_before) {
  SimulatedBench bench;
  bench.wire.is_silent = true;
  bench.step();
  CHECK_EQUAL(bench.sent.size(), 1u);
  bench.run(bench.bus.answer_timeout_ms - 50);
  CHECK_EQUAL(bench.sent.size(), 1u);
}

TEST(a_request_with_no_answer_ends_after_the_answer_timeout) {
  SimulatedBench bench;
  bench.wire.is_silent = true;
  bench.run(bench.bus.answer_timeout_ms + bench.bus.request_gap_ms + 50);
  CHECK_EQUAL(bench.sent.size(), 2u);
  CHECK_EQUAL(bench.bus.failed_request_count, 1u);
  CHECK_EQUAL(bench.bus.request_count, 2u);
}

TEST(the_next_request_waits_the_request_gap_after_an_answer) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run(400);
  CHECK(bench.sent.size() >= 3u);
  for (size_t index = 1; index < bench.sent.size(); index++) {
    CHECK(bench.sent_at_ms[index] - bench.sent_at_ms[index - 1] >= bench.bus.request_gap_ms);
  }
}

TEST(a_new_poll_round_starts_every_poll_interval) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.read_only = true;
  bench.run(3100);
  const std::string first_poll = to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x0006, 114));
  std::vector<uint32_t> started_at_ms;
  for (size_t index = 0; index < bench.sent.size(); index++) {
    if (to_hex(bench.sent[index]) == first_poll) {
      started_at_ms.push_back(bench.sent_at_ms[index]);
    }
  }
  CHECK_EQUAL(started_at_ms.size(), 4u);
  for (size_t index = 1; index < started_at_ms.size(); index++) {
    CHECK(started_at_ms[index] - started_at_ms[index - 1] >= bench.bus.poll_interval_ms);
  }
}

// LINK

TEST(the_link_is_down_until_the_stove_answers) {
  SimulatedBench bench;
  bench.wire.is_silent = true;
  bench.run(2000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.is_ready());
}

TEST(the_link_is_up_once_the_stove_answers) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(bench.bus.is_ready());
  CHECK_EQUAL(bench.bus.failed_request_count, 0u);
}

TEST(the_link_goes_down_after_the_connection_timeout_without_an_answer) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms - 1000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  bench.run(2000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
}

TEST(the_register_image_is_unread_again_once_the_link_is_down) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  uint16_t value = 0;
  CHECK(!bench.bus.read_register(RegisterKind::INPUT, 0x0013, value));
  CHECK(!bench.bus.is_ready());
}

TEST(an_answer_with_an_invalid_checksum_counts_as_failed) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.wire.corrupts_answers = true;
  // Up to the moment the tenth request goes out: the nine before it ended
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && bench.bus.request_count < 10u; steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.bus.request_count, 10u);
  CHECK_EQUAL(bench.bus.failed_request_count, 9u);
  CHECK(!bench.bus.is_connected(bench.now_ms));
}

TEST(an_answer_with_an_exception_keeps_the_link_up) {
  SimulatedBench bench;
  // The stand-in holds no register, so it answers every read with an exception, and it answers no 0x43 request
  bench.wire.silent_function = functions::COMMAND;
  bench.run(bench.bus.connection_timeout_ms + bench.bus.poll_interval_ms);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.is_ready());
  CHECK_EQUAL(bench.bus.last_exception_code(), 0x02);
}

TEST(an_answer_followed_by_more_bytes_is_cut_to_its_size) {
  test_support::SimulatedStove wire;
  wire.load("poll-round-off.txt");
  Bus bus(bus_profile());
  Frame request;
  bus.transmit = [&request](const Frame &frame) { request = frame; };
  uint32_t now_ms = 0;
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && request.empty(); steps++) {
    now_ms += test_support::STEP_MS;
    bus.loop(now_ms);
  }
  CHECK(!request.empty());
  // One more byte comes right after the whole answer, in the same loop
  Frame answer = wire.answer(request);
  answer.push_back(0x55);
  now_ms += test_support::STEP_MS;
  for (const uint8_t byte : answer) {
    bus.feed_byte(byte, now_ms);
  }
  bus.loop(now_ms);
  CHECK(bus.is_connected(now_ms));
  CHECK_EQUAL(bus.failed_request_count, 0u);
}

TEST(the_limits_are_asked_for_when_the_link_comes_up) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  std::vector<std::string> asked;
  for (const Frame &request : bench.wire.requests_with_function(functions::LIMITS)) {
    asked.push_back(to_hex(request));
  }
  std::vector<std::string> recorded;
  for (const test_support::Exchange &exchange : test_support::load_exchanges("limits.txt")) {
    recorded.push_back(to_hex(exchange.request));
  }
  CHECK(asked == recorded);
}

TEST(the_limits_are_asked_for_again_when_the_link_comes_back) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  bench.wire.is_silent = false;
  bench.run(3000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::LIMITS).size(), 18u);
}

// REGISTER IMAGE

TEST(a_polled_register_reads_the_value_the_stove_holds) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  uint16_t value = 0;
  CHECK(bench.bus.read_register(RegisterKind::HOLDING, 0x0008, value));
  CHECK_EQUAL(value, 22);
  CHECK(bench.bus.read_register(RegisterKind::INPUT, 0x0013, value));
  CHECK_EQUAL(value, 1);
  CHECK(bench.bus.read_register(RegisterKind::HOLDING, 0x2002, value));
  CHECK_EQUAL(value, 0x0011);
}

TEST(a_register_outside_the_poll_blocks_is_not_read) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  uint16_t value = 0;
  CHECK(!bench.bus.read_register(RegisterKind::HOLDING, 0x0000, value));
  CHECK(!bench.bus.read_register(RegisterKind::HOLDING, 0x1000, value));
  CHECK(!bench.bus.read_register(RegisterKind::INPUT, 0x0074, value));
}

TEST(the_limits_of_a_setting_read_what_the_stove_gave) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  RegisterLimits limits;
  CHECK(bench.bus.read_limits(0x0430, limits));
  CHECK_EQUAL(limits.minimum, 1);
  CHECK_EQUAL(limits.maximum, 5);
  CHECK(bench.bus.read_limits(0x001E, limits));
  CHECK_EQUAL(limits.minimum, -10);
  CHECK_EQUAL(limits.maximum, 10);
  CHECK(!bench.bus.read_limits(0x2003, limits));
}

TEST(the_chrono_programs_are_read_in_every_round) {
  SimulatedBench bench;
  load_stove_off(bench);
  ChronoPrograms programs;
  CHECK(!bench.bus.read_chrono_programs(programs));
  bench.run_until_ready();
  CHECK(bench.bus.read_chrono_programs(programs));
  CHECK_EQUAL(programs[5].index, 5);
  CHECK_EQUAL(programs[0].room_temperature, 18);
}

TEST(the_chrono_programs_not_read_for_the_stale_time_read_nothing) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  // The chrono reads stop answering; the register blocks still answer
  bench.wire.silent_function = functions::COMMAND;
  bench.run(bench.bus.stale_block_ms + bench.bus.poll_interval_ms * 2);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.read_chrono_programs(programs));
}

TEST(the_chrono_programs_are_unread_again_once_the_link_is_down) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.bus.stale_block_ms = 60000;
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  ChronoPrograms programs;
  CHECK(!bench.bus.read_chrono_programs(programs));
}

TEST(the_data_version_changes_only_when_a_value_changes) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.read_only = true;
  bench.run_until_ready();
  const uint32_t version = bench.bus.data_version();
  bench.run(3000);
  CHECK_EQUAL(bench.bus.data_version(), version);
  bench.wire.input[0x000F] = 150;
  bench.run(2000);
  CHECK(bench.bus.data_version() != version);
}

// WRITES

TEST(a_write_is_followed_by_a_read_back_and_confirmed) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(bench.has_sent("011004300001020002", sent_before));
  CHECK(bench.has_sent("010304300001", sent_before));
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(results.ended[0] == WriteResult::CONFIRMED);
  uint16_t value = 0;
  CHECK(bench.bus.read_register(RegisterKind::HOLDING, 0x0430, value));
  CHECK_EQUAL(value, 2);
}

TEST(a_write_goes_out_before_the_rest_of_the_poll_round) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  // Runs to the start of a round, so polls are waiting
  const std::string first_poll = to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x0006, 114));
  while (to_hex(bench.sent.back()) != first_poll) {
    bench.step();
  }
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_registers(0x0430, {3}, bench.now_ms, results.handler());
  bench.run(300);
  CHECK_TEXT(to_hex(bench.sent[sent_before]).substr(0, 18), "011004300001020003");
  CHECK_TEXT(to_hex(bench.sent[sent_before + 1]).substr(0, 12), "010304300001");
}

TEST(a_write_the_stove_does_not_keep_is_not_kept) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.wire.keeps_writes = false;
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NOT_KEPT);
}

TEST(a_write_the_stove_answers_with_an_exception_is_refused) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.wire.refuses_writes = true;
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::REFUSED);
  CHECK(!bench.has_sent("010304300001", sent_before));
}

TEST(a_write_with_no_answer_ends_with_no_answer_and_is_not_sent_again) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.wire.is_silent = true;
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  bench.run(3000);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NO_ANSWER);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
}

TEST(a_write_the_stove_answered_whose_read_back_gets_no_answer_ends_not_read_back) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  for (int steps = 0; steps < 400 && bench.wire.requests_with_function(functions::WRITE_REGISTERS).empty(); steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  // The stove took the write; from here it answers no read of a holding register
  bench.wire.silent_function = functions::READ_HOLDING_REGISTERS;
  bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms + 100);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NOT_READ_BACK);
  CHECK_EQUAL(bench.wire.holding[0x0430], 2);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
}

TEST(a_write_is_not_sent_while_the_link_is_down) {
  SimulatedBench bench;
  bench.wire.is_silent = true;
  bench.run(1000);
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  bench.bus.clear_alarm(bench.now_ms, results.handler());
  bench.bus.run_motor(command_groups::PELLET_LOADING, true, bench.now_ms, results.handler());
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  CHECK_EQUAL(results.ended.size(), 4u);
  for (const WriteResult result : results.ended) {
    CHECK(result == WriteResult::NOT_CONNECTED);
  }
}

TEST(a_bit_write_reads_the_register_and_keeps_its_other_bits) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_register_bits(0x0131, 1 << 2, 1 << 2, bench.now_ms, results.handler());
  bench.run(500);
  CHECK_TEXT(to_hex(bench.sent[sent_before]).substr(0, 12), "010301310001");
  CHECK_TEXT(to_hex(bench.sent[sent_before + 1]).substr(0, 18), "011001310001025024");
  CHECK_TEXT(to_hex(bench.sent[sent_before + 2]).substr(0, 12), "010301310001");
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
  CHECK_EQUAL(bench.wire.holding[0x0131], 0x5024);
}

TEST(a_bit_write_uses_the_value_the_stove_holds_at_that_moment) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  // Changed at the stove after the last poll
  bench.wire.holding[0x0007] = 0x000A;
  Results results;
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  bench.run(500);
  CHECK_EQUAL(bench.wire.holding[0x0007], 0x000B);
}

TEST(a_bit_write_of_the_value_already_held_writes_nothing) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  bench.bus.write_register_bits(0x0007, 1, 0, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::ALREADY_SET);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
}

TEST(clear_alarm_is_confirmed_when_the_stove_echoes_it) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.clear_alarm(bench.now_ms, results.handler());
  bench.run(300);
  CHECK(bench.has_sent("01428011", sent_before));
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
}

TEST(a_clear_and_a_motor_run_answered_from_another_address_are_not_confirmed) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  // The answers keep a valid checksum: only the address is wrong
  bench.wire.answer_address = 2;
  Results results;
  bench.bus.clear_alarm(bench.now_ms, results.handler());
  bench.run(1000);
  bench.bus.run_motor(command_groups::PELLET_FEEDER, true, bench.now_ms, results.handler());
  bench.run(1000);
  CHECK_EQUAL(results.ended.size(), 2u);
  for (const WriteResult result : results.ended) {
    CHECK(result == WriteResult::NO_ANSWER);
  }
}

TEST(a_motor_run_is_confirmed_by_the_full_and_by_the_short_answer) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.run_motor(command_groups::PELLET_LOADING, true, bench.now_ms, results.handler());
  bench.run(300);
  bench.bus.run_motor(command_groups::PELLET_LOADING, false, bench.now_ms, results.handler());
  bench.run(300);
  bench.bus.run_motor(command_groups::FUMES_EXTRACTOR, true, bench.now_ms, results.handler());
  bench.run(300);
  CHECK(bench.has_sent("0143050100000000", sent_before));
  CHECK(bench.has_sent("0143050000000000", sent_before));
  CHECK(bench.has_sent("0143060100000000", sent_before));
  CHECK_EQUAL(results.ended.size(), 3u);
  for (const WriteResult result : results.ended) {
    CHECK(result == WriteResult::CONFIRMED);
  }
}

TEST(a_motor_run_answer_read_in_a_late_loop_is_confirmed) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.run_motor(command_groups::PELLET_FEEDER, true, bench.now_ms, results.handler());
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && !bench.has_sent("014305", sent_before); steps++) {
    bench.step();
  }
  CHECK(bench.has_sent("014305", sent_before));
  // The loop stalls: the answer's bytes are read and the time is checked in the same late loop
  bench.step(bench.bus.answer_timeout_ms + 100);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
}

TEST(a_chrono_program_is_written_then_all_six_are_read_back) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  ChronoProgram program = programs[5];
  program.start_quarter_hours = 0;
  program.stop_quarter_hours = 0x1F;
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_chrono_program(program, bench.now_ms, results.handler());
  bench.run(500);
  CHECK_TEXT(to_hex(bench.sent[sent_before]).substr(0, 22), "0143130505001f123c0100");
  CHECK_TEXT(to_hex(bench.sent[sent_before + 1]), "0143130900fbd1");
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
  CHECK(bench.bus.read_chrono_programs(programs));
  CHECK_EQUAL(programs[5].stop_quarter_hours, 0x1F);
}

TEST(a_chrono_program_the_stove_does_not_take_is_refused) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  ChronoProgram program = programs[0];
  program.start_quarter_hours = 0x1A;
  program.stop_quarter_hours = 0x01;
  Results results;
  bench.bus.write_chrono_program(program, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::REFUSED);
}

TEST(a_chrono_program_the_stove_answers_and_does_not_keep_is_not_kept) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  ChronoProgram program = programs[5];
  program.stop_quarter_hours = 0x1F;
  bench.wire.keeps_writes = false;
  Results results;
  bench.bus.write_chrono_program(program, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NOT_KEPT);
}

TEST(a_chrono_program_whose_read_back_gets_no_answer_is_not_read_back) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  ChronoProgram program = programs[5];
  program.stop_quarter_hours = 0x1F;
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_chrono_program(program, bench.now_ms, results.handler());
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && !bench.has_sent("0143130505", sent_before); steps++) {
    bench.step();
  }
  // The write is answered; the stove answers nothing after it
  bench.wire.is_silent = true;
  bench.run(1000);
  CHECK(bench.has_sent("0143130900", sent_before));
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NOT_READ_BACK);
}

// READ ONLY

TEST(a_read_only_master_refuses_every_write_at_once) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.read_only = true;
  bench.run_until_ready();
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  bench.bus.clear_alarm(bench.now_ms, results.handler());
  bench.bus.run_motor(command_groups::FUMES_EXTRACTOR, true, bench.now_ms, results.handler());
  bench.bus.write_chrono_program(programs[0], bench.now_ms, results.handler());
  CHECK_EQUAL(results.ended.size(), 5u);
  for (const WriteResult result : results.ended) {
    CHECK(result == WriteResult::READ_ONLY);
  }
}

TEST(a_read_only_master_sends_only_reads) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.read_only = true;
  bench.bus.set_board_info(example_board_info());
  bench.bus.board_info_interval_ms = 2000;
  bench.run_until_ready();
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  bench.bus.clear_alarm(bench.now_ms, results.handler());
  bench.run(6000);
  CHECK(bench.sent.size() > 20u);
  for (const Frame &request : bench.sent) {
    const bool is_register_read = request[1] == 0x03 || request[1] == 0x04 || request[1] == 0x41;
    const bool is_chrono_read = request[1] == 0x43 && request[2] == 0x13 && (request[3] == 0x09 || request[3] == 0x02);
    CHECK(is_register_read || is_chrono_read);
  }
}

// BOARD VALUES

TEST(the_board_values_are_sent_in_the_recorded_order_when_the_link_comes_up) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.set_board_info(example_board_info());
  bench.run_until_ready();
  std::vector<std::string> writes;
  for (const Frame &request : bench.sent) {
    const bool is_clock = request[1] == 0x43 && request[3] == 0x0A;
    if (request[1] == functions::WRITE_REGISTERS || is_clock) {
      writes.push_back(to_hex(request));
    }
  }
  CHECK_EQUAL(writes.size(), 5u);
  // 192.0.2.10
  CHECK_TEXT(writes[0], to_hex(with_crc("01102004000204" "c000020a")));
  // "Example WiFi" in 17 registers, zero padded
  CHECK_TEXT(writes[1], to_hex(with_crc("01102024001122" "4578616d706c65205769466900000000000000000000000000000000000000000000")));
  // -52 dBm
  CHECK_TEXT(writes[2], to_hex(with_crc("01102003000102" "ffcc")));
  CHECK_TEXT(writes[3], to_hex(with_crc("0143130a" "6b1dfc22")));
  CHECK_TEXT(writes[4], to_hex(with_crc("01102002000102" "0011")));
  CHECK_EQUAL(bench.wire.clock, 0x6B1DFC22u);
}

TEST(the_board_values_wait_for_wifi) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  bench.bus.set_board_info(example_board_info());
  bench.run(1000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
}

TEST(the_clock_is_left_out_while_it_is_not_set) {
  SimulatedBench bench;
  load_stove_off(bench);
  BoardInfo info = example_board_info();
  info.local_time = 0;
  bench.bus.set_board_info(info);
  bench.run_until_ready();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
  CHECK(!bench.has_sent("0143130a"));
}

TEST(the_board_values_are_sent_again_every_interval) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.set_board_info(example_board_info());
  bench.bus.board_info_interval_ms = 5000;
  bench.run_until_ready();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
  bench.run(5000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 8u);
}

TEST(the_board_values_are_not_sent_when_turned_off) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = false;
  bench.bus.set_board_info(example_board_info());
  bench.run_until_ready();
  bench.run(3000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK(!bench.has_sent("0143130a"));
}

TEST(a_wifi_name_longer_than_its_registers_is_cut) {
  SimulatedBench bench;
  load_stove_off(bench);
  BoardInfo info = example_board_info();
  info.ssid = std::string(40, 'a');
  bench.bus.set_board_info(info);
  bench.run_until_ready();
  std::string expected = "01102024001122";
  for (int index = 0; index < 34; index++) {
    expected += "61";
  }
  CHECK(bench.has_sent(expected));
  CHECK_EQUAL(bench.wire.holding[0x2024 + 16], 0x6161);
}

// CLOCK

TEST(the_clock_goes_alone_once_it_is_set_after_a_board_info_without_it) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  bench.bus.board_info_interval_ms = 5000;
  send_board_info_without_clock(bench);
  bench.bus.set_board_info(example_board_info());
  bench.run(300);
  CHECK_EQUAL(clock_write_count(bench), 1u);
  CHECK(bench.has_sent(to_hex(with_crc("0143130a" "6b1dfc22"))));
  CHECK_EQUAL(bench.wire.clock, 0x6B1DFC22u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
  // Not again before the next board info
  bench.run(1000);
  CHECK_EQUAL(clock_write_count(bench), 1u);
  // Then with every board info
  bench.run(bench.bus.board_info_interval_ms);
  CHECK_EQUAL(clock_write_count(bench), 2u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 8u);
  bench.run(bench.bus.board_info_interval_ms);
  CHECK_EQUAL(clock_write_count(bench), 3u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 12u);
  // Each confirmed clock: one line, then one line of the stove clock registers
  CHECK_EQUAL(log.lines.size(), 6u);
  for (size_t index = 0; index < log.lines.size(); index += 2) {
    CHECK_TEXT(log.lines[index].substr(0, 18), "INFO stove clock s");
    CHECK_TEXT(log.lines[index + 1].substr(0, 20), "INFO input registers");
  }
}

TEST(the_clock_left_out_waits_for_every_board_info_condition) {
  SimulatedBench bench;
  send_board_info_without_clock(bench);
  bench.runs_stove_loop = false;
  bench.bus.set_board_info(example_board_info());
  bench.bus.is_write_allowed = [] { return false; };
  bench.run(1000);
  CHECK_EQUAL(clock_write_count(bench), 0u);
  bench.bus.is_write_allowed = [] { return true; };
  bench.bus.read_only = true;
  bench.run(1000);
  CHECK_EQUAL(clock_write_count(bench), 0u);
  bench.bus.read_only = false;
  bench.bus.sends_board_info = false;
  bench.run(1000);
  CHECK_EQUAL(clock_write_count(bench), 0u);
  bench.bus.sends_board_info = true;
  BoardInfo without_wifi = example_board_info();
  without_wifi.is_wifi_connected = false;
  bench.bus.set_board_info(without_wifi);
  bench.run(1000);
  CHECK_EQUAL(clock_write_count(bench), 0u);
  bench.bus.set_board_info(example_board_info());
  bench.run(1000);
  CHECK_EQUAL(clock_write_count(bench), 1u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
}

TEST(the_clock_left_out_goes_with_the_board_info_when_the_link_comes_back) {
  SimulatedBench bench;
  send_board_info_without_clock(bench);
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  bench.bus.set_board_info(example_board_info());
  bench.run(2000);
  CHECK_EQUAL(clock_write_count(bench), 0u);
  bench.wire.is_silent = false;
  bench.run(4000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(clock_write_count(bench), 1u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 8u);
}

TEST(a_clock_the_stove_confirms_is_logged_with_its_local_time) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  bench.run_until_ready();
  CHECK(!log.lines.empty());
  CHECK_TEXT(log.lines[0], "INFO stove clock set to " + EXAMPLE_LOCAL_TIME);
}

TEST(a_clock_write_with_no_answer_is_logged_as_a_warning) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  // The chrono reads go unanswered too; the register reads keep the link up
  bench.wire.silent_function = functions::COMMAND;
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  bench.run_until_ready();
  bench.run(3000);
  CHECK_EQUAL(clock_write_count(bench), 1u);
  CHECK_EQUAL(log.lines.size(), 1u);
  CHECK_TEXT(log.lines[0], "WARNING stove clock not set to " + EXAMPLE_LOCAL_TIME + ": no answer");
}

TEST(a_clock_write_with_a_wrong_answer_is_logged_as_a_warning) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.wire.refuses_clock = true;
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  bench.run_until_ready();
  bench.run(3000);
  CHECK(!bench.bus.is_clock_confirmed);
  CHECK_EQUAL(log.lines.size(), 1u);
  CHECK_TEXT(log.lines[0], "WARNING stove clock not set to " + EXAMPLE_LOCAL_TIME + ": wrong answer 01 43 41 D1");
}

TEST(a_clock_write_dropped_before_it_went_out_is_logged_as_a_warning) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  // The board info's first write goes out; the writes are blocked before the clock behind it
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX &&
                      bench.wire.requests_with_function(functions::WRITE_REGISTERS).empty();
       steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  bench.runs_stove_loop = false;
  bench.bus.is_write_allowed = [] { return false; };
  bench.run(1000);
  CHECK_EQUAL(clock_write_count(bench), 0u);
  CHECK_EQUAL(log.lines.size(), 1u);
  CHECK_TEXT(log.lines[0], "WARNING stove clock not set to " + EXAMPLE_LOCAL_TIME + ": not sent");
}

TEST(the_stove_clock_registers_are_logged_from_the_first_poll_after_a_confirmed_clock) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && clock_write_count(bench) == 0; steps++) {
    bench.step();
  }
  CHECK_EQUAL(clock_write_count(bench), 1u);
  // The stove's values change once the clock went out: the line shows those, not the ones polled before
  bench.wire.input[0x006E] = 0;
  bench.wire.input[0x006F] = 64;
  bench.wire.input[0x0070] = 36;
  bench.wire.input[0x0071] = 14;
  bench.wire.input[0x0072] = 1159;
  bench.run(1500);
  CHECK_EQUAL(log.lines.size(), 2u);
  CHECK_TEXT(log.lines[0], "INFO stove clock set to " + EXAMPLE_LOCAL_TIME);
  CHECK_TEXT(log.lines[1], "INFO input registers polled after the clock write: 0x006E=0 (0x0000), 0x006F=64 (0x0040), "
                           "0x0070=36 (0x0024), 0x0071=14 (0x000E), 0x0072=1159 (0x0487); " +
                               std::string(bus_profile().stove_clock_note));
  // Once per clock write, not at every poll
  bench.run(3000);
  CHECK_EQUAL(log.lines.size(), 2u);
}

TEST(no_stove_clock_registers_are_logged_after_a_clock_the_stove_did_not_confirm) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.wire.refuses_clock = true;
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  bench.run_until_ready();
  bench.run(3000);
  CHECK_EQUAL(log.lines.size(), 1u);
  CHECK_TEXT(log.lines[0].substr(0, 8), "WARNING ");
}

TEST(the_stove_clock_registers_are_inside_one_poll_block_and_hold_nothing_private) {
  const BusProfile &profile = bus_profile();
  const RegisterBlock &clock = profile.stove_clock_registers;
  if (clock.count == 0) {
    return;
  }
  bool is_in_one_block = false;
  for (size_t index = 0; index < profile.poll_block_count; index++) {
    const RegisterBlock &block = profile.poll_blocks[index];
    is_in_one_block = is_in_one_block || (block.kind == clock.kind && clock.first_register >= block.first_register &&
                                          clock.first_register + clock.count <= block.first_register + block.count);
  }
  CHECK(is_in_one_block);
  CHECK(!overlaps_private_registers(profile, clock.kind, clock.first_register, clock.count));
}
