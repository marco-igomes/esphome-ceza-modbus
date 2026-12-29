// Host tests of ceza-bus.h: the poll round and its pacing, the link state, the register image, writes
// with their read-back, and the board info. The stove is a stand-in from simulated-stove.h.
#include "test-runner.h"
#include "test-support.h"

#include "ceza-bus.h"
#include CEZA_TABLE_HEADER

using namespace ceza_modbus;
using test_support::BOARD_INFO_WRITE_PREFIX_HEX;
using test_support::from_hex;
using test_support::INPUT_POLL_PREFIX_HEX;
using test_support::TARGET_WRITE_PREFIX_HEX;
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
    bus.on_clock_result = [this](bool is_confirmed, const std::string &text) {
      lines.push_back((is_confirmed ? "INFO " : "WARNING ") + text);
    };
    bus.on_stove_clock_read = [this](const std::string &text) { lines.push_back("INFO " + text); };
  }
};

// The most steps a test waits for a frame to go out: 10 s of the bench's clock.
constexpr int FRAME_WAIT_STEPS_MAX = 2000;

// The first poll of a round: the holding registers from 0x0006.
static const std::string FIRST_POLL_HEX =
    to_hex(build_read_request(1, functions::READ_HOLDING_REGISTERS, 0x0006, 114));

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

static bool is_chrono_request(const Frame &request, uint8_t operation) {
  return request[1] == functions::COMMAND && request[2] == command_groups::CLOCK_AND_CHRONO && request[3] == operation;
}

// A request that only reads: registers, limits, the chrono programs or the chrono state.
static bool is_read_request(const Frame &request) {
  const bool is_register_read = request[1] == functions::READ_HOLDING_REGISTERS ||
                                request[1] == functions::READ_INPUT_REGISTERS || request[1] == functions::LIMITS;
  return is_register_read || is_chrono_request(request, chrono_operations::READ_PROGRAMS) ||
         is_chrono_request(request, chrono_operations::READ_STATE);
}

static size_t clock_write_count(const SimulatedBench &bench) {
  size_t count = 0;
  for (const Frame &request : bench.sent) {
    count += is_chrono_request(request, chrono_operations::SET_CLOCK) ? 1 : 0;
  }
  return count;
}

// Sends the board info without the clock: the board has no time yet.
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
  CHECK_EQUAL(bus.answer_gap_ms, 3000u);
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
  bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms + 50);
  CHECK_EQUAL(bench.sent.size(), 2u);
  CHECK_EQUAL(bench.bus.failed_request_count, 1u);
  CHECK_EQUAL(bench.bus.request_count, 2u);
}

// How long the stand-in stove takes to answer in the late-answer tests.
constexpr uint32_t STOVE_ANSWER_MS = 60;
// Answers that come after the request that follows the one they belong to went out.
constexpr uint32_t ANSWERS_LATE_PAST_THE_WAIT_MS[] = {745, 900, 1150};

// Answers every request STOVE_ANSWER_MS after it, and the first one that starts with `late_hex` `late_ms` after
// it. The answers still arrive in the order of their requests.
static void answer_one_request_late(SimulatedBench &bench, const std::string &late_hex, uint32_t late_ms) {
  const std::function<void(const Frame &)> transmit = bench.bus.transmit;
  bench.bus.transmit = [&bench, transmit, late_hex, late_ms, is_late_sent = false](const Frame &request) mutable {
    const bool is_late = !is_late_sent && to_hex(request).starts_with(late_hex);
    is_late_sent = is_late_sent || is_late;
    bench.answer_delay_ms = is_late ? late_ms : STOVE_ANSWER_MS;
    transmit(request);
  };
}

// A write of 0x0008 whose read-back is answered `late_ms` late, then a bit write of 0x0006 asked with it: the
// bit write must read 0x0006 itself, not take the read-back's answer.
static void check_a_late_read_back_is_not_taken_by_the_next_bit_write(uint32_t late_ms) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.wire.holding[0x0006] = 0x0001;
  bench.run_until_ready();
  answer_one_request_late(bench, "010300080001", late_ms);
  Results results;
  bench.bus.write_registers(0x0008, {3}, bench.now_ms, results.handler());
  bench.bus.write_register_bits(0x0006, 1, 0, bench.now_ms, results.handler());
  bench.run(3000);
  CHECK_EQUAL(results.ended.size(), 2u);
  CHECK(results.ended[0] == WriteResult::NOT_READ_BACK);
  CHECK(results.ended[1] == WriteResult::CONFIRMED);
  CHECK_EQUAL(bench.wire.holding[0x0006], 0x0000);
}

// The link-up limits request of block 0x0000 answered `late_ms` late: block 0x0030 must not take its limits.
static void check_a_late_limits_answer_is_not_taken_by_the_next_block(uint32_t late_ms) {
  SimulatedBench bench;
  load_stove_off(bench);
  answer_one_request_late(bench, "014100000030", late_ms);
  bench.run(3000);
  RegisterLimits limits;
  CHECK(bench.bus.read_limits(0x0030, limits));
  CHECK(limits.minimum == 300 && limits.maximum == 2750 && limits.step == 10);
  // Block 0x0000 is asked for again in a later round
  bench.run(3 * bench.bus.poll_interval_ms);
  CHECK(bench.bus.read_limits(0x0000, limits));
  CHECK(limits.minimum == 0 && limits.maximum == 255 && limits.step == 1);
}

TEST(a_late_answer_is_not_taken_as_the_next_answer) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.answer_delay_ms = 600;
  bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms + 200);
  CHECK(bench.sent.size() >= 2u);
  // The late answer came at 600 ms: the next request waited for the line to be silent after it
  CHECK(bench.sent_at_ms[1] >= bench.sent_at_ms[0] + 600 + bench.bus.late_answer_wait_ms);
  CHECK(bench.bus.stray_byte_count > 0u);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  // Later answers land in the input block's poll, which no other answer fits
  for (const uint32_t late_ms : ANSWERS_LATE_PAST_THE_WAIT_MS) {
    check_a_late_read_back_is_not_taken_by_the_next_bit_write(late_ms);
    check_a_late_limits_answer_is_not_taken_by_the_next_block(late_ms);
  }
}

TEST(after_a_request_with_no_answer_the_input_block_is_polled_before_a_waiting_write) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.wire.silent_function = functions::CLEAR_ALARM;
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.clear_alarm(bench.now_ms, results.handler());
  bench.bus.write_registers(0x0008, {3}, bench.now_ms, results.handler());
  bench.run(2000);
  const std::vector<std::string> sent = bench.sent_hex(sent_before);
  CHECK(sent.size() >= 3u);
  CHECK_TEXT(sent[0].substr(0, 4), "0142");
  CHECK_TEXT(sent[1].substr(0, INPUT_POLL_PREFIX_HEX.size()), INPUT_POLL_PREFIX_HEX);
  CHECK_TEXT(sent[2].substr(0, TARGET_WRITE_PREFIX_HEX.size()), TARGET_WRITE_PREFIX_HEX);
  CHECK(results.ended.size() == 2u && results.ended[1] == WriteResult::CONFIRMED);
}

TEST(a_bit_write_that_skips_the_poll_after_no_answer_goes_first_and_the_poll_follows_it) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.wire.holding[0x0007] = 0x0009;
  bench.run_until_ready();
  bench.wire.silent_function = functions::CLEAR_ALARM;
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.clear_alarm(bench.now_ms, results.handler());
  bench.bus.write_register_bits(0x0007, 1, 0, bench.now_ms, results.handler(), true);
  bench.run(2000);
  // The clear, the bit write's read, write and read-back, then the poll
  const std::vector<std::string> sent = bench.sent_hex(sent_before);
  CHECK(sent.size() >= 5u);
  CHECK_TEXT(sent[1].substr(0, 12), "010300070001");
  CHECK_TEXT(sent[2].substr(0, 8), "01100007");
  CHECK_TEXT(sent[3].substr(0, 12), "010300070001");
  CHECK_TEXT(sent[4].substr(0, INPUT_POLL_PREFIX_HEX.size()), INPUT_POLL_PREFIX_HEX);
  CHECK(results.ended.size() == 2u && results.ended[1] == WriteResult::CONFIRMED);
  CHECK_EQUAL(bench.wire.holding[0x0007], 0x0008);
}

TEST(the_input_poll_after_a_request_with_no_answer_is_not_repeated_when_it_gets_no_answer) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  // Only the input registers stop answering: the holding blocks keep the link up past its timeout
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  const size_t sent_before = bench.sent.size();
  bench.run(bench.bus.connection_timeout_ms + 2000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  uint16_t value = 0;
  CHECK(bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x0008, value));
  CHECK(!bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
  // No two input polls in a row
  const std::vector<std::string> sent = bench.sent_hex(sent_before);
  for (size_t index = 1; index < sent.size(); index++) {
    const bool is_input_poll = sent[index].starts_with(INPUT_POLL_PREFIX_HEX);
    const bool was_input_poll = sent[index - 1].starts_with(INPUT_POLL_PREFIX_HEX);
    CHECK(!(is_input_poll && was_input_poll));
  }
}

TEST(a_write_waits_for_one_input_poll_when_the_input_block_was_polled_too_long_ago) {
  for_each_bench_timing([](SimulatedBench &bench) {
    bench.wire.holding[0x0007] = 0x0009;
    const uint32_t since_input_poll_ms = 400;
    // Under since_input_poll_ms, longer than one input poll's exchange at the wire's speed
    const uint32_t short_age_ms = 250;
    // Just after the round's input poll was answered
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    bench.run(since_input_poll_ms);
    // Polled since_input_poll_ms ago, under the age: the write goes first
    size_t sent_before = bench.sent.size();
    Results results;
    bench.bus.write_registers(0x0008, {3}, bench.now_ms, results.handler());
    bench.run(500);
    CHECK_TEXT(bench.sent_hex(sent_before)[0].substr(0, TARGET_WRITE_PREFIX_HEX.size()), TARGET_WRITE_PREFIX_HEX);
    // With an age under since_input_poll_ms, also a stop waits for one input poll, and only one
    bench.bus.input_block_max_age_ms = short_age_ms;
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    bench.run(since_input_poll_ms);
    sent_before = bench.sent.size();
    bench.bus.write_register_bits(0x0007, 1, 0, bench.now_ms, results.handler(), true);
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const std::vector<std::string> sent = bench.sent_hex(sent_before);
    CHECK(sent.size() >= 2u);
    CHECK_TEXT(sent[0].substr(0, INPUT_POLL_PREFIX_HEX.size()), INPUT_POLL_PREFIX_HEX);
    CHECK_TEXT(sent[1].substr(0, 12), "010300070001");
    CHECK(results.ended.size() == 2u && results.ended[1] == WriteResult::CONFIRMED);
    CHECK_EQUAL(bench.wire.holding[0x0007], 0x0008);
  });
}

TEST(a_stream_of_writes_lets_one_input_poll_through_once_the_input_blocks_last_poll_is_older_than_its_age) {
  for_each_bench_timing([](SimulatedBench &bench) {
    const size_t sent_before = bench.sent.size();
    Results results;
    uint16_t value = 0;
    const uint32_t write_interval_ms = 100;
    // Longer than stale_block_ms
    const uint32_t stream_ms = 8000;
    for (uint32_t elapsed_ms = 0; elapsed_ms < stream_ms; elapsed_ms += write_interval_ms) {
      const uint16_t value_written = static_cast<uint16_t>(elapsed_ms / write_interval_ms % 2);
      bench.bus.write_registers(0x0008, {value_written}, bench.now_ms, results.handler());
      bench.run(write_interval_ms);
      CHECK(bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
    }
    // Each input poll at most one exchange past the age after the last
    uint32_t last_poll_ms = 0;
    for (size_t index = sent_before; index < bench.sent.size(); index++) {
      if (to_hex(bench.sent[index]).starts_with(INPUT_POLL_PREFIX_HEX)) {
        CHECK(last_poll_ms == 0 || bench.sent_at_ms[index] - last_poll_ms <=
                                       bench.bus.input_block_max_age_ms + bench.bus.answer_timeout_ms);
        last_poll_ms = bench.sent_at_ms[index];
      }
    }
    CHECK(last_poll_ms != 0);
  });
}

// The start of every holding block's poll.
static const std::string HOLDING_POLL_PREFIX_HEX = "0103";

// The index of the first frame from `first_index` on that starts with these bytes; sent.size() for none.
static size_t first_sent(const SimulatedBench &bench, const std::string &prefix_hex, size_t first_index) {
  const std::vector<std::string> sent = bench.sent_hex(first_index);
  for (size_t index = 0; index < sent.size(); index++) {
    if (sent[index].starts_with(prefix_hex)) {
      return first_index + index;
    }
  }
  return bench.sent.size();
}

// How many poll blocks hold holding registers.
static size_t holding_block_count() {
  const BusProfile &profile = bus_profile();
  size_t count = 0;
  for (size_t index = 0; index < profile.poll_block_count; index++) {
    count += profile.poll_blocks[index].kind == RegisterKind::HOLDING_REGISTER ? 1 : 0;
  }
  return count;
}

TEST(a_holding_block_poll_does_not_count_as_the_input_poll) {
  for_each_bench_timing([](SimulatedBench &bench) {
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    const uint32_t input_poll_ms = bench.now_ms;
    for (size_t polled = 0; polled < holding_block_count(); polled++) {
      run_until_sent(bench, HOLDING_POLL_PREFIX_HEX);
    }
    // Just under the age of the input block's last poll, at the next round's last holding poll
    bench.bus.input_block_max_age_ms = bench.now_ms - input_poll_ms - 1;
    const size_t sent_before = bench.sent.size();
    Results results;
    bench.bus.write_registers(0x0008, {3}, bench.now_ms, results.handler());
    bench.run(500);
    const size_t input_poll = first_sent(bench, INPUT_POLL_PREFIX_HEX, sent_before);
    const size_t write = first_sent(bench, TARGET_WRITE_PREFIX_HEX, sent_before);
    CHECK(write < bench.sent.size());
    CHECK(input_poll < write);
  });
}

TEST(after_a_holding_block_poll_with_no_answer_the_input_block_is_polled_next) {
  for_each_bench_timing([](SimulatedBench &bench) {
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    bench.wire.silent_function = functions::READ_HOLDING_REGISTERS;
    run_until_sent(bench, HOLDING_POLL_PREFIX_HEX);
    const size_t sent_before = bench.sent.size();
    bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms + bench.bus.poll_interval_ms);
    const std::vector<std::string> sent = bench.sent_hex(sent_before);
    CHECK(!sent.empty());
    CHECK_TEXT(sent[0].substr(0, INPUT_POLL_PREFIX_HEX.size()), INPUT_POLL_PREFIX_HEX);
  });
}

