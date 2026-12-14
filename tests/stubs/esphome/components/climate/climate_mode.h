// A stand-in for ESPHome's climate_mode.h on the host: only the ClimateAction values ceza-stove-climate.h uses,
// with ESPHome's numbers.
#pragma once

#include <cstdint>

namespace esphome {
namespace climate {

enum ClimateAction : uint8_t {
  CLIMATE_ACTION_OFF = 0,
  CLIMATE_ACTION_COOLING = 2,
  CLIMATE_ACTION_HEATING = 3,
  CLIMATE_ACTION_IDLE = 4,
  CLIMATE_ACTION_DRYING = 5,
  CLIMATE_ACTION_FAN = 6,
};

}  // namespace climate
}  // namespace esphome
