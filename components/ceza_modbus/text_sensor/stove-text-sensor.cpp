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
  this->publish_state(get_text_if_connected(this->code_, to_string));
}

}  // namespace ceza_modbus
