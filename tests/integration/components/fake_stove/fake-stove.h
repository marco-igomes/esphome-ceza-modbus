// A stove on a UART with no wire, for the integration tests: the SimulatedStove of simulated-stove.h answers each
// request the master writes. The answer arrives once the request, the stove's delay and the answer have taken their
// time on the stove's line. A test changes the stand-in through stove(), as the test programs do.
//
// At setup the fake stove also takes the settings of the FAKE_STOVE variable, so a test sets what the stove gives
// before the hub's boot wait, when no client can connect yet. Items, separated by `;`:
//   silent                          answers nothing
//   silent_function=<n>             a request with function code n: neither acted on nor answered
//   input=<address>:<value>         an input register's value
//   holding=<address>:<value>       a holding register's value
//   limits=<address>:<min>:<max>    the limits of one register, step 1
// Numbers are decimal, or hexadecimal with 0x.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "esphome/components/uart/uart_component.h"
#include "esphome/core/component.h"
#include "simulated-stove.h"

namespace fake_stove {

// The stove's line: 19200 baud, 8N1, so 10 bits a byte.
constexpr uint32_t BAUD_RATE = 19200;
constexpr uint32_t BITS_PER_BYTE = 10;
// Bytes put on the line come this long after the answer to a register read: before the master's next request, which
// waits for 50 ms of silence on the line.
constexpr uint32_t STRAY_BYTES_AFTER_ANSWER_MS = 30;
// The variable of the settings at setup.
static const char *const SETTINGS_VARIABLE = "FAKE_STOVE";

class FakeStove : public esphome::uart::UARTComponent, public esphome::Component {
 public:
  // Before the hub, as a board's UART.
  float get_setup_priority() const override { return esphome::setup_priority::BUS; }
  void setup() override;

  void load_fixture(const char *name) { this->stove_.load(name); }
  void set_answer_delay_ms(uint32_t delay_ms) { this->answer_delay_ms_ = delay_ms; }
  test_support::SimulatedStove &stove() { return this->stove_; }
  // Sets one of the stand-in's breaks by name, as in the list of SimulatedStove; drops_writes is keeps_writes off.
  void set_break(const std::string &name, bool is_broken);
  // Puts bytes on the line soon after the stove's next answer to a register read, while no request is out, as
  // another master would.
  void put_on_line(const std::vector<uint8_t> &bytes) { this->stray_bytes_ = bytes; }
  // The next read gets nothing while bytes wait, as a UART that fails a read.
  void fail_next_read() { this->fails_next_read_ = true; }

  void write_array(const uint8_t *data, size_t len) override;
  bool peek_byte(uint8_t *data) override;
  bool read_array(uint8_t *data, size_t len) override;
  size_t available() override;
  esphome::uart::UARTFlushResult flush() override {
    return esphome::uart::UARTFlushResult::UART_FLUSH_RESULT_SUCCESS;
  }

 protected:
  void check_logger_conflict() override {}
  // Takes one item of the settings; false when it is not one of the list.
  bool apply_setting(const std::string &item);
  // The time `byte_count` bytes take on the line, rounded up to a millisecond.
  static uint32_t line_time_ms(size_t byte_count);
  // Moves each byte whose time came from arriving_ to received_.
  void take_arrived();

  test_support::SimulatedStove stove_;
  uint32_t answer_delay_ms_{5};
  bool fails_next_read_{false};
  // The bytes on their way, each with the millis() it arrives at.
  std::deque<std::pair<uint32_t, uint8_t>> arriving_;
  std::deque<uint8_t> received_;
  // The bytes put_on_line gave, until they go on the line.
  std::vector<uint8_t> stray_bytes_;
};

}  // namespace fake_stove