TEST(a_write_goes_first_up_to_the_input_block_age_and_waits_for_the_input_poll_one_millisecond_past_it) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    for (const uint32_t past_the_age_ms : {0u, 1u}) {
      SimulatedBench bench;
      start_at_the_wire_speed(bench, stove_delay_ms);
      run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
      const uint32_t input_poll_ms = bench.now_ms;
      for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && !bench.is_answered.back(); steps++) {
        bench.step();
      }
      CHECK(bench.is_answered.back());
      const size_t sent_before = bench.sent.size();
      Results results;
      bench.bus.write_registers(0x0008, {3}, bench.now_ms, results.handler());
      // One bus loop held until the input block's last poll is the age old, or one millisecond more
      bench.step(input_poll_ms + bench.bus.input_block_max_age_ms + past_the_age_ms - bench.now_ms);
      const std::string &expected_hex = past_the_age_ms == 0 ? TARGET_WRITE_PREFIX_HEX : INPUT_POLL_PREFIX_HEX;
      const std::vector<std::string> sent = bench.sent_hex(sent_before);
      CHECK(!sent.empty());
      CHECK_TEXT(sent[0].substr(0, expected_hex.size()), expected_hex);
    }
  }
}

// Longer than command_max_age_ms and input_block_max_age_ms, shorter than stale_block_ms.
constexpr uint32_t HELD_BUS_LOOP_MS = 2500;

TEST(a_bus_loop_held_past_the_input_block_age_expires_a_waiting_write_and_the_next_write_waits_for_the_input_poll) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench bench;
    start_at_the_wire_speed(bench, stove_delay_ms);
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    const size_t sent_before_hold = bench.sent.size();
    Results results;
    bench.bus.write_registers(0x0008, {3}, bench.now_ms, results.handler());
    bench.step(test_support::BOARD_BUS_LOOP_INTERVAL_MS + HELD_BUS_LOOP_MS);
    for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && results.ended.empty(); steps++) {
      bench.step();
    }
    CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::EXPIRED);
    CHECK(first_sent(bench, TARGET_WRITE_PREFIX_HEX, sent_before_hold) == bench.sent.size());
    const size_t sent_before = bench.sent.size();
    bench.bus.write_registers(0x0008, {3}, bench.now_ms, results.handler());
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    const size_t input_poll = first_sent(bench, INPUT_POLL_PREFIX_HEX, sent_before);
    const size_t write = first_sent(bench, TARGET_WRITE_PREFIX_HEX, sent_before);
    CHECK(write < bench.sent.size());
    CHECK(input_poll < write);
    CHECK(results.ended.size() == 2u && results.ended[1] == WriteResult::CONFIRMED);
  }
}

TEST(a_request_waits_until_the_line_is_silent) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.run(bench.bus.poll_interval_ms);
  const size_t sent_before = bench.sent.size();
  // A byte with no request out, such as another master on the wire
  for (uint32_t elapsed = 0; elapsed < 200; elapsed += test_support::STEP_MS) {
    bench.bus.feed_byte(0x55, bench.now_ms);
    bench.step();
  }
  const size_t sent_while_bytes_arrive = bench.sent.size() - sent_before;
  CHECK(sent_while_bytes_arrive <= 1u);
  CHECK(bench.bus.stray_byte_count > 0u);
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

// The silent interval set shorter than the gap, so only the gap holds the next request
TEST(the_next_request_waits_the_request_gap_after_the_end_of_an_answer_with_a_shorter_silent_interval) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.silent_interval_ms = 0;
  bench.answer_delay_ms = 30;
  bench.run(1000);
  CHECK(bench.sent.size() >= 3u);
  for (size_t index = 1; index < bench.sent.size(); index++) {
    CHECK(bench.is_answered[index - 1]);
    const uint32_t answer_end_ms = bench.sent_at_ms[index - 1] + bench.answer_delay_ms;
    CHECK(bench.sent_at_ms[index] >= answer_end_ms + bench.bus.request_gap_ms);
  }
}

TEST(a_new_poll_round_starts_every_poll_interval) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.read_only = true;
  bench.run(3100);
  std::vector<uint32_t> started_at_ms;
  for (size_t index = 0; index < bench.sent.size(); index++) {
    if (to_hex(bench.sent[index]) == FIRST_POLL_HEX) {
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

TEST(a_bus_whose_transmit_was_never_set_sends_nothing_and_never_comes_up) {
  Bus bus(bus_profile());
  uint32_t now_ms = 0;
  while (now_ms < bus.connection_timeout_ms + 1000) {
    now_ms += test_support::STEP_MS;
    bus.loop(now_ms);
  }
  CHECK(bus.request_count > 0u);
  CHECK(bus.failed_request_count > 0u);
  CHECK(!bus.is_connected(now_ms));
  uint16_t value = 0;
  CHECK(!bus.read_register(RegisterKind::INPUT_REGISTER, 0x0000, value));
  Results results;
  CHECK(!bus.write_registers(0x0008, {2}, now_ms, results.handler()));
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NOT_CONNECTED);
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

TEST(a_time_before_the_last_answer_counts_as_connected) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  // A command stamped before the answer that arrived in the same loop
  CHECK(bench.bus.is_connected(bench.now_ms - 2 * bench.bus.poll_interval_ms));
  CHECK(bench.bus.is_connected(bench.now_ms));
}

TEST(the_register_image_is_unread_again_once_the_link_is_down) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  uint16_t value = 0;
  CHECK(!bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
  CHECK(!bench.bus.is_ready());
}

TEST(no_register_of_any_poll_block_reads_once_the_link_is_down) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  const BusProfile &profile = bus_profile();
  uint16_t value = 0;
  for (size_t index = 0; index < profile.poll_block_count; index++) {
    const RegisterBlock &block = profile.poll_blocks[index];
    CHECK(bench.bus.read_register(block.kind, block.first_register, value));
  }
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  for (size_t index = 0; index < profile.poll_block_count; index++) {
    const RegisterBlock &block = profile.poll_blocks[index];
    for (uint16_t offset = 0; offset < block.count; offset++) {
      CHECK(!bench.bus.read_register(block.kind, static_cast<uint16_t>(block.first_register + offset), value));
    }
  }
}

TEST(a_block_not_read_for_the_stale_time_reads_nothing) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  uint16_t value = 0;
  CHECK(bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
  // The input block stops answering; the holding block still answers
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(bench.bus.stale_block_ms + bench.bus.poll_interval_ms * 2);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
  CHECK(bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x0008, value));
}

TEST(the_read_time_of_a_register_is_the_last_good_read_of_its_block_until_it_goes_stale) {
  SimulatedBench bench;
  load_stove_off(bench);
  uint32_t read_ms = 0;
  CHECK(!bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, 0x0013, read_ms));
  bench.run_until_ready();
  CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, 0x0013, read_ms));
  CHECK(read_ms <= bench.now_ms && bench.now_ms - read_ms <= bench.bus.poll_interval_ms * 2);
  // No poll block holds this register
  CHECK(!bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, 0x1000, read_ms));
  // The input block stops answering: its time stays, then the stale block has none
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(test_support::STEP_MS);
  uint32_t last_read_ms = 0;
  CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, 0x0013, last_read_ms));
  bench.run(bench.bus.poll_interval_ms * 2);
  CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, 0x0013, read_ms));
  CHECK_EQUAL(read_ms, last_read_ms);
  bench.run(bench.bus.stale_block_ms);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, 0x0013, read_ms));
}

// Checks that the read time of every poll block that reads is when the bench sent the request of its last
// answered read. Returns how many blocks read.
static size_t check_the_read_time_of_every_block(const SimulatedBench &bench) {
  const BusProfile &profile = bus_profile();
  size_t read_count = 0;
  for (size_t index = 0; index < profile.poll_block_count; index++) {
    const RegisterBlock &block = profile.poll_blocks[index];
    uint32_t read_ms = 0;
    if (!bench.bus.read_time_ms(block.kind, block.first_register, read_ms)) {
      continue;
    }
    uint32_t request_ms = 0;
    CHECK(bench.read_request_ms(block.kind, block.first_register, request_ms));
    CHECK_EQUAL(read_ms, request_ms);
    read_count += 1;
  }
  return read_count;
}

// The request of the chrono programs' read.
static const std::string CHRONO_READ_HEX = "01431309";

TEST(the_read_time_of_a_block_is_when_its_request_went_out) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench bench;
    start_at_the_wire_speed(bench, stove_delay_ms);
    const uint32_t watched_ms = 3 * test_support::POLL_ROUND_WAIT_MS;
    for (uint32_t elapsed_ms = 0; elapsed_ms < watched_ms; elapsed_ms += test_support::BOARD_BUS_LOOP_INTERVAL_MS) {
      bench.step();
      CHECK_EQUAL(check_the_read_time_of_every_block(bench), bus_profile().poll_block_count);
    }
  }
  // Every answer arrives just inside the answer timeout, at the bench's own step and at the board's loop periods
  for (const bool is_at_board_loop_timing : {false, true}) {
    SimulatedBench bench;
    if (is_at_board_loop_timing) {
      bench.use_board_loop_timing(test_support::BOARD_BUS_LOOP_INTERVAL_MS, false);
    }
    load_stove_off(bench);
    bench.run_until_ready();
    bench.answer_delay_ms = test_support::LATE_ANSWER_MS;
    const uint32_t late_from_ms = bench.now_ms;
    for (uint32_t elapsed_ms = 0; elapsed_ms < bench.bus.stale_block_ms; elapsed_ms += bench.bus_loop_interval_ms) {
      bench.step();
      check_the_read_time_of_every_block(bench);
    }
    uint32_t request_ms = 0;
    CHECK(bench.read_request_ms(RegisterKind::INPUT_REGISTER, 0x0013, request_ms));
    CHECK(request_ms >= late_from_ms);
  }
}

// How late the one bus loop held over an answer runs.
constexpr uint32_t HELD_OVER_AN_ANSWER_LATE_MS[] = {300, 3000};

TEST(a_bus_loop_held_late_over_an_answer_keeps_the_read_time_of_its_request) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    for (const uint32_t late_ms : HELD_OVER_AN_ANSWER_LATE_MS) {
      SimulatedBench bench;
      start_at_the_wire_speed(bench, stove_delay_ms);
      run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
      const uint32_t request_ms = bench.now_ms;
      bench.step(test_support::BOARD_BUS_LOOP_INTERVAL_MS + late_ms);
      uint32_t read_ms = 0;
      CHECK(bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, 0x0013, read_ms));
      CHECK_EQUAL(read_ms, request_ms);
      CHECK_EQUAL(check_the_read_time_of_every_block(bench), bus_profile().poll_block_count);
      uint16_t value = 0;
      CHECK(bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
    }
  }
}

TEST(a_block_taken_the_stale_time_after_its_request_reads_nothing) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench bench;
    start_at_the_wire_speed(bench, stove_delay_ms);
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    bench.step(bench.bus.stale_block_ms);
    uint16_t value = 0;
    CHECK(!bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
    CHECK(bench.bus.is_connected(bench.now_ms));
    CHECK_EQUAL(bench.bus.link_loss_count(), 0u);
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    CHECK(bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
    CHECK_EQUAL(check_the_read_time_of_every_block(bench), bus_profile().poll_block_count);
  }
}

TEST(the_chrono_programs_taken_the_stale_time_after_their_request_read_nothing) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench bench;
    start_at_the_wire_speed(bench, stove_delay_ms);
    run_until_sent(bench, CHRONO_READ_HEX);
    bench.step(bench.bus.stale_block_ms);
    ChronoPrograms programs;
    CHECK(!bench.bus.read_chrono_programs(programs));
    CHECK(bench.bus.is_connected(bench.now_ms));
    CHECK_EQUAL(bench.bus.link_loss_count(), 0u);
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    CHECK(bench.bus.read_chrono_programs(programs));
  }
}

