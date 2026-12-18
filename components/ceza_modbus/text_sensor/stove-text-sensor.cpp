#include "stove-text-sensor.h"

#include <string>

namespace ceza_modbus {

void StoveTextSensor::update() {
  if (this->code_ == nullptr) {
    return;
  }
  std::string (*to_string)(int) = nullptr;
  switch (this->conversion_) {
    case TextConversion::NONE:
      break;
    case TextConversion::STATE:
      to_string = state_to_string;
      break;
    case TextConversion::ALARM:
      to_string = alarm_to_string;
      break;
  }
  const esphome::optional<std::string> text = get_text_if_connected(this->code_, to_string);
  if (text.has_value()) {
    this->publish_state(*text);
  }
}

}  // namespace ceza_modbus
