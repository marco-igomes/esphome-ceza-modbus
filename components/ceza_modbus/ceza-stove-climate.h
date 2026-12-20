// Conversions between the stove's values and an ESPHome climate entity, and the commands of one thermostat change.
#pragma once

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

#include "ceza-stove.h"
#include "esphome/components/climate/climate_mode.h"

namespace ceza_modbus {

// Prefix of the climate custom presets for the power levels: "PL1", "PL2", ...
constexpr const char *POWER_PRESET_PREFIX = "PL";

// Whether a level is one the thermostat's options list: a whole number from 1 to `highest_listed_level`.
inline bool is_listed_level(float level, int highest_listed_level) {
  return level >= 1.0f && level <= static_cast<float>(highest_listed_level) && level == std::floor(level);
}

// The climate custom fan mode of a fixed room fan level: 3 -> "3".
inline std::string room_fan_level_to_custom_fan_mode(int level) { return std::to_string(level); }

// The room fan level of a climate custom fan mode, "3" -> 3. 0 unless it is one digit from 1 to 9 and below
// `room_fan_automatic_level`.
inline int custom_fan_mode_to_room_fan_level(const std::string &fan_mode, int room_fan_automatic_level) {
  const bool is_one_digit = fan_mode.size() == 1 && fan_mode[0] >= '1' && fan_mode[0] <= '9';
  const int level = is_one_digit ? fan_mode[0] - '0' : 0;
  return is_listed_level(static_cast<float>(level), room_fan_automatic_level - 1) ? level : 0;
}

// Converts a value of codes::STATE to a climate action: igniting and on are HEATING, extinguishing is COOLING.
inline esphome::climate::ClimateAction to_climate_action(int state) {
  const StoveProfile &profile = stove_profile();
  if (state == profile.state_igniting || state == profile.state_on) {
    return esphome::climate::CLIMATE_ACTION_HEATING;
  }
  if (state == profile.state_extinguishing) {
    return esphome::climate::CLIMATE_ACTION_COOLING;
  }
  return esphome::climate::CLIMATE_ACTION_OFF;
}

// The climate custom preset of a power level: 3 -> "PL3".
inline std::string power_level_to_preset(int power_level) { return POWER_PRESET_PREFIX + std::to_string(power_level); }

// Converts a climate custom preset to a power level, "PL3" -> 3. 0 unless it is one digit from 1 to 9 and at most
// `highest_power_level`.
inline int preset_to_power_level(const std::string &preset, int highest_power_level) {
  const std::string prefix = POWER_PRESET_PREFIX;
  const bool has_one_digit = preset.size() == prefix.size() + 1 && preset.compare(0, prefix.size(), prefix) == 0 &&
                             preset.back() >= '1' && preset.back() <= '9';
  const int power_level = has_one_digit ? preset.back() - '0' : 0;
  return is_listed_level(static_cast<float>(power_level), highest_power_level) ? power_level : 0;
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
// before the start, so the stove starts at the new target. A target outside the given range is not sent.
inline void send_climate_change(Stove &stove, const ClimateChange &change, int highest_power_level,
                                int room_fan_automatic_level, float target_temperature_min,
                                float target_temperature_max, uint32_t now_ms, const std::string &source) {
  if (change.is_off) {
    stove.send_command(codes::STOVE_POWER, 0.0f, now_ms, source);
  }
  if (change.target_temperature.has_value()) {
    const float target_temperature = *change.target_temperature;
    const bool is_in_range =
        target_temperature >= target_temperature_min && target_temperature <= target_temperature_max;
    if (is_in_range) {
      stove.send_command(codes::TARGET_TEMPERATURE, target_temperature, now_ms, source);
    } else {
      stove.report_not_sent(codes::TARGET_TEMPERATURE, target_temperature, CommandResult::INVALID_VALUE, source);
    }
  }
  if (change.is_heat) {
    stove.send_start(now_ms, source);
  }

  if (change.is_fan_auto) {
    stove.send_command(codes::ROOM_FAN_LEVEL, static_cast<float>(room_fan_automatic_level), now_ms, source);
  } else if (change.custom_fan_mode.has_value()) {
    const int level = custom_fan_mode_to_room_fan_level(*change.custom_fan_mode, room_fan_automatic_level);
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

// What the thermostat shows, from the values read from the stove: empty while the codes of a property are unread.
struct ClimateState {
  std::optional<bool> is_heat;  // mode heat, else off
  std::optional<float> target_temperature;
  float current_temperature = NAN;  // unknown while disconnected or unread
  bool is_fan_auto = false;
  std::optional<std::string> custom_fan_mode;
  bool has_no_fan_mode = false;  // a room fan level the fan modes do not list
  bool is_preset_none = false;
  std::optional<std::string> custom_preset;
  bool has_no_preset = false;  // a power level the presets do not list
  std::optional<esphome::climate::ClimateAction> action;

  // Two unknown current temperatures count as equal, so an unknown one is shown once.
  bool operator==(const ClimateState &other) const {
    const bool is_same_current_temperature =
        current_temperature == other.current_temperature ||
        (std::isnan(current_temperature) && std::isnan(other.current_temperature));
    return is_heat == other.is_heat && target_temperature == other.target_temperature &&
           is_same_current_temperature && is_fan_auto == other.is_fan_auto &&
           custom_fan_mode == other.custom_fan_mode && has_no_fan_mode == other.has_no_fan_mode &&
           is_preset_none == other.is_preset_none && custom_preset == other.custom_preset &&
           has_no_preset == other.has_no_preset && action == other.action;
  }
};

// Reads what the thermostat shows: mode heat while F000 reads 1; target E001; fan auto at
// `room_fan_automatic_level`, else the level of E601; preset none in automatic, else PL<E600>; no fan mode or
// preset for a level the options do not list; the action for a known state only; the current temperature.
inline ClimateState read_climate_state(const Stove &stove, int highest_power_level, int room_fan_automatic_level,
                                       uint32_t now_ms) {
  ClimateState state;
  if (stove.has_value(codes::STOVE_POWER)) {
    state.is_heat = stove.is_on(codes::STOVE_POWER);
  }
  if (stove.has_value(codes::TARGET_TEMPERATURE)) {
    state.target_temperature = stove.get_number(codes::TARGET_TEMPERATURE);
  }
  state.current_temperature = stove.get_number_if_connected(codes::ROOM_TEMPERATURE, now_ms);
  if (stove.has_value(codes::ROOM_FAN_LEVEL)) {
    const float room_fan_level = stove.get_number(codes::ROOM_FAN_LEVEL);
    if (room_fan_level == static_cast<float>(room_fan_automatic_level)) {
      state.is_fan_auto = true;
    } else if (is_listed_level(room_fan_level, room_fan_automatic_level - 1)) {
      state.custom_fan_mode = room_fan_level_to_custom_fan_mode(static_cast<int>(room_fan_level));
    } else {
      state.has_no_fan_mode = true;
    }
  }
  const bool has_mode = stove.has_value(codes::MODE);
  if (has_mode && stove.is_on(codes::MODE)) {
    state.is_preset_none = true;
  } else if (has_mode && stove.has_value(codes::POWER_LEVEL)) {
    const float power_level = stove.get_number(codes::POWER_LEVEL);
    if (is_listed_level(power_level, highest_power_level)) {
      state.custom_preset = power_level_to_preset(static_cast<int>(power_level));
    } else {
      state.has_no_preset = true;
    }
  }
  if (stove.has_value(codes::STATE)) {
    const int stove_state = static_cast<int>(stove.get_number(codes::STATE));
    if (is_known_state(stove_state)) {
      state.action = to_climate_action(stove_state);
    }
  }
  return state;
}

}  // namespace ceza_modbus