TEST(a_bus_loop_held_past_the_link_timeout_brings_the_link_up_with_every_block_unread) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench bench;
    start_at_the_wire_speed(bench, stove_delay_ms);
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    const size_t limits_requests_before = bench.wire.requests_with_function(functions::LIMITS).size();
    bench.step(bench.bus.connection_timeout_ms + 2000);
    CHECK_EQUAL(bench.bus.link_loss_count(), 1u);
    CHECK(bench.bus.is_connected(bench.now_ms));
    CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
    CHECK_EQUAL(bench.bus.answering_start_ms(), bench.now_ms);
    CHECK(!bench.bus.is_ready());
    uint32_t read_ms = 0;
    CHECK(!bench.bus.read_time_ms(RegisterKind::INPUT_REGISTER, 0x0013, read_ms));
    RegisterLimits limits;
    CHECK(!bench.bus.read_limits(bus_profile().limit_blocks[0].first_register, limits));
    bench.run_until_ready();
    CHECK_EQUAL(bench.wire.requests_with_function(functions::LIMITS).size(),
                limits_requests_before + bus_profile().limit_block_count);
    CHECK_EQUAL(check_the_read_time_of_every_block(bench), bus_profile().poll_block_count);
  }
}

TEST(the_stove_starts_answering_at_the_first_answer_after_boot_and_after_a_link_loss) {
  SimulatedBench bench;
  load_stove_off(bench);
  CHECK_EQUAL(bench.bus.answering_start_count(), 0u);
  bench.run_until_connected();
  CHECK_EQUAL(bench.bus.answering_start_count(), 1u);
  CHECK_EQUAL(bench.bus.answering_start_ms(), bench.now_ms);
  const uint32_t first_start_ms = bench.now_ms;
  bench.run_until_ready();
  CHECK_EQUAL(bench.bus.answering_start_ms(), first_start_ms);
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.bus.answering_start_count(), 1u);
  bench.wire.is_silent = false;
  bench.run_until_connected();
  CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
  CHECK_EQUAL(bench.bus.answering_start_ms(), bench.now_ms);
}

TEST(the_stove_starts_answering_again_after_answer_gap_ms_without_a_valid_answer) {
  SimulatedBench probe;
  load_stove_off(probe);
  probe.run_until_ready();
  // From 0, and from a start that puts the silence across the millisecond wrap
  for (const uint32_t start_ms : {0u, UINT32_MAX - 1000 - probe.now_ms}) {
    SimulatedBench bench(start_ms);
    load_stove_off(bench);
    bench.run_until_ready();
    CHECK_EQUAL(bench.bus.answering_start_count(), 1u);
    const uint32_t last_answer_ms = bench.answer_again_after(bench.bus.answer_gap_ms);
    CHECK_EQUAL(bench.now_ms < last_answer_ms, start_ms != 0);
    CHECK(bench.now_ms - last_answer_ms < bench.bus.connection_timeout_ms);
    CHECK_EQUAL(bench.bus.link_loss_count(), 0u);
    CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
    CHECK_EQUAL(bench.bus.answering_start_ms(), bench.now_ms);
  }
}

// Whether the stove starts answering again when it answers after a silence of `silent_ms`, with answer_gap_ms
// at `answer_gap_ms`. `gap_ms`: the time between the valid answers on either side of the silence.
static bool starts_answering_again(uint32_t silent_ms, uint32_t answer_gap_ms, uint32_t &gap_ms) {
  SimulatedBench bench;
  bench.bus.answer_gap_ms = answer_gap_ms;
  load_stove_off(bench);
  bench.run_until_ready();
  const uint32_t starts_before = bench.bus.answering_start_count();
  const uint32_t last_answer_ms = bench.answer_again_after(silent_ms);
  gap_ms = bench.now_ms - last_answer_ms;
  return bench.bus.answering_start_count() != starts_before;
}

TEST(the_stove_starts_answering_again_from_a_gap_of_answer_gap_ms_to_the_millisecond) {
  const uint32_t default_gap_ms = Bus(bus_profile()).answer_gap_ms;
  for (const uint32_t silent_ms : {default_gap_ms - 1000, default_gap_ms, default_gap_ms + 2000}) {
    // The same silence leaves the same gap: the bench runs the same way each time
    uint32_t gap_ms = 0;
    const bool is_start_at_the_default = starts_answering_again(silent_ms, default_gap_ms, gap_ms);
    CHECK_EQUAL(is_start_at_the_default, gap_ms >= default_gap_ms);
    uint32_t same_gap_ms = 0;
    CHECK(starts_answering_again(silent_ms, gap_ms, same_gap_ms));
    CHECK_EQUAL(same_gap_ms, gap_ms);
    CHECK(!starts_answering_again(silent_ms, gap_ms + 1, same_gap_ms));
    CHECK_EQUAL(same_gap_ms, gap_ms);
  }
}

TEST(a_bus_loop_held_for_answer_gap_ms_starts_the_answering_again_with_the_link_up) {
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench bench;
    start_at_the_wire_speed(bench, stove_delay_ms);
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    bench.step(bench.bus.answer_gap_ms);
    CHECK_EQUAL(bench.bus.link_loss_count(), 0u);
    CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
    CHECK_EQUAL(bench.bus.answering_start_ms(), bench.now_ms);
  }
}

TEST(a_stale_block_still_gives_the_last_value_it_held_since_the_link_came_up) {
  SimulatedBench bench;
  load_stove_off(bench);
  uint16_t value = 0;
  CHECK(!bench.bus.read_register_since_link_up(RegisterKind::INPUT_REGISTER, 0x0013, value));
  bench.run_until_ready();
  const uint16_t held = bench.wire.input[0x0013];
  CHECK(bench.bus.read_register_since_link_up(RegisterKind::INPUT_REGISTER, 0x0013, value));
  CHECK_EQUAL(value, held);
  // No poll block holds this register
  CHECK(!bench.bus.read_register_since_link_up(RegisterKind::INPUT_REGISTER, 0x1000, value));
  // The input block stops answering, and the stove changes the register meanwhile
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.wire.input[0x0013] = static_cast<uint16_t>(held + 1);
  bench.run(bench.bus.stale_block_ms + bench.bus.poll_interval_ms * 2);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
  CHECK(bench.bus.read_register_since_link_up(RegisterKind::INPUT_REGISTER, 0x0013, value));
  CHECK_EQUAL(value, held);
  // The next good read replaces it
  bench.wire.silent_function = 0;
  bench.run(bench.bus.poll_interval_ms * 2);
  CHECK(bench.bus.read_register_since_link_up(RegisterKind::INPUT_REGISTER, 0x0013, value));
  CHECK_EQUAL(value, static_cast<uint16_t>(held + 1));
}

TEST(a_link_loss_ends_what_a_block_held_since_the_link_came_up) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  uint16_t value = 0;
  CHECK(bench.bus.read_register_since_link_up(RegisterKind::INPUT_REGISTER, 0x0013, value));
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.read_register_since_link_up(RegisterKind::INPUT_REGISTER, 0x0013, value));
  // The link comes back with the input block unanswered: only the holding blocks were read since
  bench.wire.is_silent = false;
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.run(bench.bus.stale_block_ms + bench.bus.poll_interval_ms * 2);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.read_register_since_link_up(RegisterKind::INPUT_REGISTER, 0x0013, value));
  CHECK(bench.bus.read_register_since_link_up(RegisterKind::HOLDING_REGISTER, 0x0008, value));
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
  CHECK_EQUAL(bench.wire.requests_with_function(functions::LIMITS).size(), 2 * bus_profile().limit_block_count);
}

TEST(a_link_that_times_out_during_a_request_goes_down_before_the_answer_brings_it_back) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  bench.run_until_ready();
  CHECK_EQUAL(clock_write_count(bench), 1u);
  bench.silence_the_stove_in_a_poll_round();
  bench.run_until_a_request_is_out_at_the_link_timeout();
  // A write that waits behind the request on the wire
  Results results;
  CHECK(bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler()));
  bench.run(test_support::LATE_ANSWER_MS - test_support::STEP_MS);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(results.ended[0] == WriteResult::NOT_CONNECTED);
  // The answer arrives: a chrono answer, complete frame_gap_ms after its last byte
  bench.run(test_support::STEP_MS + bench.bus.frame_gap_ms);
  CHECK(bench.bus.is_connected(bench.now_ms));
  bench.run(3000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::LIMITS).size(), 2 * bus_profile().limit_block_count);
  CHECK_EQUAL(clock_write_count(bench), 2u);
  CHECK(!bench.has_sent(TARGET_WRITE_PREFIX_HEX));
  CHECK_EQUAL(results.ended.size(), 1u);
}

TEST(the_limits_read_nothing_after_a_link_loss_until_the_stove_gives_them_again) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  RegisterLimits limits;
  CHECK(bench.bus.read_limits(0x0430, limits));
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.read_limits(0x0430, limits));
  // The stove answers again, but not the limits requests
  bench.wire.is_silent = false;
  bench.wire.silent_function = functions::LIMITS;
  bench.run(3000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.read_limits(0x0430, limits));
  bench.wire.silent_function = 0;
  // One missing block a round
  bench.run((bus_profile().limit_block_count + 1) * bench.bus.poll_interval_ms);
  CHECK(bench.bus.read_limits(0x0430, limits));
}

TEST(one_missing_limit_block_is_asked_for_a_round_in_turn) {
  SimulatedBench bench;
  load_stove_off(bench);
  // The stove never gives its limits
  bench.wire.silent_function = functions::LIMITS;
  const size_t limit_block_count = bus_profile().limit_block_count;
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX &&
                      bench.wire.requests_with_function(functions::LIMITS).size() < limit_block_count;
       steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.wire.requests_with_function(functions::LIMITS).size(), limit_block_count);
  const size_t sent_before = bench.sent.size();
  bench.run(2 * limit_block_count * bench.bus.poll_interval_ms);
  CHECK(bench.bus.is_connected(bench.now_ms));
  // A round starts with its limits request, then the first holding block's poll
  size_t round_count = 0;
  std::vector<uint16_t> asked;
  for (size_t index = sent_before; index < bench.sent.size(); index++) {
    const Frame &request = bench.sent[index];
    round_count += to_hex(request) == FIRST_POLL_HEX ? 1 : 0;
    if (request[1] == functions::LIMITS) {
      asked.push_back(static_cast<uint16_t>(request[2] << 8 | request[3]));
    }
  }
  CHECK(round_count > limit_block_count);
  CHECK(asked.size() == round_count || asked.size() == round_count + 1);
  for (size_t index = 0; index < asked.size(); index++) {
    CHECK_EQUAL(asked[index], bus_profile().limit_blocks[index % limit_block_count].first_register);
  }
}

TEST(the_limits_are_asked_for_again_each_round_until_the_stove_gives_them) {
  SimulatedBench bench;
  load_stove_off(bench);
  // The limits requests sent when the link comes up get no answer
  bench.wire.silent_function = functions::LIMITS;
  const size_t limit_block_count = bus_profile().limit_block_count;
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX &&
                      bench.wire.requests_with_function(functions::LIMITS).size() < limit_block_count;
       steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.wire.requests_with_function(functions::LIMITS).size(), limit_block_count);
  bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms);
  CHECK(bench.bus.is_connected(bench.now_ms));
  RegisterLimits limits;
  CHECK(!bench.bus.read_limits(0x0430, limits));
  bench.wire.silent_function = 0;
  // One missing block a round
  bench.run((limit_block_count + 1) * bench.bus.poll_interval_ms);
  CHECK(bench.bus.read_limits(0x0430, limits));
  // Once given, they are not asked for again
  const size_t limits_requests = bench.wire.requests_with_function(functions::LIMITS).size();
  bench.run(3 * bench.bus.poll_interval_ms);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::LIMITS).size(), limits_requests);
}

// REGISTER IMAGE

TEST(a_polled_register_reads_the_value_the_stove_holds) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  uint16_t value = 0;
  CHECK(bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x0008, value));
  CHECK_EQUAL(value, 22);
  CHECK(bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0013, value));
  CHECK_EQUAL(value, 1);
  CHECK(bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x2002, value));
  CHECK_EQUAL(value, 0x0011);
}

TEST(a_register_outside_the_poll_blocks_is_not_read) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  uint16_t value = 0;
  CHECK(!bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x0000, value));
  CHECK(!bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x1000, value));
  CHECK(!bench.bus.read_register(RegisterKind::INPUT_REGISTER, 0x0074, value));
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

