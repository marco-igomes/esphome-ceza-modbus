#include "stove-climate.h"

#include <cmath>
#include <string>
#include <vector>

namespace ceza_modbus {

// The source a thermostat command names in the log.
constexpr const char *CLIMATE_SOURCE = "thermostat";
// The target temperature moves in whole degrees.
constexpr float TARGET_TEMPERATURE_STEP = 1.0f;

StoveClimate::StoveClimate(CezaModbus *hub) : RefreshedEntity(hub), hub_(hub) {
  hub->register_limits_listener(this);
  for (size_t index = 0; index < this->preset_texts_.size(); index++) {
    this->preset_texts_[index] = power_level_to_preset(static_cast<int>(index) + 1);
  }
  for (size_t index = 0; index < this->fan_mode_texts_.size(); index++) {
    this->fan_mode_texts_[index] = room_fan_level_to_custom_fan_mode(static_cast<int>(index) + 1);
  }
}

void StoveClimate::apply_limits(const StoveLimits *limits) {
  if (limits == nullptr || thermostat_limits_problem(*limits) != LimitsProblem::NONE) {
    this->is_not_available_ = true;
    this->set_internal(true);
    return;
  }
  std::vector<const char *> presets;
  std::vector<const char *> fan_modes;
  for (int level = 1; level <= limits->highest_power_level(); level++) {
    presets.push_back(this->preset_texts_[level - 1].c_str());
  }
  for (int level = 1; level < limits->room_fan_automatic_level(); level++) {
    fan_modes.push_back(this->fan_mode_texts_[level - 1].c_str());
  }
  presets.push_back(OTHER_LEVEL);
  fan_modes.push_back(OTHER_LEVEL);
  this->set_supported_custom_presets(presets);
  this->set_supported_custom_fan_modes(fan_modes);
}

void StoveClimate::update() {
  if (this->is_not_available_) {
    return;
  }
  const ClimateState state = read_climate_state(stove(), this->hub_->get_limits(), esphome::millis());
  if (this->has_read_state_ && state == this->read_state_) {
    return;
  }
  this->has_read_state_ = true;
  this->read_state_ = state;

  bool is_changed = false;
  if (state.is_heat.has_value()) {
    const esphome::climate::ClimateMode mode =
        *state.is_heat ? esphome::climate::CLIMATE_MODE_HEAT : esphome::climate::CLIMATE_MODE_OFF;
    is_changed |= mode != this->mode;
    this->mode = mode;
  }
  if (state.target_temperature.has_value()) {
    is_changed |= *state.target_temperature != this->target_temperature;
    this->target_temperature = *state.target_temperature;
  }
  const bool is_same_current_temperature =
      state.current_temperature == this->current_temperature ||
      (std::isnan(state.current_temperature) && std::isnan(this->current_temperature));
  is_changed |= !is_same_current_temperature;
  this->current_temperature = state.current_temperature;
  if (state.is_fan_auto) {
    is_changed |= this->set_fan_mode_(esphome::climate::CLIMATE_FAN_AUTO);
  } else if (state.custom_fan_mode.has_value()) {
    is_changed |= this->set_custom_fan_mode_(state.custom_fan_mode->c_str());
  }
  if (state.is_preset_none) {
    is_changed |= this->set_preset_(esphome::climate::CLIMATE_PRESET_NONE);
  } else if (state.custom_preset.has_value()) {
    is_changed |= this->set_custom_preset_(state.custom_preset->c_str());
  }
  if (state.action.has_value()) {
    is_changed |= *state.action != this->action;
    this->action = *state.action;
  }
  if (is_changed) {
    this->publish_state();
  }
}

esphome::climate::ClimateTraits StoveClimate::traits() {
  esphome::climate::ClimateTraits traits;
  traits.add_feature_flags(esphome::climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE |
                           esphome::climate::CLIMATE_SUPPORTS_ACTION);
  traits.add_supported_mode(esphome::climate::CLIMATE_MODE_OFF);
  traits.add_supported_mode(esphome::climate::CLIMATE_MODE_HEAT);
  traits.add_supported_fan_mode(esphome::climate::CLIMATE_FAN_AUTO);
  traits.add_supported_preset(esphome::climate::CLIMATE_PRESET_NONE);
  const StoveLimits *limits = this->hub_->get_limits();
  const LimitRange *target = limits != nullptr ? limits->find(codes::TARGET_TEMPERATURE) : nullptr;
  if (target != nullptr) {
    traits.set_visual_min_temperature(static_cast<float>(target->minimum));
    traits.set_visual_max_temperature(static_cast<float>(target->maximum));
  }
  traits.set_visual_temperature_step(TARGET_TEMPERATURE_STEP);
  return traits;
}

void StoveClimate::control(const esphome::climate::ClimateCall &call) {
  ClimateChange change;
  const auto mode = call.get_mode();
  change.is_off = mode.has_value() && *mode == esphome::climate::CLIMATE_MODE_OFF;
  change.is_heat = mode.has_value() && *mode == esphome::climate::CLIMATE_MODE_HEAT;
  const auto target_temperature = call.get_target_temperature();
  if (target_temperature.has_value()) {
    change.target_temperature = *target_temperature;
  }
  const auto fan_mode = call.get_fan_mode();
  change.is_fan_auto = fan_mode.has_value() && *fan_mode == esphome::climate::CLIMATE_FAN_AUTO;
  if (call.has_custom_fan_mode()) {
    change.custom_fan_mode = std::string(call.get_custom_fan_mode().c_str(), call.get_custom_fan_mode().size());
  }
  const auto preset = call.get_preset();
  change.is_preset_none = preset.has_value() && *preset == esphome::climate::CLIMATE_PRESET_NONE;
  if (call.has_custom_preset()) {
    change.custom_preset = std::string(call.get_custom_preset().c_str(), call.get_custom_preset().size());
  }
  send_climate_change(stove(), change, this->hub_->get_limits(), esphome::millis(), CLIMATE_SOURCE);
}

}  // namespace ceza_modbus
