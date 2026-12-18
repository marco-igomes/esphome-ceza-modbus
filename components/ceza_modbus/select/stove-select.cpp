#include "stove-select.h"

namespace ceza_modbus {

void StoveSelect::update() {
  if (this->code_ == nullptr || !ceza_modbus::has_value(this->code_)) {
    return;
  }
  this->publish_state(static_cast<size_t>(ceza_modbus::is_on(this->code_) ? 1 : 0));
}

void StoveSelect::control(size_t index) {
  if (this->code_ == nullptr) {
    return;
  }
  send_command(this->code_, index == 1 ? 1.0f : 0.0f, this->source_);
}

}  // namespace ceza_modbus