TEST(the_private_registers_are_the_ip_address_the_wifi_name_and_the_password) {
  const BusProfile &profile = bus_profile();
  const BoardInfoRegisters &board_info = profile.board_info;
  const RegisterKind holding = RegisterKind::HOLDING_REGISTER;
  CHECK(overlaps_private_registers(profile, holding, board_info.ip_address_register, 1));
  CHECK(overlaps_private_registers(profile, holding, board_info.ip_address_register + 1, 1));
  CHECK(overlaps_private_registers(profile, holding, board_info.ssid_register + board_info.ssid_register_count - 1, 1));
  CHECK(overlaps_private_registers(profile, holding, board_info.ip_address_register - 1, 2));
  CHECK(!overlaps_private_registers(profile, holding, board_info.ip_address_register + 2, 1));
  CHECK(!overlaps_private_registers(profile, holding, board_info.ssid_register + board_info.ssid_register_count, 1));
  CHECK(!overlaps_private_registers(profile, holding, board_info.signal_register, 1));
  const RegisterBlock &password = profile.password_registers;
  CHECK(overlaps_private_registers(profile, password.kind, password.first_register, 1));
  CHECK(overlaps_private_registers(profile, password.kind, password.first_register + password.count - 1, 1));
  CHECK(!overlaps_private_registers(profile, password.kind, password.first_register + password.count, 1));
  // The same address of the other kind holds nothing private
  const RegisterKind other = password.kind == holding ? RegisterKind::INPUT_REGISTER : holding;
  CHECK(!overlaps_private_registers(profile, other, password.first_register, password.count));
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
  CHECK(bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x0430, value));
  CHECK_EQUAL(value, 2);
}

TEST(a_write_goes_out_before_the_rest_of_the_poll_round) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  // Runs to the start of a round, so polls are waiting
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && to_hex(bench.sent.back()) != FIRST_POLL_HEX; steps++) {
    bench.step();
  }
  CHECK_TEXT(to_hex(bench.sent.back()), FIRST_POLL_HEX);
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

TEST(a_write_that_waited_too_long_ends_unsent) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  // The stove stops answering: the write waits behind the request in flight, longer than its age allows
  bench.wire.is_silent = true;
  bench.bus.command_max_age_ms = bench.bus.answer_timeout_ms / 2;
  bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  bench.step();
  bench.bus.write_registers(0x0009, {2}, bench.now_ms, results.handler());
  bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms + 100);
  CHECK_EQUAL(results.ended.size(), 2u);
  CHECK(results.ended[0] == WriteResult::NO_ANSWER);
  CHECK(results.ended[1] == WriteResult::EXPIRED);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
}

TEST(a_write_with_an_empty_handler_is_refused_at_once_and_nothing_is_sent) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  ChronoProgram program = programs[5];
  program.stop_quarter_hours = 0x1F;
  const uint16_t held = bench.wire.holding[0x0430];
  const size_t sent_before = bench.sent.size();
  CHECK(!bench.bus.write_registers(0x0430, {static_cast<uint16_t>(held + 1)}, bench.now_ms, WriteHandler()));
  CHECK(!bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, WriteHandler()));
  CHECK(!bench.bus.clear_alarm(bench.now_ms, WriteHandler()));
  CHECK(!bench.bus.run_motor(command_groups::FUMES_EXTRACTOR, true, bench.now_ms, WriteHandler()));
  CHECK(!bench.bus.write_chrono_program(program, bench.now_ms, WriteHandler()));
  CHECK(!bench.bus.has_waiting_write(0x0430));
  CHECK(!bench.bus.has_waiting_write(0x0007));
  bench.run(test_support::POLL_ROUND_WAIT_MS);
  for (size_t index = sent_before; index < bench.sent.size(); index++) {
    const Frame &request = bench.sent[index];
    CHECK(is_read_request(request));
  }
  CHECK_EQUAL(bench.wire.holding[0x0430], held);
  // Refused before the other checks: a read-only master calls no handler either
  bench.bus.read_only = true;
  CHECK(!bench.bus.write_registers(0x0430, {2}, bench.now_ms, WriteHandler()));
  // The next write with a handler goes out and is confirmed
  bench.bus.read_only = false;
  Results results;
  CHECK(bench.bus.write_registers(0x0430, {static_cast<uint16_t>(held + 1)}, bench.now_ms, results.handler()));
  bench.run(test_support::POLL_ROUND_WAIT_MS);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
}

TEST(a_write_held_past_the_default_age_ends_unsent) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  CHECK_EQUAL(bench.bus.command_max_age_ms, 2000u);
  // The stove stops answering: each write holds the line for the answer timeout and the late-answer wait
  bench.wire.is_silent = true;
  const uint32_t asked_ms = bench.now_ms;
  Results results;
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(static_cast<uint16_t>(0x0008 + index), {2}, bench.now_ms, results.handler());
  }
  bench.run(bench.bus.max_waiting_writes * (bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms));
  CHECK_EQUAL(results.ended.size(), bench.bus.max_waiting_writes);
  CHECK(results.ended.back() == WriteResult::EXPIRED);
  for (size_t index = 0; index < bench.sent.size(); index++) {
    if (bench.sent[index][1] == functions::WRITE_REGISTERS) {
      CHECK(bench.sent_at_ms[index] - asked_ms <= bench.bus.command_max_age_ms);
    }
  }
}

TEST(a_write_that_waited_the_default_age_is_sent_and_one_a_millisecond_older_is_not) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  CHECK_EQUAL(bench.bus.command_max_age_ms, 2000u);
  // No new poll round: the line is free at every bus loop
  bench.bus.poll_interval_ms = 60000;
  bench.run(1000);
  Results results;
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  // Asked for so that it has waited 2000 ms at the next bus loop
  bench.bus.write_registers(0x0008, {2}, bench.now_ms + test_support::STEP_MS - bench.bus.command_max_age_ms,
                            results.handler());
  bench.step();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before + 1);
  bench.run(1000);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
  // 2001 ms at the next bus loop
  bench.bus.write_registers(0x0009, {2}, bench.now_ms + test_support::STEP_MS - bench.bus.command_max_age_ms - 1,
                            results.handler());
  bench.step();
  CHECK(results.ended.size() == 2u && results.ended[1] == WriteResult::EXPIRED);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before + 1);
}

TEST(a_write_that_waited_the_default_age_across_the_millisecond_wrap_is_sent_and_one_a_millisecond_older_is_not) {
  // The bench's own step; the board's periods; the board's periods with the bus loop across the wrap held late
  enum class Timing { BENCH_STEP, BOARD, BOARD_WITH_HELD_LOOP };
  for (const Timing timing : {Timing::BENCH_STEP, Timing::BOARD, Timing::BOARD_WITH_HELD_LOOP}) {
    SimulatedBench bench(UINT32_MAX - 20000);
    if (timing != Timing::BENCH_STEP) {
      bench.use_board_loop_timing(test_support::BOARD_BUS_LOOP_INTERVAL_MS, false);
    }
    load_stove_off(bench);
    bench.run_until_ready();
    CHECK_EQUAL(bench.bus.command_max_age_ms, 2000u);
    bench.run(UINT32_MAX - bench.now_ms - 500);
    // No new poll round: the line is free at every bus loop, and no answer is on its way at the wrap
    bench.bus.poll_interval_ms = 60000;
    if (timing == Timing::BOARD_WITH_HELD_LOOP) {
      bench.step(600);
      // The rest of the poll round the held loop found on the line
      bench.run(300);
    } else {
      bench.run(600);
    }
    Results results;
    const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
    // Asked for before the wrap so that it has waited 2001 ms at the next bus loop, after the wrap
    const uint32_t older_asked_ms = bench.now_ms + bench.bus_loop_interval_ms - bench.bus.command_max_age_ms - 1;
    CHECK(older_asked_ms > bench.now_ms);
    bench.bus.write_registers(0x0009, {2}, older_asked_ms, results.handler());
    bench.step();
    CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::EXPIRED);
    CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
    // Also asked for before the wrap, so that it has waited 2000 ms at the next bus loop
    const uint32_t asked_ms = bench.now_ms + bench.bus_loop_interval_ms - bench.bus.command_max_age_ms;
    CHECK(asked_ms > bench.now_ms);
    bench.bus.write_registers(0x0008, {2}, asked_ms, results.handler());
    bench.step();
    CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before + 1);
    bench.run(1000);
    CHECK(results.ended.size() == 2u && results.ended[1] == WriteResult::CONFIRMED);
  }
}

TEST(a_write_asked_for_again_from_the_handler_of_an_expired_one_is_sent) {
  constexpr size_t ASKS_AGAIN_MAX = 3;
  for (const uint32_t stove_delay_ms : test_support::STOVE_ANSWER_DELAYS_MS) {
    SimulatedBench bench;
    start_at_the_wire_speed(bench, stove_delay_ms);
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    Results results;
    size_t asks_again = 0;
    WriteHandler ask_again_when_expired = [&](WriteResult result) {
      results.ended.push_back(result);
      if (result == WriteResult::EXPIRED && asks_again < ASKS_AGAIN_MAX) {
        asks_again += 1;
        // A clock read in the handler is past the now_ms the bus loop was given
        bench.bus.write_registers(0x0008, {3}, bench.now_ms + 1, ask_again_when_expired);
      }
    };
    bench.bus.write_registers(0x0008, {3}, bench.now_ms, ask_again_when_expired);
    bench.step(test_support::BOARD_BUS_LOOP_INTERVAL_MS + HELD_BUS_LOOP_MS);
    for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && results.ended.empty(); steps++) {
      bench.step();
    }
    CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::EXPIRED);
    bench.run(test_support::POLL_ROUND_WAIT_MS);
    CHECK(results.ended.size() == 2u && results.ended[1] == WriteResult::CONFIRMED);
  }
}

// One kind of stop: how the bus is asked for it at `asked_ms`, and the start of its first request. With `is_stop`
// false it asks for the same write as any other write.
struct BusStop {
  bool (*ask)(SimulatedBench &bench, uint32_t asked_ms, const WriteHandler &on_done, bool is_stop);
  const char *first_request_prefix_hex;
};

static const BusStop BUS_STOPS[] = {
    {[](SimulatedBench &bench, uint32_t asked_ms, const WriteHandler &on_done, bool is_stop) {
       return bench.bus.write_register_bits(0x0007, 1, 0, asked_ms, on_done, is_stop);
     },
     "010300070001"},
    {[](SimulatedBench &bench, uint32_t asked_ms, const WriteHandler &on_done, bool is_stop) {
       return bench.bus.write_registers(0x0008, {2}, asked_ms, on_done, is_stop);
     },
     "01100008"},
};

// A ready bench whose stand-in stove keeps bit 0 of 0x0007 on, with no poll round and no input poll: its line is
// free at every bus loop.
static void free_the_line_with_the_power_bit_on(SimulatedBench &bench) {
  load_stove_off(bench);
  bench.wire.holding[0x0007] = 0x0009;
  bench.run_until_ready();
  bench.bus.poll_interval_ms = 60000;
  bench.bus.input_block_max_age_ms = 60000;
  bench.run(1000);
}

TEST(a_stop_that_waited_longer_than_the_default_age_is_sent_and_any_other_write_ends_unsent) {
  for (const BusStop &stop : BUS_STOPS) {
    for (const bool is_stop : {false, true}) {
      SimulatedBench bench;
      free_the_line_with_the_power_bit_on(bench);
      CHECK_EQUAL(bench.bus.command_max_age_ms, 2000u);
      Results results;
      const size_t sent_before = bench.sent.size();
      // 2001 ms at the next bus loop
      const uint32_t asked_ms = bench.now_ms + test_support::STEP_MS - bench.bus.command_max_age_ms - 1;
      CHECK(stop.ask(bench, asked_ms, results.handler(), is_stop));
      bench.step();
      if (!is_stop) {
        CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::EXPIRED);
        CHECK_EQUAL(bench.sent.size(), sent_before);
        continue;
      }
      CHECK(bench.has_sent(stop.first_request_prefix_hex, sent_before));
      bench.run(1000);
      CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
    }
  }
}

TEST(the_write_of_a_stop_whose_read_went_out_at_the_default_age_is_sent_and_that_of_any_other_bit_write_is_not) {
  for (const bool is_stop : {false, true}) {
    SimulatedBench bench;
    free_the_line_with_the_power_bit_on(bench);
    CHECK_EQUAL(bench.bus.command_max_age_ms, 2000u);
    Results results;
    const size_t sent_before = bench.sent.size();
    const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
    // 2000 ms at the next bus loop: the read goes, the write's turn comes after its answer
    const uint32_t asked_ms = bench.now_ms + test_support::STEP_MS - bench.bus.command_max_age_ms;
    CHECK(bench.bus.write_register_bits(0x0007, 1, 0, asked_ms, results.handler(), is_stop));
    bench.step();
    CHECK(bench.has_sent("010300070001", sent_before));
    bench.run(1000);
    CHECK_EQUAL(results.ended.size(), 1u);
    CHECK(results.ended[0] == (is_stop ? WriteResult::CONFIRMED : WriteResult::EXPIRED));
    CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(),
                writes_before + (is_stop ? 1u : 0u));
    CHECK_EQUAL(bench.wire.holding[0x0007], is_stop ? 0x0008 : 0x0009);
  }
}

