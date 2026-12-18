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
  const esphome::optional<bool> value = get_bool_if_connected(this->code_, this);
  if (value.has_value()) {
    this->publish_state(*value);
  }
}

}  // namespace ceza_modbus
