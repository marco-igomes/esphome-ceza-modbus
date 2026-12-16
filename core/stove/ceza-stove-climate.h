// Conversions between a stove's values and an ESPHome climate entity: room fan level, power preset and action;
// and the commands of one thermostat change. For a stove file that has a climate entity: it lists this header in
// its own includes.
//
// The climate's words: mode heat starts the stove; preset none = automatic, PL<n> = manual at power level n.
// The fan modes are the room fan's fixed levels as digits; AUTO is its automatic level.
#pragma once

#include <optional>
#include <string>

#include "ceza-stove.h"
#include "esphome/components/climate/climate_mode.h"

namespace ceza_modbus {

// Prefix of the climate custom presets for the power levels: "PL1", "PL2", ...
constexpr const char *POWER_PRESET_PREFIX = "PL";

// The climate custom fan mode of a fixed room fan level: 3 -> "3".
inline std::string room_fan_level_to_custom_fan_mode(int level) { return std::to_string(level); }

// The room fan level of a climate custom fan mode, "3" -> 3. 0 for anything but one digit from 1 to below
// `automatic_level`: levels 1 to 9.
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

// Converts a climate custom preset to a power level, "PL3" -> 3. 0 for a preset outside 1 to `highest_level`,
// or with more than one digit: levels 1 to 9.
inline int preset_to_power_level(const std::string &preset, int highest_level) {
  const std::string prefix = POWER_PRESET_PREFIX;
  const bool has_one_digit = preset.size() == prefix.size() + 1 && preset.compare(0, prefix.size(), prefix) == 0 &&
                             preset.back() >= '1' && preset.back() <= '9';
  const int power_level = has_one_digit ? preset.back() - '0' : 0;
  return power_level <= highest_level ? power_level : 0;
}

// One thermostat change as a client sent it: what the climate call sets, nothing for what it leaves.
struct ClimateChange {
  bool is_off = false;   // mode off
  bool is_heat = false;  // mode heat
  std::optional<float> target_temperature;
  bool is_fan_auto = false;
  std::optional<std::string> custom_fan_mode;
  bool is_preset_none = false;
  std::optional<std::string> custom_preset;
};

// Sends the commands of one thermostat change in this order: off, target, heat, fan, preset. The target goes
// before the start, so the stove starts at the new target.
inline void send_climate_change(Stove &stove, const ClimateChange &change, int highest_power_level,
                                int automatic_room_fan_level, uint32_t now_ms, const std::string &source) {
  if (change.is_off) {
    stove.send_command(codes::STOVE_POWER, 0.0f, now_ms, source);
  }
  if (change.target_temperature.has_value()) {
    stove.send_command(codes::TARGET_TEMPERATURE, *change.target_temperature, now_ms, source);
  }
  if (change.is_heat) {
    stove.send_start(now_ms, source);
  }

  if (change.is_fan_auto) {
    stove.send_command(codes::ROOM_FAN_LEVEL, static_cast<float>(automatic_room_fan_level), now_ms, source);
  } else if (change.custom_fan_mode.has_value()) {
    const int level = custom_fan_mode_to_room_fan_level(*change.custom_fan_mode, automatic_room_fan_level);
    if (level == 0) {
      stove.report_not_sent(codes::ROOM_FAN_LEVEL, 0.0f, CommandResult::INVALID_VALUE, source);
    } else {
      stove.send_command(codes::ROOM_FAN_LEVEL, static_cast<float>(level), now_ms, source);
    }
  }

  if (change.is_preset_none) {
    stove.send_command(codes::MODE, 1.0f, now_ms, source);
  } else if (change.custom_preset.has_value()) {
    const int power_level = preset_to_power_level(*change.custom_preset, highest_power_level);
    if (power_level == 0) {
      stove.report_not_sent(codes::POWER_LEVEL, 0.0f, CommandResult::INVALID_VALUE, source);
      return;
    }
    // Manual only once the stove holds the level, or took the write for it. A level taken, then refused or not
    // kept, still sends F001 = 0: manual at the old level.
    const bool is_level_held = stove.get_number(codes::POWER_LEVEL) == static_cast<float>(power_level);
    const bool is_level_taken =
        stove.send_command(codes::POWER_LEVEL, static_cast<float>(power_level), now_ms, source);
    if (is_level_held || is_level_taken) {
      stove.send_command(codes::MODE, 0.0f, now_ms, source);
    }
  }
}

}  // namespace ceza_modbus