// Writes that carry what held when they were asked for: a motor run stop, checked then, and a chrono program write,
// the whole program as read then.
TEST(a_run_stop_or_a_chrono_write_that_waited_longer_than_the_default_age_ends_unsent) {
  using AskAt = bool (*)(SimulatedBench &bench, uint32_t asked_ms, const WriteHandler &on_done);
  const AskAt asks[] = {
      [](SimulatedBench &bench, uint32_t asked_ms, const WriteHandler &on_done) {
        return bench.bus.run_motor(command_groups::PELLET_FEEDER, false, asked_ms, on_done);
      },
      [](SimulatedBench &bench, uint32_t asked_ms, const WriteHandler &on_done) {
        ChronoPrograms programs;
        CHECK(bench.bus.read_chrono_programs(programs));
        ChronoProgram program = programs[5];
        program.stop_quarter_hours = 0x1F;
        return bench.bus.write_chrono_program(program, asked_ms, on_done);
      },
  };
  for (const AskAt ask : asks) {
    SimulatedBench bench;
    free_the_line_with_the_power_bit_on(bench);
    CHECK_EQUAL(bench.bus.command_max_age_ms, 2000u);
    Results results;
    const size_t sent_before = bench.sent.size();
    // 2001 ms at the next bus loop
    const uint32_t asked_ms = bench.now_ms + test_support::STEP_MS - bench.bus.command_max_age_ms - 1;
    CHECK(ask(bench, asked_ms, results.handler()));
    bench.step();
    CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::EXPIRED);
    CHECK_EQUAL(bench.sent.size(), sent_before);
  }
}

TEST(a_write_past_the_most_waiting_ends_busy) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  for (size_t index = 0; index <= bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  }
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(results.ended[0] == WriteResult::BUSY);
}

TEST(stops_are_taken_past_the_most_waiting_until_twice_as_many_wait) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  }
  CHECK(!bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler()));
  CHECK_EQUAL(results.ended.size(), 1u);
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    CHECK(bench.bus.write_register_bits(0x0007, 1, 0, bench.now_ms, results.handler(), true));
  }
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(!bench.bus.run_motor(command_groups::PELLET_FEEDER, false, bench.now_ms, results.handler()));
  CHECK_EQUAL(results.ended.size(), 2u);
  CHECK(results.ended[0] == WriteResult::BUSY);
  CHECK(results.ended[1] == WriteResult::BUSY);
}

TEST(only_stops_fill_the_places_past_the_most_waiting) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  for (size_t index = 0; index < 2 * bench.bus.max_waiting_writes; index++) {
    CHECK(bench.bus.write_register_bits(0x0007, 1, 0, bench.now_ms, results.handler(), true));
  }
  CHECK(!bench.bus.write_register_bits(0x0007, 1, 0, bench.now_ms, results.handler(), true));
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(results.ended[0] == WriteResult::BUSY);
}

TEST(a_motor_run_stop_past_the_most_waiting_is_taken) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  for (size_t index = 0; index < bench.bus.max_waiting_writes; index++) {
    bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  }
  CHECK(!bench.bus.run_motor(command_groups::PELLET_FEEDER, true, bench.now_ms, results.handler()));
  CHECK(bench.bus.run_motor(command_groups::PELLET_FEEDER, false, bench.now_ms, results.handler()));
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(results.ended[0] == WriteResult::BUSY);
}

TEST(every_waiting_write_ends_when_the_link_goes_down) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.bus.command_max_age_ms = bench.bus.connection_timeout_ms * 2;
  Results results;
  bench.wire.is_silent = true;
  // The link goes down while the first write, or a poll, is in flight
  bench.run(bench.bus.connection_timeout_ms - bench.bus.answer_timeout_ms / 2);
  bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  bench.bus.write_registers(0x0009, {2}, bench.now_ms, results.handler());
  bench.bus.write_registers(0x000A, {2}, bench.now_ms, results.handler());
  bench.run(2000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(results.ended.size(), 3u);
  for (const WriteResult result : results.ended) {
    CHECK(result == WriteResult::NOT_CONNECTED || result == WriteResult::NO_ANSWER);
  }
  CHECK(results.ended.back() == WriteResult::NOT_CONNECTED);
  const size_t writes_before_reconnect = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  CHECK(writes_before_reconnect <= 1u);
  bench.wire.is_silent = false;
  bench.run(bench.bus.connection_timeout_ms);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before_reconnect);
  CHECK_EQUAL(results.ended.size(), 3u);
}

TEST(a_write_on_the_wire_when_the_link_times_out_is_read_back_and_ends_once) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.silence_the_stove_in_a_poll_round();
  bench.run_until_a_write_taken_now_is_out_at_the_link_timeout();
  Results results;
  CHECK(bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler()));
  bench.run_until_a_request_is_out_at_the_link_timeout();
  CHECK(bench.has_sent(TARGET_WRITE_PREFIX_HEX, bench.sent.size() - 1));
  bench.run(test_support::LATE_ANSWER_MS - test_support::STEP_MS);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK(results.ended.empty());
  bench.run(1000);
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(results.ended[0] == WriteResult::CONFIRMED);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
}

TEST(a_bit_write_whose_read_is_answered_after_the_link_timed_out_writes_nothing) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.silence_the_stove_in_a_poll_round();
  bench.run_until_a_write_taken_now_is_out_at_the_link_timeout();
  Results results;
  CHECK(bench.bus.write_register_bits(0x0007, 0x0001, 0x0001, bench.now_ms, results.handler()));
  bench.run_until_a_request_is_out_at_the_link_timeout();
  CHECK(bench.has_sent("010300070001", bench.sent.size() - 1));
  bench.run(test_support::LATE_ANSWER_MS - test_support::STEP_MS);
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK(results.ended.empty());
  // The answer brings the link back: the write that would follow it is not sent
  bench.step();
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(results.ended[0] == WriteResult::NOT_CONNECTED);
  bench.run(3000);
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(bench.wire.requests_with_function(functions::WRITE_REGISTERS).empty());
}

TEST(a_write_counts_as_waiting_while_it_is_on_the_wire) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.answer_delay_ms = 300;
  Results results;
  bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  run_until_sent(bench, TARGET_WRITE_PREFIX_HEX);
  CHECK(results.ended.empty());
  CHECK(bench.bus.has_waiting_write(0x0008));
  CHECK(!bench.bus.has_waiting_write(0x0009));
  bench.run(2000);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
  CHECK(!bench.bus.has_waiting_write(0x0008));
}

TEST(a_write_to_a_register_counts_as_waiting_until_its_read_back_ends) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  CHECK(!bench.bus.has_waiting_write(0x0008));
  bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  CHECK(bench.bus.has_waiting_write(0x0008));
  CHECK(!bench.bus.has_waiting_write(0x0009));
  bench.run(1000);
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(!bench.bus.has_waiting_write(0x0008));
}

TEST(a_bit_write_counts_as_waiting_from_its_first_read) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  CHECK(bench.bus.has_waiting_write(0x0007));
  CHECK(!bench.bus.has_waiting_write(0x0008));
  bench.run(1000);
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(!bench.bus.has_waiting_write(0x0007));
}

// Steps the bench until the write's handler is called; the write must count as unfinished before each step.
static void check_unfinished_until_it_ends(SimulatedBench &bench, const Results &results) {
  size_t finished_steps = 0;
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && results.ended.empty(); steps++) {
    finished_steps += bench.bus.has_unfinished_write() ? 0 : 1;
    bench.step();
  }
  CHECK_EQUAL(finished_steps, 0u);
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(!bench.bus.has_unfinished_write());
}

TEST(a_register_write_is_unfinished_until_its_read_back_ends) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  CHECK(!bench.bus.has_unfinished_write());
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  check_unfinished_until_it_ends(bench, results);
  CHECK(bench.has_sent("010300080001", sent_before));
  CHECK(results.ended[0] == WriteResult::CONFIRMED);
}

TEST(a_chrono_write_is_unfinished_until_its_read_back_ends) {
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
  check_unfinished_until_it_ends(bench, results);
  CHECK(bench.has_sent("0143130900", sent_before));
  CHECK(results.ended[0] == WriteResult::CONFIRMED);
}

TEST(a_poll_is_no_unfinished_write) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  // From the first request: the poll rounds, the limits, the board info and the clock
  size_t unfinished_steps = 0;
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX; steps++) {
    bench.step();
    unfinished_steps += bench.bus.has_unfinished_write() ? 1 : 0;
  }
  CHECK_EQUAL(unfinished_steps, 0u);
  CHECK(bench.bus.is_ready());
  CHECK_EQUAL(bench.wire.requests_with_function(functions::LIMITS).size(), bus_profile().limit_block_count);
  CHECK(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size() >= 4u);
  CHECK(clock_write_count(bench) >= 1u);
}

TEST(a_read_back_is_not_stored_in_a_block_that_reads_nothing) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  const uint16_t polled = bench.wire.holding[0x0430];
  // Without 0x0401 the stand-in answers the block 0x0400 to 0x0443 with an exception
  bench.wire.holding.erase(0x0401);
  bench.run(bench.bus.stale_block_ms + bench.bus.poll_interval_ms * 2);
  uint16_t value = 0;
  CHECK(!bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x0430, value));
  Results results;
  bench.bus.write_registers(0x0430, {static_cast<uint16_t>(polled + 1)}, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
  CHECK(!bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x0430, value));
  CHECK(bench.bus.read_register_since_link_up(RegisterKind::HOLDING_REGISTER, 0x0430, value));
  CHECK_EQUAL(value, polled);
}

TEST(a_write_is_not_sent_while_the_link_is_down) {
  SimulatedBench bench;
  bench.wire.is_silent = true;
  bench.run(1000);
  Results results;
  bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler());
  bench.bus.clear_alarm(bench.now_ms, results.handler());
  bench.bus.run_motor(command_groups::PELLET_FEEDER, true, bench.now_ms, results.handler());
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  CHECK_EQUAL(results.ended.size(), 4u);
  for (const WriteResult result : results.ended) {
    CHECK(result == WriteResult::NOT_CONNECTED);
  }
}

TEST(a_write_is_not_taken_while_writes_are_blocked) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.bus.is_write_allowed = [] { return false; };
  Results results;
  CHECK(!bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler()));
  CHECK(!bench.bus.clear_alarm(bench.now_ms, results.handler()));
  CHECK(!bench.bus.run_motor(command_groups::PELLET_FEEDER, true, bench.now_ms, results.handler()));
  CHECK(!bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler()));
  CHECK_EQUAL(results.ended.size(), 4u);
  for (const WriteResult result : results.ended) {
    CHECK(result == WriteResult::BLOCKED);
  }
  bench.run(1000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
}

TEST(a_write_taken_before_writes_were_blocked_is_not_sent) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.runs_stove_loop = false;
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  Results results;
  CHECK(bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler()));
  bench.bus.is_write_allowed = [] { return false; };
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::BLOCKED);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
}

TEST(a_master_with_no_write_check_takes_no_write_and_sends_no_board_info) {
  const Bus bus(bus_profile());
  CHECK(!bus.is_write_allowed);
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.is_write_allowed = nullptr;
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  bench.run_until_ready();
  Results results;
  CHECK(!bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler()));
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::BLOCKED);
  bench.run(2000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(clock_write_count(bench), 0u);
}

TEST(a_write_taken_before_the_master_was_set_to_read_only_is_not_sent) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  Results results;
  CHECK(bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler()));
  bench.bus.read_only = true;
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::READ_ONLY);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), writes_before);
}

TEST(a_write_the_master_takes_says_so) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  CHECK(bench.bus.write_registers(0x0430, {2}, bench.now_ms, results.handler()));
  CHECK_EQUAL(results.ended.size(), 0u);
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
  bench.bus.run_motor(command_groups::PELLET_FEEDER, true, bench.now_ms, results.handler());
  bench.run(300);
  bench.bus.run_motor(command_groups::PELLET_FEEDER, false, bench.now_ms, results.handler());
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

TEST(a_chrono_program_with_no_answer_ends_with_no_answer) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  ChronoProgram program = programs[5];
  program.stop_quarter_hours = 0x1F;
  // The register reads keep the link up
  bench.wire.silent_function = functions::COMMAND;
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_chrono_program(program, bench.now_ms, results.handler());
  bench.run(1000);
  CHECK(bench.has_sent("0143130505001f", sent_before));
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NO_ANSWER);
}

// DROPPED BIT WRITES

// The read of holding register 0x0007 alone, which begins a bit write to it, and the start of a write to it.
static const std::string BIT_REGISTER_READ_HEX = "010300070001";
static const std::string BIT_REGISTER_WRITE_HEX = "011000070001";

TEST(dropping_bit_writes_ends_only_the_waiting_ones_of_that_register_mask_and_bits) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results dropped;
  Results other_bit;
  Results other_value;
  Results other_register;
  Results whole_register;
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, dropped.handler());
  bench.bus.write_register_bits(0x0007, 2, 2, bench.now_ms, other_bit.handler());
  bench.bus.write_register_bits(0x0007, 1, 0, bench.now_ms, other_value.handler());
  bench.bus.write_register_bits(0x0006, 1, 1, bench.now_ms, other_register.handler());
  bench.bus.write_registers(0x0007, {0x0008}, bench.now_ms, whole_register.handler());
  // A mask of 0 names no bit write
  bench.bus.drop_unsent_bit_writes(0x0007, 0, 0);
  CHECK(dropped.ended.empty());
  // The bits outside the mask do not count
  bench.bus.drop_unsent_bit_writes(0x0007, 1, 3);
  CHECK(dropped.ended.size() == 1u && dropped.ended[0] == WriteResult::DROPPED);
  CHECK(other_bit.ended.empty() && other_value.ended.empty() && other_register.ended.empty());
  bench.run(2000);
  CHECK_EQUAL(dropped.ended.size(), 1u);
  CHECK(other_bit.ended.size() == 1u && other_bit.ended[0] == WriteResult::CONFIRMED);
  CHECK(other_value.ended.size() == 1u && other_value.ended[0] == WriteResult::ALREADY_SET);
  CHECK(other_register.ended.size() == 1u && other_register.ended[0] == WriteResult::CONFIRMED);
  CHECK(whole_register.ended.size() == 1u && whole_register.ended[0] == WriteResult::CONFIRMED);
  CHECK_EQUAL(bench.wire.holding[0x0007] & 1, 0);
}

