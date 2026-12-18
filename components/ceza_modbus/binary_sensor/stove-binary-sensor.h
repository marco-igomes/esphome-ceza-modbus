// The component's binary sensors: an on/off code of the stove, or the link to it.
#pragma once

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// What a binary sensor reads.
enum class BinaryReading { CODE, CONNECTED };

// Read at every loop. A code is unknown while disconnected or unread; the link is never unknown.
class StoveBinarySensor : public esphome::binary_sensor::BinarySensor, public esphome::Component {
 public:
  void set_reading(BinaryReading reading) { this->reading_ = reading; }
  void set_code(const char *code) { this->code_ = code; }
  void setup() override { this->loop(); }
  void loop() override;

 protected:
  BinaryReading reading_{BinaryReading::CODE};
  const char *code_{nullptr};
};

}  // namespace ceza_modbus
