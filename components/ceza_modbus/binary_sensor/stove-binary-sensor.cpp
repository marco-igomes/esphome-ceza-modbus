#include "stove-binary-sensor.h"

namespace ceza_modbus {

void StoveBinarySensor::loop() {
  if (this->reading_ == BinaryReading::CONNECTED) {
    this->publish_state(ceza_modbus::is_connected());
    return;
  }
  if (this->code_ == nullptr) {
    return;
  }
  if (!stove().has_value_if_connected(this->code_, esphome::millis())) {
    if (this->has_state()) {
      this->invalidate_state();
    }
    return;
  }
  this->publish_state(stove().is_on(this->code_));
}

}  // namespace ceza_modbus