TEST(dropping_bit_writes_ends_one_whose_first_read_is_on_the_wire_once_its_answer_is_in) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  run_until_sent(bench, BIT_REGISTER_READ_HEX);
  bench.bus.drop_unsent_bit_writes(0x0007, 2, 2);
  bench.bus.drop_unsent_bit_writes(0x0007, 1, 1);
  CHECK(results.ended.empty());
  bench.step();
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::DROPPED);
  bench.run(1000);
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(bench.wire.requests_with_function(functions::WRITE_REGISTERS).empty());
}

TEST(dropping_bit_writes_ends_one_whose_first_read_gets_no_answer_once) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  bench.wire.is_silent = true;
  run_until_sent(bench, BIT_REGISTER_READ_HEX);
  const size_t read_index = bench.sent.size() - 1;
  bench.bus.drop_unsent_bit_writes(0x0007, 1, 1);
  bench.run(bench.bus.answer_timeout_ms + bench.bus.late_answer_wait_ms + 50);
  CHECK(!bench.is_answered[read_index]);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::DROPPED);
  CHECK(bench.wire.requests_with_function(functions::WRITE_REGISTERS).empty());
}

TEST(dropping_bit_writes_ends_one_whose_first_read_is_on_the_wire_at_a_link_loss_once) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results dropped;
  Results waiting;
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, dropped.handler());
  bench.wire.is_silent = true;
  run_until_sent(bench, BIT_REGISTER_READ_HEX);
  bench.bus.write_register_bits(0x0006, 1, 1, bench.now_ms, waiting.handler());
  bench.bus.drop_unsent_bit_writes(0x0007, 1, 1);
  bench.step(bench.bus.connection_timeout_ms + 2000);
  CHECK_EQUAL(bench.bus.link_loss_count(), 1u);
  CHECK(dropped.ended.size() == 1u && dropped.ended[0] == WriteResult::DROPPED);
  CHECK(waiting.ended.size() == 1u && waiting.ended[0] == WriteResult::NOT_CONNECTED);
  bench.run(1000);
  CHECK_EQUAL(dropped.ended.size(), 1u);
  CHECK(bench.wire.requests_with_function(functions::WRITE_REGISTERS).empty());
}

TEST(dropping_bit_writes_ends_one_whose_write_waits_after_its_read) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  run_until_sent(bench, BIT_REGISTER_READ_HEX);
  // The read is answered; the write waits the gap between requests
  bench.step();
  CHECK(bench.is_answered.back());
  CHECK(results.ended.empty());
  bench.bus.drop_unsent_bit_writes(0x0007, 1, 1);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::DROPPED);
  bench.run(1000);
  CHECK_EQUAL(results.ended.size(), 1u);
  CHECK(bench.wire.requests_with_function(functions::WRITE_REGISTERS).empty());
}

TEST(dropping_bit_writes_leaves_one_whose_write_went_out_and_its_read_back) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  Results results;
  bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler());
  run_until_sent(bench, BIT_REGISTER_WRITE_HEX);
  bench.bus.drop_unsent_bit_writes(0x0007, 1, 1);
  // The write is answered; its read-back waits
  bench.step();
  bench.bus.drop_unsent_bit_writes(0x0007, 1, 1);
  bench.run(1000);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::CONFIRMED);
  CHECK_EQUAL(bench.wire.holding[0x0007] & 1, 1);
}

// STARTS

// One kind of write: whether the bus takes it as a start, how it asks for it, the start of its first request, and
// how it ends once sent to the stand-in stove off with no alarm.
struct BusWrite {
  bool is_start;
  bool (*ask)(SimulatedBench &bench, const WriteHandler &on_done);
  const char *first_request_prefix_hex;
  WriteResult sent_result;
};

// Each kind of start, then a write of each other kind.
static const BusWrite BUS_WRITES[] = {
    {true,
     [](SimulatedBench &bench, const WriteHandler &on_done) {
       return bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, on_done, false, true);
     },
     "010300070001", WriteResult::CONFIRMED},
    {true,
     [](SimulatedBench &bench, const WriteHandler &on_done) {
       return bench.bus.write_registers(0x0008, {2}, bench.now_ms, on_done, false, true);
     },
     "01100008", WriteResult::CONFIRMED},
    {true,
     [](SimulatedBench &bench, const WriteHandler &on_done) { return bench.bus.clear_alarm(bench.now_ms, on_done); },
     "01428011", WriteResult::CONFIRMED},
    {true,
     [](SimulatedBench &bench, const WriteHandler &on_done) {
       return bench.bus.run_motor(command_groups::PELLET_FEEDER, true, bench.now_ms, on_done);
     },
     "0143050100000000", WriteResult::CONFIRMED},
    {false,
     [](SimulatedBench &bench, const WriteHandler &on_done) {
       return bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, on_done);
     },
     "010300070001", WriteResult::CONFIRMED},
    {false,
     [](SimulatedBench &bench, const WriteHandler &on_done) {
       return bench.bus.write_register_bits(0x0007, 1, 0, bench.now_ms, on_done, true);
     },
     "010300070001", WriteResult::ALREADY_SET},
    {false,
     [](SimulatedBench &bench, const WriteHandler &on_done) {
       return bench.bus.write_registers(0x0008, {2}, bench.now_ms, on_done);
     },
     "01100008", WriteResult::CONFIRMED},
    {false,
     [](SimulatedBench &bench, const WriteHandler &on_done) {
       return bench.bus.run_motor(command_groups::PELLET_FEEDER, false, bench.now_ms, on_done);
     },
     "0143050000000000", WriteResult::CONFIRMED},
};

// A ready bench that starts no other poll round and sends no input poll before a write: its line is free at every
// bus loop.
static void free_the_line(SimulatedBench &bench) {
  load_stove_off(bench);
  bench.run_until_ready();
  bench.bus.poll_interval_ms = 60000;
  bench.bus.input_block_max_age_ms = 60000;
  bench.run(1000);
}

// How `write` ends when its first request's turn comes `turn_after_ms` after the request of the master's last valid
// answer went out, and in `is_sent` whether that request went out. `start_ms`: the bench clock's first reading.
static std::vector<WriteResult> end_of_a_write_whose_turn_comes(const BusWrite &write, uint32_t turn_after_ms,
                                                                bool &is_sent, uint32_t start_ms = 0) {
  SimulatedBench bench(start_ms);
  free_the_line(bench);
  const uint32_t turn_ms = bench.last_answered_sent_ms + turn_after_ms;
  // Asked for at once, so it is not too old at its turn
  CHECK(turn_ms - bench.now_ms <= bench.bus.command_max_age_ms);
  Results results;
  CHECK(write.ask(bench, results.handler()));
  const size_t sent_before = bench.sent.size();
  bench.step(turn_ms - bench.now_ms);
  is_sent = bench.has_sent(write.first_request_prefix_hex, sent_before);
  bench.run(1000);
  return results.ended;
}

TEST(a_start_goes_only_while_the_last_answer_is_less_than_answer_gap_ms_minus_answer_timeout_ms_old) {
  const Bus bus(bus_profile());
  const uint32_t limit_ms = bus.answer_gap_ms - bus.answer_timeout_ms;
  CHECK_EQUAL(limit_ms, 2500u);
  for (const BusWrite &write : BUS_WRITES) {
    bool is_sent = false;
    CHECK(end_of_a_write_whose_turn_comes(write, limit_ms - 1, is_sent) == std::vector<WriteResult>{write.sent_result});
    CHECK(is_sent);
    const WriteResult result_at_the_limit = write.is_start ? WriteResult::NOT_ANSWERING : write.sent_result;
    CHECK(end_of_a_write_whose_turn_comes(write, limit_ms, is_sent) == std::vector<WriteResult>{result_at_the_limit});
    CHECK_EQUAL(is_sent, !write.is_start);
  }
}

TEST(a_start_goes_only_while_the_last_answer_is_less_than_2500_ms_old_also_across_the_millisecond_wrap) {
  const uint32_t limit_ms = Bus(bus_profile()).answer_gap_ms - Bus(bus_profile()).answer_timeout_ms;
  // The bench runs the same way from any start
  SimulatedBench probe;
  free_the_line(probe);
  // The request of the last answer goes out before the wrap, and the limit comes after the wrap or before it
  for (const uint32_t before_the_wrap_ms : {1500u, limit_ms + 50}) {
    const uint32_t start_ms = UINT32_MAX - before_the_wrap_ms - probe.last_answered_sent_ms;
    for (const BusWrite &write : BUS_WRITES) {
      // In both, the last turn comes after the wrap
      for (const uint32_t turn_after_ms : {limit_ms - 1, limit_ms, limit_ms + 100}) {
        bool is_sent = false;
        const bool is_held = write.is_start && turn_after_ms >= limit_ms;
        CHECK(end_of_a_write_whose_turn_comes(write, turn_after_ms, is_sent, start_ms) ==
              std::vector<WriteResult>{is_held ? WriteResult::NOT_ANSWERING : write.sent_result});
        CHECK_EQUAL(is_sent, !is_held);
      }
    }
  }
}

TEST(a_start_counts_an_exception_answer_as_the_last_valid_answer) {
  const uint32_t limit_ms = Bus(bus_profile()).answer_gap_ms - Bus(bus_profile()).answer_timeout_ms;
  for (const BusWrite &write : BUS_WRITES) {
    if (!write.is_start) {
      continue;
    }
    SimulatedBench bench;
    load_stove_off(bench);
    bench.run_until_ready();
    // The chrono programs read goes right before the input poll, which the stand-in stove then answers with an
    // exception. No poll round follows.
    run_until_sent(bench, "01431309");
    bench.bus.poll_interval_ms = 60000;
    bench.bus.input_block_max_age_ms = 60000;
    const std::map<uint16_t, uint16_t> input = bench.wire.input;
    bench.wire.input.clear();
    run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
    const uint32_t poll_sent_ms = bench.now_ms;
    bench.step();
    bench.wire.input = input;
    CHECK(!bench.is_answered.back());
    bench.run(1000);
    CHECK_EQUAL(bench.last_answered_sent_ms, poll_sent_ms);
    const uint32_t turn_ms = poll_sent_ms + limit_ms - 1;
    CHECK(turn_ms - bench.now_ms <= bench.bus.command_max_age_ms);
    const size_t sent_before = bench.sent.size();
    Results results;
    CHECK(write.ask(bench, results.handler()));
    bench.step(turn_ms - bench.now_ms);
    CHECK(bench.has_sent(write.first_request_prefix_hex, sent_before));
    bench.run(1000);
    CHECK(results.ended == std::vector<WriteResult>{write.sent_result});
  }
}

TEST(writes_blocked_at_the_turn_of_a_start_come_before_its_start_checks) {
  const uint32_t limit_ms = Bus(bus_profile()).answer_gap_ms - Bus(bus_profile()).answer_timeout_ms;
  for (const BusWrite &write : BUS_WRITES) {
    if (!write.is_start) {
      continue;
    }
    SimulatedBench bench;
    free_the_line(bench);
    const uint32_t turn_ms = bench.last_answered_sent_ms + limit_ms;
    const size_t sent_before = bench.sent.size();
    Results results;
    CHECK(write.ask(bench, results.handler()));
    bench.bus.is_write_allowed = [] { return false; };
    bench.step(turn_ms - bench.now_ms);
    bench.run(1000);
    // A bit write first reads its register, and writes being blocked does not stop a read
    const bool is_read_first = std::string(write.first_request_prefix_hex).compare(0, 4, "0103") == 0;
    const WriteResult result = is_read_first ? WriteResult::NOT_ANSWERING : WriteResult::BLOCKED;
    CHECK(results.ended == std::vector<WriteResult>{result});
    CHECK(!bench.has_sent(write.first_request_prefix_hex, sent_before));
  }
}

// A ready bench whose input poll, the last request of its round, is answered and taken by a bus loop held
// `held_ms`. No poll round follows. Returns when that poll went out.
static uint32_t take_the_input_poll_answer_late(SimulatedBench &bench, uint32_t held_ms) {
  load_stove_off(bench);
  bench.run_until_ready();
  run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
  const uint32_t poll_sent_ms = bench.now_ms;
  bench.bus.poll_interval_ms = 60000;
  bench.bus.input_block_max_age_ms = 60000;
  bench.step(held_ms);
  CHECK_EQUAL(bench.last_answered_sent_ms, poll_sent_ms);
  CHECK_EQUAL(bench.last_answer_ms, poll_sent_ms + held_ms);
  return poll_sent_ms;
}

