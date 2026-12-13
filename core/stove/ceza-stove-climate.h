// Conversions between a stove's values and an ESPHome climate entity: fan mode, power preset and action.
// For a stove file that has a climate entity: it lists this header in its own includes.
#pragma once

#include <string>

#include "ceza-stove.h"
#include "esphome/components/climate/climate_mode.h"

namespace ceza_modbus {

// Prefix of the climate custom presets for the power levels: "PL1", "PL2", ...
constexpr const char *POWER_PRESET_PREFIX = "PL";

// The climate fan modes of the room fan levels 1 to 5, in order.
constexpr esphome::climate::ClimateFanMode FAN_MODE_BY_LEVEL[] = {
    esphome::climate::CLIMATE_FAN_DIFFUSE, esphome::climate::CLIMATE_FAN_LOW,  esphome::climate::CLIMATE_FAN_MIDDLE,
    esphome::climate::CLIMATE_FAN_MEDIUM,  esphome::climate::CLIMATE_FAN_HIGH,
};
constexpr int FAN_LEVEL_COUNT = sizeof(FAN_MODE_BY_LEVEL) / sizeof(FAN_MODE_BY_LEVEL[0]);

// Converts a room fan level to a climate fan mode. AUTO for `automatic_level` and for an unknown level.
inline esphome::climate::ClimateFanMode to_climate_fan_mode(int level, int automatic_level) {
  const bool is_fixed_level = level >= 1 && level <= FAN_LEVEL_COUNT && level != automatic_level;
  return is_fixed_level ? FAN_MODE_BY_LEVEL[level - 1] : esphome::climate::CLIMATE_FAN_AUTO;
}

// Converts a climate fan mode to a room fan level. `automatic_level` for AUTO and for an unsupported mode.
inline int to_room_fan_level(esphome::climate::ClimateFanMode fan_mode, int automatic_level) {
  for (int level = 1; level <= FAN_LEVEL_COUNT; level++) {
    if (fan_mode == FAN_MODE_BY_LEVEL[level - 1] && level != automatic_level) {
      return level;
    }
  }
  return automatic_level;
}

// Converts a value of codes::STATE to a climate action.
// ESPHome has no PREHEATING action, so IGNITING maps to HEATING.
inline esphome::climate::ClimateAction to_climate_action(int state) {
  if (state == states::IGNITING || state == states::ON) {
    return esphome::climate::CLIMATE_ACTION_HEATING;
  }
  if (state == states::EXTINGUISHING) {
    return esphome::climate::CLIMATE_ACTION_COOLING;
  }
  return esphome::climate::CLIMATE_ACTION_OFF;
}

// The climate custom preset of a power level: 3 -> "PL3".
inline std::string power_level_to_preset(int power_level) { return POWER_PRESET_PREFIX + std::to_string(power_level); }

// Converts a climate custom preset to a power level, "PL3" -> 3. 0 for a preset outside 1 to `highest_level`.
inline int preset_to_power_level(const std::string &preset, int highest_level) {
  const std::string prefix = POWER_PRESET_PREFIX;
  const bool has_one_digit = preset.size() == prefix.size() + 1 && preset.compare(0, prefix.size(), prefix) == 0 &&
                             preset.back() >= '1' && preset.back() <= '9';
  const int power_level = has_one_digit ? preset.back() - '0' : 0;
  return power_level <= highest_level ? power_level : 0;
}

}  // namespace ceza_modbus
