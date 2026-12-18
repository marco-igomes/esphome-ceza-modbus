#include "stove-switch.h"

#include <cstring>

namespace ceza_modbus {

void StoveSwitch::set_code(const char *code) {
  this->code_ = code;
  this->is_motor_run_ = code != nullptr && is_motor_run_code(code);
  this->is_stove_power_ = code != nullptr && std::strcmp(code, codes::STOVE_POWER) == 0;
}

void StoveSwitch::loop() {
  if (this->code_ == nullptr) {
    return;
  }
  const esphome::optional<bool> value =
      this->is_motor_run_ ? get_motor_run_bool(this->code_) : get_bool(this->code_);
  if (value.has_value()) {
    this->publish_state(*value);
  }
}

void StoveSwitch::write_state(bool state) {
  if (this->code_ == nullptr) {
    return;
  }
  if (!state) {
    send_off(this->code_, this->source_);
  } else if (this->is_stove_power_) {
    send_start(this->source_);
  } else {
    send_on(this->code_, this->source_);
  }
}

}  // namespace ceza_modbus