TEST(a_late_bus_loop_that_takes_the_last_answer_lets_no_start_go_later) {
  const uint32_t limit_ms = Bus(bus_profile()).answer_gap_ms - Bus(bus_profile()).answer_timeout_ms;
  for (const BusWrite &write : BUS_WRITES) {
    for (const uint32_t turn_after_ms : {limit_ms - 1, limit_ms}) {
      SimulatedBench bench;
      const uint32_t poll_sent_ms = take_the_input_poll_answer_late(bench, 1000);
      const size_t sent_before = bench.sent.size();
      Results results;
      CHECK(write.ask(bench, results.handler()));
      // One late loop gives the write its turn: less than the limit after the loop took the answer
      bench.step(poll_sent_ms + turn_after_ms - bench.now_ms);
      bench.run(1000);
      const bool is_held = write.is_start && turn_after_ms == limit_ms;
      CHECK(results.ended == std::vector<WriteResult>{is_held ? WriteResult::NOT_ANSWERING : write.sent_result});
      CHECK_EQUAL(bench.has_sent(write.first_request_prefix_hex, sent_before), !is_held);
    }
  }
}

TEST(a_late_bus_loop_that_takes_the_last_answer_hides_no_part_of_the_gap) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
  const uint32_t poll_sent_ms = bench.now_ms;
  // The stove goes silent once it answered that poll, and the loop that takes the answer runs late
  bench.wire.is_silent = true;
  bench.step(1000);
  CHECK_EQUAL(bench.last_answered_sent_ms, poll_sent_ms);
  const uint32_t taken_ms = bench.last_answer_ms;
  CHECK_EQUAL(bench.answer_again_after(bench.bus.answer_gap_ms), poll_sent_ms);
  // Less than answer_gap_ms after the late loop took the answer, but more after its request went out
  CHECK(bench.now_ms - taken_ms < bench.bus.answer_gap_ms);
  CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
}

TEST(a_start_asked_for_before_the_stove_started_answering_again_is_not_sent) {
  for (const BusWrite &write : BUS_WRITES) {
    SimulatedBench bench;
    load_stove_off(bench);
    bench.run_until_ready();
    bench.run_until_a_request_is_out_after(bench.bus.answer_gap_ms);
    const size_t sent_before = bench.sent.size();
    Results results;
    CHECK(write.ask(bench, results.handler()));
    // The answer to the request on the wire starts the answering again
    bench.step();
    CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
    bench.run(1000);
    const WriteResult result = write.is_start ? WriteResult::JUST_ANSWERING : write.sent_result;
    CHECK(results.ended == std::vector<WriteResult>{result});
    CHECK_EQUAL(bench.has_sent(write.first_request_prefix_hex, sent_before), !write.is_start);
  }
}

// How a bit write of 1 to bit 0 of 0x0007 ends when the answer to its read is the stove starting to answer again: the
// read goes less than answer_gap_ms - answer_timeout_ms after the request of the last answer, and a bus loop held
// until answer_gap_ms after that request takes the read's answer.
static std::vector<WriteResult> end_of_a_bit_write_whose_read_answer_starts_the_answering(bool is_start,
                                                                                          bool is_bit_set) {
  SimulatedBench bench;
  free_the_line(bench);
  if (is_bit_set) {
    bench.wire.holding[0x0007] |= 1;
  }
  const uint32_t answer_ms = bench.last_answered_sent_ms;
  const uint32_t read_ms = answer_ms + bench.bus.answer_gap_ms - bench.bus.answer_timeout_ms - 1;
  // Asked for just before its turn, so its write is not too old after the held loop
  bench.run(read_ms - 100 - bench.now_ms);
  const size_t sent_before = bench.sent.size();
  Results results;
  CHECK(bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler(), false, is_start));
  bench.step(read_ms - bench.now_ms);
  CHECK(bench.has_sent(BIT_REGISTER_READ_HEX, sent_before));
  bench.step(answer_ms + bench.bus.answer_gap_ms - bench.now_ms);
  CHECK_EQUAL(bench.bus.answering_start_count(), 2u);
  bench.run(1000);
  CHECK_EQUAL(bench.has_sent(BIT_REGISTER_WRITE_HEX, sent_before), !is_start && !is_bit_set);
  return results.ended;
}

TEST(a_bit_write_start_whose_read_answer_starts_the_answering_again_writes_nothing) {
  CHECK(end_of_a_bit_write_whose_read_answer_starts_the_answering(true, false) ==
        std::vector<WriteResult>{WriteResult::JUST_ANSWERING});
  // The same bit write as a setting goes on, and a start whose bit is already set writes nothing anyway
  CHECK(end_of_a_bit_write_whose_read_answer_starts_the_answering(false, false) ==
        std::vector<WriteResult>{WriteResult::CONFIRMED});
  CHECK(end_of_a_bit_write_whose_read_answer_starts_the_answering(true, true) ==
        std::vector<WriteResult>{WriteResult::ALREADY_SET});
}

// How a bit write of 1 to bit 0 of 0x0007 ends, and in `is_written` whether its write went out, when the bus loop
// that takes its read's answer runs `held_ms` late (0: on time). No write is too old to go.
static std::vector<WriteResult> end_of_a_bit_write_whose_read_answer_is_taken_late(bool is_start, uint32_t held_ms,
                                                                                   bool &is_written) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.bus.command_max_age_ms = 60000;
  run_until_sent(bench, INPUT_POLL_PREFIX_HEX);
  bench.bus.poll_interval_ms = 60000;
  const size_t sent_before = bench.sent.size();
  Results results;
  CHECK(bench.bus.write_register_bits(0x0007, 1, 1, bench.now_ms, results.handler(), false, is_start));
  run_until_sent(bench, BIT_REGISTER_READ_HEX);
  const uint32_t read_ms = bench.now_ms;
  bench.step(held_ms);
  // That answer starts no answering: it is taken less than answer_gap_ms after the input poll went out
  CHECK_EQUAL(bench.bus.answering_start_count(), 1u);
  CHECK_EQUAL(bench.last_answered_sent_ms, read_ms);
  bench.run(1000);
  is_written = bench.has_sent(BIT_REGISTER_WRITE_HEX, sent_before);
  return results.ended;
}

TEST(the_write_of_a_bit_write_start_goes_only_while_its_read_went_out_less_than_2500_ms_before) {
  const uint32_t limit_ms = Bus(bus_profile()).answer_gap_ms - Bus(bus_profile()).answer_timeout_ms;
  bool is_written = false;
  // Its turn comes the bus loop after the one that took the read's answer
  CHECK(end_of_a_bit_write_whose_read_answer_is_taken_late(true, limit_ms, is_written) ==
        std::vector<WriteResult>{WriteResult::NOT_ANSWERING});
  CHECK(!is_written);
  CHECK(end_of_a_bit_write_whose_read_answer_is_taken_late(false, limit_ms, is_written) ==
        std::vector<WriteResult>{WriteResult::CONFIRMED});
  CHECK(is_written);
  CHECK(end_of_a_bit_write_whose_read_answer_is_taken_late(true, 0, is_written) ==
        std::vector<WriteResult>{WriteResult::CONFIRMED});
  CHECK(is_written);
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
    CHECK(is_read_request(request));
  }
}

// BOARD INFO

TEST(the_board_info_is_sent_in_the_recorded_order_when_the_link_comes_up) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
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

TEST(the_board_info_waits_for_wifi) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.run_until_ready();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  bench.bus.set_board_info(example_board_info());
  bench.run(1000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
}

TEST(the_clock_is_left_out_while_it_is_not_set) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  BoardInfo info = example_board_info();
  info.local_time = 0;
  bench.bus.set_board_info(info);
  bench.run_until_ready();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
  CHECK(!bench.has_sent("0143130a"));
}

TEST(the_board_info_is_sent_again_every_interval) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  bench.bus.board_info_interval_ms = 5000;
  bench.run_until_ready();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
  bench.run(5000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 8u);
}

TEST(the_board_info_is_not_sent_again_once_turned_off) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  bench.bus.board_info_interval_ms = 5000;
  bench.run_until_ready();
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
  bench.bus.sends_board_info = false;
  const size_t sent_before = bench.sent.size();
  bench.run(2 * bench.bus.board_info_interval_ms);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 4u);
  CHECK(!bench.has_sent("0143130a", sent_before));
}

// Runs until the board info's first write, the IP address, went out; the other writes still wait their turn.
// The tests that call it rely on the IP address going first.
static void send_the_first_board_info_write(SimulatedBench &bench) {
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX &&
                      bench.wire.requests_with_function(functions::WRITE_REGISTERS).empty();
       steps++) {
    bench.step();
  }
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  CHECK(bench.has_sent(BOARD_INFO_WRITE_PREFIX_HEX));
}

// The clock is checked too: it goes after the board info's writes.
TEST(the_board_info_writes_left_when_writes_are_blocked_are_not_sent) {
  SimulatedBench bench;
  send_the_first_board_info_write(bench);
  const std::function<bool()> stove_check = bench.bus.is_write_allowed;
  bench.bus.is_write_allowed = [] { return false; };
  bench.run(2000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  // 0x2002 is the next write: the state value
  CHECK(!bench.has_sent("01102002"));
  CHECK_EQUAL(clock_write_count(bench), 0u);
  // Dropped, not held: none goes out once writes are allowed again
  bench.bus.is_write_allowed = stove_check;
  bench.run(2000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  CHECK_EQUAL(clock_write_count(bench), 0u);
}

// The clock is checked too: it goes after the board info's writes.
TEST(the_board_info_writes_left_when_the_master_is_set_to_read_only_are_not_sent) {
  SimulatedBench bench;
  send_the_first_board_info_write(bench);
  bench.bus.read_only = true;
  bench.run(2000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  // 0x2002 is the next write: the state value
  CHECK(!bench.has_sent("01102002"));
  CHECK_EQUAL(clock_write_count(bench), 0u);
  // Dropped, not held: none goes out once writes are allowed again
  bench.bus.read_only = false;
  bench.run(2000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 1u);
  CHECK_EQUAL(clock_write_count(bench), 0u);
}

TEST(nothing_is_written_when_the_link_comes_up_with_the_board_info_off) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.run_until_ready();
  bench.run(3000);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::WRITE_REGISTERS).size(), 0u);
  CHECK_EQUAL(bench.wire.requests_with_function(functions::CLEAR_ALARM).size(), 0u);
  for (const Frame &request : bench.wire.requests_with_function(functions::COMMAND)) {
    CHECK(request[2] == command_groups::CLOCK_AND_CHRONO && !is_chrono_request(request, chrono_operations::SET_CLOCK));
  }
}

TEST(the_clock_is_confirmed_by_the_stove_answer) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  CHECK(!bench.bus.is_clock_confirmed);
  bench.run_until_ready();
  bench.run(1000);
  CHECK(bench.bus.is_clock_confirmed);
}

TEST(a_wifi_name_longer_than_its_registers_is_cut) {
  SimulatedBench bench;
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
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

TEST(the_board_info_writes_waiting_when_the_link_goes_down_are_dropped_unsent) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.run_until_ready();
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  run_until_sent(bench, BOARD_INFO_WRITE_PREFIX_HEX);
  const std::string wifi_name_write_hex = "01102024";
  CHECK(!bench.has_sent(wifi_name_write_hex));
  // The bus loop is held past the link timeout while the Wi-Fi name, signal, clock and state writes wait
  const size_t sent_at_loss = bench.sent.size();
  bench.jump(bench.bus.connection_timeout_ms + 1000);
  bench.step();
  CHECK(!bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(log.lines.size(), 1u);
  CHECK_TEXT(log.lines[0], "WARNING clock write " + EXAMPLE_LOCAL_TIME + " not confirmed: not sent");
  bench.run(3000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  // The board info is sent again whole from its first write at link-up
  const size_t ip_address_write = first_sent(bench, BOARD_INFO_WRITE_PREFIX_HEX, sent_at_loss);
  CHECK(ip_address_write < bench.sent.size());
  CHECK(ip_address_write < first_sent(bench, wifi_name_write_hex, sent_at_loss));
  CHECK(bench.has_sent(wifi_name_write_hex, ip_address_write));
}

// CLOCK

TEST(the_clock_goes_alone_once_the_board_has_the_time_after_a_board_info_without_it) {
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
    CHECK_TEXT(log.lines[index], "INFO clock write " + EXAMPLE_LOCAL_TIME + " confirmed");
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
  CHECK_TEXT(log.lines[0], "INFO clock write " + EXAMPLE_LOCAL_TIME + " confirmed");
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
  CHECK_TEXT(log.lines[0], "WARNING clock write " + EXAMPLE_LOCAL_TIME + " not confirmed: no answer");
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
  CHECK_TEXT(log.lines[0], "WARNING clock write " + EXAMPLE_LOCAL_TIME + " not confirmed: wrong answer 01 43 41 D1");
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
  CHECK_TEXT(log.lines[0], "WARNING clock write " + EXAMPLE_LOCAL_TIME + " not confirmed: not sent");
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
  CHECK_TEXT(log.lines[0], "INFO clock write " + EXAMPLE_LOCAL_TIME + " confirmed");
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

// Runs a bench until the stove confirmed one clock write and the link went down before a poll read the clock
// registers: the reads of those registers stay unanswered while the other reads keep the link up.
static void confirm_a_clock_then_lose_the_link(SimulatedBench &bench, const ClockLog &log) {
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.run_until_ready();
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.bus.set_board_info(example_board_info());
  bench.run(3000);
  CHECK_EQUAL(log.lines.size(), 1u);
  CHECK_TEXT(log.lines[0], "INFO clock write " + EXAMPLE_LOCAL_TIME + " confirmed");
  bench.wire.is_silent = true;
  bench.run(bench.bus.connection_timeout_ms + 1000);
  CHECK(!bench.bus.is_connected(bench.now_ms));
}

TEST(no_stove_clock_registers_are_logged_after_a_link_loss_and_a_clock_the_stove_did_not_confirm) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  confirm_a_clock_then_lose_the_link(bench, log);
  // The link comes back; the new clock write waits for the first read of the firmware code, then gets no answer
  bench.wire.silent_function = functions::COMMAND;
  bench.wire.is_silent = false;
  bench.run(6000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK_EQUAL(clock_write_count(bench), 2u);
  CHECK_EQUAL(log.lines.size(), 2u);
  CHECK_TEXT(log.lines[1], "WARNING clock write " + EXAMPLE_LOCAL_TIME + " not confirmed: no answer");
}

TEST(no_stove_clock_registers_are_logged_after_a_link_loss_with_no_new_clock_write) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  confirm_a_clock_then_lose_the_link(bench, log);
  // The link comes back with the board off Wi-Fi: no board info and no clock go out
  BoardInfo info = example_board_info();
  info.is_wifi_connected = false;
  bench.bus.set_board_info(info);
  bench.wire.silent_function = 0;
  bench.wire.is_silent = false;
  bench.run(6000);
  CHECK(bench.bus.is_ready());
  CHECK_EQUAL(clock_write_count(bench), 1u);
  CHECK_EQUAL(log.lines.size(), 1u);
}

TEST(no_stove_clock_registers_are_logged_after_a_later_clock_the_stove_did_not_confirm) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  // The next board info follows 2 s after the first
  bench.bus.board_info_interval_ms = 2000;
  bench.run_until_ready();
  // No poll reads the clock registers between the two clock writes; the link stays up
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.bus.set_board_info(example_board_info());
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && clock_write_count(bench) < 1; steps++) {
    bench.step();
  }
  bench.wire.refuses_clock = true;
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && clock_write_count(bench) < 2; steps++) {
    bench.step();
  }
  bench.run(200);
  CHECK_EQUAL(log.lines.size(), 2u);
  CHECK_TEXT(log.lines[0], "INFO clock write " + EXAMPLE_LOCAL_TIME + " confirmed");
  CHECK_TEXT(log.lines[1].substr(0, 8), "WARNING ");
  bench.wire.silent_function = 0;
  bench.bus.board_info_interval_ms = 15 * 60 * 1000;
  bench.run(1500);
  CHECK(bench.bus.is_ready());
  CHECK_EQUAL(log.lines.size(), 2u);
}

