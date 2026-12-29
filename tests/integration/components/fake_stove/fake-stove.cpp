#include "fake-stove.h"

#include <cstdlib>
#include <sstream>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace fake_stove {

static const char *const TAG = "fake_stove";

// The numbers of a setting's value, split at `:`.
static std::vector<long> read_numbers(const std::string &text) {
  std::vector<long> numbers;
  std::stringstream parts(text);
  std::string part;
  while (std::getline(parts, part, ':')) {
    numbers.push_back(std::strtol(part.c_str(), nullptr, 0));
  }
  return numbers;
}

void FakeStove::setup() {
  const char *settings = std::getenv(SETTINGS_VARIABLE);
  if (settings == nullptr) {
    return;
  }
  std::stringstream items(settings);
  std::string item;
  while (std::getline(items, item, ';')) {
    if (!item.empty() && !this->apply_setting(item)) {
      ESP_LOGE(TAG, "setting not taken: %s", item.c_str());
    }
  }
}

bool FakeStove::apply_setting(const std::string &item) {
  if (item == "silent") {
    this->stove_.is_silent = true;
    return true;
  }
  const size_t equals = item.find('=');
  if (equals == std::string::npos) {
    return false;
  }
  const std::string name = item.substr(0, equals);
  const std::vector<long> numbers = read_numbers(item.substr(equals + 1));
  if (name == "silent_function" && numbers.size() == 1) {
    this->stove_.silent_function = static_cast<uint8_t>(numbers[0]);
  } else if ((name == "input" || name == "holding") && numbers.size() == 2) {
    (name == "input" ? this->stove_.input : this->stove_.holding)[static_cast<uint16_t>(numbers[0])] =
        static_cast<uint16_t>(numbers[1]);
  } else if (name == "limits" && numbers.size() == 3) {
    this->stove_.set_limits(static_cast<uint16_t>(numbers[0]), static_cast<uint16_t>(numbers[1]),
                            static_cast<uint16_t>(numbers[2]));
  } else {
    return false;
  }
  return true;
}

void FakeStove::set_break(const std::string &name, bool is_broken) {
  test_support::SimulatedStove &stove = this->stove_;
  if (name == "silent") {
    stove.is_silent = is_broken;
  } else if (name == "refuses_writes") {
    stove.refuses_writes = is_broken;
  } else if (name == "drops_writes") {
    stove.keeps_writes = !is_broken;
  } else if (name == "keeps_alarm") {
    stove.keeps_alarm = is_broken;
  } else if (name == "refuses_clear_alarm") {
    stove.refuses_clear_alarm = is_broken;
  } else if (name == "ignores_motor_runs") {
    stove.ignores_motor_runs = is_broken;
  } else if (name == "refuses_motor_runs") {
    stove.refuses_motor_runs = is_broken;
  } else if (name == "refuses_clock") {
    stove.refuses_clock = is_broken;
  } else if (name == "corrupts_answers") {
    stove.corrupts_answers = is_broken;
  } else {
    ESP_LOGE(TAG, "no break named %s", name.c_str());
  }
}

uint32_t FakeStove::line_time_ms(size_t byte_count) {
  const uint32_t bits = static_cast<uint32_t>(byte_count) * BITS_PER_BYTE;
  return (bits * 1000 + BAUD_RATE - 1) / BAUD_RATE;
}

void FakeStove::write_array(const uint8_t *data, size_t len) {
  const test_support::Frame request(data, data + len);
  const test_support::Frame answer = this->stove_.answer(request);
  const uint32_t arrives_ms =
      esphome::millis() + line_time_ms(request.size()) + this->answer_delay_ms_ + line_time_ms(answer.size());
  for (const uint8_t byte : answer) {
    this->arriving_.emplace_back(arrives_ms, byte);
  }
  // A register read's answer has its size: the master takes it whole at once, before the stray bytes come
  const bool is_register_read = request.size() > 1 && (request[1] == 0x03 || request[1] == 0x04);
  if (is_register_read && !answer.empty() && !this->stray_bytes_.empty()) {
    for (const uint8_t byte : this->stray_bytes_) {
      this->arriving_.emplace_back(arrives_ms + STRAY_BYTES_AFTER_ANSWER_MS, byte);
    }
    this->stray_bytes_.clear();
  }
}

void FakeStove::take_arrived() {
  const uint32_t now_ms = esphome::millis();
  while (!this->arriving_.empty() && static_cast<int32_t>(now_ms - this->arriving_.front().first) >= 0) {
    this->received_.push_back(this->arriving_.front().second);
    this->arriving_.pop_front();
  }
}

size_t FakeStove::available() {
  this->take_arrived();
  return this->received_.size();
}

bool FakeStove::peek_byte(uint8_t *data) {
  this->take_arrived();
  if (this->received_.empty()) {
    return false;
  }
  *data = this->received_.front();
  return true;
}

bool FakeStove::read_array(uint8_t *data, size_t len) {
  this->take_arrived();
  if (this->fails_next_read_ || this->received_.size() < len) {
    this->fails_next_read_ = false;
    return false;
  }
  for (size_t index = 0; index < len; index++) {
    data[index] = this->received_.front();
    this->received_.pop_front();
  }
  return true;
}

}  // namespace fake_stove
