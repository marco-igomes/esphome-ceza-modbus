#include "stove-number.h"

namespace ceza_modbus {

void StoveNumber::update() {
  if (this->code_ == nullptr) {
    return;
  }
  this->publish_state(get_number_if_connected(this->code_));
}

void StoveNumber::control(float value) {
  if (this->write_code_ == nullptr) {
    return;
  }
  if (this->second_write_code_ != nullptr) {
    send_command_pair(this->write_code_, this->second_write_code_, value, this->source_);
  } else {
    send_command(this->write_code_, value, this->source_);
  }
}

}  // namespace ceza_modbus