TEST(no_stove_clock_registers_are_logged_after_a_later_clock_that_was_not_sent) {
  SimulatedBench bench;
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  // The next board info follows 2 s after the first
  bench.bus.board_info_interval_ms = 2000;
  bench.run_until_ready();
  // No poll reads the clock registers between the two clock writes; the link stays up
  bench.wire.silent_function = functions::READ_INPUT_REGISTERS;
  bench.bus.set_board_info(example_board_info());
  bench.runs_stove_loop = false;
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && clock_write_count(bench) < 1; steps++) {
    bench.step();
  }
  // The last write of that board info and the first of the next go out; the writes are blocked before the clock
  // behind them
  const size_t writes_before = bench.wire.requests_with_function(functions::WRITE_REGISTERS).size();
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX &&
                      bench.wire.requests_with_function(functions::WRITE_REGISTERS).size() < writes_before + 2;
       steps++) {
    bench.step();
  }
  bench.bus.is_write_allowed = [] { return false; };
  bench.run(1000);
  CHECK_EQUAL(clock_write_count(bench), 1u);
  CHECK_EQUAL(log.lines.size(), 2u);
  CHECK_TEXT(log.lines[0], "INFO clock write " + EXAMPLE_LOCAL_TIME + " confirmed");
  CHECK_TEXT(log.lines[1], "WARNING clock write " + EXAMPLE_LOCAL_TIME + " not confirmed: not sent");
  bench.wire.silent_function = 0;
  bench.run(1500);
  CHECK(bench.bus.is_ready());
  CHECK_EQUAL(log.lines.size(), 2u);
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

TEST(the_stove_clock_registers_of_a_holding_block_are_logged_as_holding_registers_with_no_note) {
  // 0x0008 and 0x0009 sit in the first holding block; the later holding blocks start after them
  BusProfile profile = bus_profile();
  profile.stove_clock_registers = {RegisterKind::HOLDING_REGISTER, 0x0008, 2};
  profile.stove_clock_note = nullptr;
  SimulatedBench bench(0, profile);
  ClockLog log;
  log.listen(bench.bus);
  load_stove_off(bench);
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  for (int steps = 0; steps < FRAME_WAIT_STEPS_MAX && clock_write_count(bench) == 0; steps++) {
    bench.step();
  }
  CHECK_EQUAL(clock_write_count(bench), 1u);
  bench.wire.holding[0x0008] = 21;
  bench.wire.holding[0x0009] = 3;
  bench.run(1500);
  CHECK_EQUAL(log.lines.size(), 2u);
  CHECK_TEXT(log.lines[0], "INFO clock write " + EXAMPLE_LOCAL_TIME + " confirmed");
  CHECK_TEXT(log.lines[1], "INFO holding registers polled after the clock write: 0x0008=21 (0x0015), 0x0009=3 (0x0003)");
}

// WRONG ANSWERS

// A simulated stove whose answers a test can change after the stand-in built them.
struct ChangedAnswerStove : test_support::SimulatedStove {
  std::function<Frame(const Frame &request, const Frame &answer)> change_answer;

  Frame answer(const Frame &request) {
    const Frame answer = SimulatedStove::answer(request);
    return change_answer && !answer.empty() ? change_answer(request, answer) : answer;
  }
};

using ChangedAnswerBench = test_support::Bench<ChangedAnswerStove>;

// The stove off and read, with the recorded limits.
static void start_stove_off(ChangedAnswerBench &bench) {
  bench.wire.load("poll-round-off.txt");
  bench.wire.load("limits.txt");
  bench.run_until_ready();
}

// `answer` without its checksum and its last `byte_count` data bytes, with the byte count at [2] lowered to match,
// and a new checksum: a valid frame of one register or one limits entry fewer.
static Frame with_fewer_bytes(const Frame &answer, size_t byte_count) {
  Frame shorter(answer.begin(), answer.end() - 2 - static_cast<std::ptrdiff_t>(byte_count));
  shorter[2] = static_cast<uint8_t>(shorter[2] - byte_count);
  append_crc(shorter);
  return shorter;
}

TEST(a_poll_answer_with_fewer_registers_than_asked_for_is_not_stored) {
  ChangedAnswerBench bench;
  start_stove_off(bench);
  bench.wire.change_answer = [](const Frame &request, const Frame &answer) {
    return request[1] == functions::READ_INPUT_REGISTERS ? with_fewer_bytes(answer, 2) : answer;
  };
  bench.run(bench.bus.stale_block_ms + 1000);
  CHECK(bench.bus.is_connected(bench.now_ms));
  uint16_t value = 0;
  CHECK(!bench.bus.read_register(RegisterKind::INPUT_REGISTER, test_support::ALARM_REGISTER, value));
  CHECK(bench.bus.read_register(RegisterKind::HOLDING_REGISTER, 0x0008, value));
}

TEST(a_limits_answer_with_fewer_registers_than_asked_for_is_not_stored_and_is_asked_for_again) {
  ChangedAnswerBench bench;
  bench.wire.change_answer = [](const Frame &request, const Frame &answer) {
    return request[1] == functions::LIMITS ? with_fewer_bytes(answer, LIMITS_BYTES_PER_REGISTER) : answer;
  };
  start_stove_off(bench);
  RegisterLimits limits;
  CHECK(!bench.bus.read_limits(0x0008, limits));
  const size_t limits_requests_before = bench.wire.requests_with_function(functions::LIMITS).size();
  bench.run(3000);
  CHECK(bench.wire.requests_with_function(functions::LIMITS).size() > limits_requests_before);
  CHECK(!bench.bus.read_limits(0x0008, limits));
}

TEST(a_chrono_answer_of_another_size_reads_no_programs_and_ends_a_chrono_write_not_read_back) {
  ChangedAnswerBench bench;
  start_stove_off(bench);
  ChronoPrograms programs;
  CHECK(bench.bus.read_chrono_programs(programs));
  ChronoProgram program = programs[5];
  program.stop_quarter_hours = 0x1F;
  bench.wire.change_answer = [](const Frame &request, const Frame &answer) {
    return is_chrono_request(request, chrono_operations::READ_PROGRAMS) ? with_crc("0143") : answer;
  };
  Results results;
  bench.bus.write_chrono_program(program, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NOT_READ_BACK);
  bench.run(bench.bus.stale_block_ms);
  CHECK(bench.bus.is_connected(bench.now_ms));
  CHECK(!bench.bus.read_chrono_programs(programs));
}

TEST(a_chrono_write_of_a_program_past_the_six_ends_not_kept) {
  ChangedAnswerBench bench;
  start_stove_off(bench);
  ChronoProgram program;
  program.index = CHRONO_PROGRAM_COUNT;
  program.start_quarter_hours = 0x1A;
  program.stop_quarter_hours = 0x1F;
  // A stove that answers the write as if it held a seventh program
  bench.wire.change_answer = [](const Frame &request, const Frame &answer) {
    return is_chrono_request(request, chrono_operations::WRITE_PROGRAM) ? with_crc("0143130506") : answer;
  };
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_chrono_program(program, bench.now_ms, results.handler());
  bench.run(500);
  CHECK(bench.has_sent("01431305061a1f", sent_before));
  CHECK(bench.has_sent("0143130900", sent_before));
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NOT_KEPT);
}

TEST(a_write_answer_naming_another_register_ends_with_no_answer_and_no_read_back) {
  ChangedAnswerBench bench;
  start_stove_off(bench);
  bench.wire.change_answer = [](const Frame &request, const Frame &answer) {
    if (request[1] != functions::WRITE_REGISTERS) {
      return answer;
    }
    Frame other = {answer[0], answer[1], answer[2], static_cast<uint8_t>(answer[3] + 1), answer[4], answer[5]};
    append_crc(other);
    return other;
  };
  const size_t sent_before = bench.sent.size();
  Results results;
  bench.bus.write_registers(0x0008, {2}, bench.now_ms, results.handler());
  bench.run(1000);
  CHECK(bench.has_sent(TARGET_WRITE_PREFIX_HEX, sent_before));
  CHECK(!bench.has_sent("010300080001", sent_before));
  CHECK(results.ended.size() == 1u && results.ended[0] == WriteResult::NO_ANSWER);
}

TEST(an_ip_address_is_read_as_four_numbers_up_to_255) {
  std::array<uint8_t, 4> ip_address = {9, 9, 9, 9};
  CHECK(parse_ip_address("192.0.2.10", ip_address));
  CHECK(ip_address == (std::array<uint8_t, 4>{192, 0, 2, 10}));
  CHECK(parse_ip_address("192.0.2.255", ip_address));
  CHECK(ip_address == (std::array<uint8_t, 4>{192, 0, 2, 255}));
}

TEST(a_text_that_is_not_an_ip_address_is_refused) {
  for (const char *text : {"", "192.0.2", "192.0.2.", "192.0.2.10.5", "192.0.2.10 ", "192.0.2.x", "1920.0.2.10"}) {
    std::array<uint8_t, 4> ip_address = {0, 0, 0, 0};
    CHECK(!parse_ip_address(text, ip_address));
  }
  for (const char *text : {"256.0.2.10", "192.256.2.10", "192.0.256.10", "192.0.2.256", "999.0.2.10"}) {
    std::array<uint8_t, 4> ip_address = {0, 0, 0, 0};
    CHECK(!parse_ip_address(text, ip_address));
  }
}

TEST(each_answer_status_has_its_own_text_and_a_status_with_no_name_has_none) {
  CHECK_TEXT(answer_status_to_string(AnswerStatus::ANSWERED), "answered");
  CHECK_TEXT(answer_status_to_string(AnswerStatus::REFUSED), "refused");
  CHECK_TEXT(answer_status_to_string(AnswerStatus::NO_ANSWER), "no answer");
  CHECK_TEXT(answer_status_to_string(static_cast<AnswerStatus>(0xFE)), "");
}

TEST(a_clock_write_the_stove_refuses_is_logged_with_its_exception_code) {
  ChangedAnswerBench bench;
  ClockLog log;
  log.listen(bench.bus);
  bench.wire.change_answer = [](const Frame &request, const Frame &answer) {
    return is_chrono_request(request, chrono_operations::SET_CLOCK) ? with_crc("01c303") : answer;
  };
  bench.bus.sends_board_info = true;
  bench.bus.set_board_info(example_board_info());
  start_stove_off(bench);
  bench.run(3000);
  CHECK(!bench.bus.is_clock_confirmed);
  CHECK_EQUAL(bench.bus.last_exception_code(), 3);
  CHECK_EQUAL(log.lines.size(), 1u);
  CHECK_TEXT(log.lines[0], "WARNING clock write " + EXAMPLE_LOCAL_TIME + " not confirmed: refused (exception 3)");
}
