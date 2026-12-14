// Conversions between a stove's values and an ESPHome climate entity: room fan level, power preset and action.
// For a stove file that has a climate entity: it lists this header in its own includes.
//
// The climate's words: mode heat follows the target temperature (automatic); a preset "PL1" to "PL5" runs at
// that power level (manual). Fan modes "1" to "5" are the room fan levels; AUTO is its automatic level.
#pragma once

#include <string>

#include "ceza-stove.h"
#include "esphome/components/climate/climate_mode.h"

namespace ceza_modbus {

// Prefix of the climate custom presets for the power levels: "PL1", "PL2", ...
constexpr const char *POWER_PRESET_PREFIX = "PL";

// The climate custom fan mode of a fixed room fan level: 3 -> "3".
inline std::string room_fan_level_to_custom_fan_mode(int level) { return std::to_string(level); }

// The room fan level of a climate custom fan mode, "3" -> 3. 0 for anything but a level from 1 to below
// `automatic_level`.
inline int custom_fan_mode_to_room_fan_level(const std::string &fan_mode, int automatic_level) {
  const bool is_one_digit = fan_mode.size() == 1 && fan_mode[0] >= '1' && fan_mode[0] <= '9';
  const int level = is_one_digit ? fan_mode[0] - '0' : 0;
  return level < automatic_level ? level : 0;
}

// Converts a value of codes::STATE to a climate action. ESPHome has no PREHEATING action, so igniting is
// HEATING; while extinguishing only the fans run, so it is FAN.
inline esphome::climate::ClimateAction to_climate_action(int state) {
  const StoveProfile &profile = stove_profile();
  if (state == profile.state_igniting || state == profile.state_on) {
    return esphome::climate::CLIMATE_ACTION_HEATING;
  }
  if (state == profile.state_extinguishing) {
    return esphome::climate::CLIMATE_ACTION_FAN;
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
