// The component's text sensors: a code of the stove as text.
#pragma once

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// How a text sensor's number becomes text: as it is, or as the stove's state or alarm in words.
enum class TextConversion { NONE, STATE, ALARM };

// "unknown" while disconnected or unread; updated at its interval and at each refresh.
class StoveTextSensor : public esphome::text_sensor::TextSensor,
                        public esphome::PollingComponent,
                        public RefreshedEntity {
 public:
  explicit StoveTextSensor(CezaModbus *hub) : RefreshedEntity(hub) {}
  void set_code(const char *code) { this->code_ = code; }
  void set_conversion(TextConversion conversion) { this->conversion_ = conversion; }
  void update() override;

 protected:
  const char *code_{nullptr};
  TextConversion conversion_{TextConversion::NONE};
};

}  // namespace ceza_modbus
