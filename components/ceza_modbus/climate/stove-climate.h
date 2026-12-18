// The component's thermostat: one climate entity over the stove's start, target, power level, fan and mode.
#pragma once

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/ceza_modbus/ceza-stove-climate.h"
#include "esphome/components/climate/climate.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// Shows only values read from the stove, and keeps its last values while they are unread. Sends one state
// update when something it shows changed. Restores nothing at boot.
class StoveClimate : public esphome::climate::Climate, public esphome::PollingComponent, public RefreshedEntity {
 public:
  explicit StoveClimate(CezaModbus *hub) : RefreshedEntity(hub), hub_(hub) {}
  void set_target_temperature_range(float minimum, float maximum) {
    this->target_temperature_min_ = minimum;
    this->target_temperature_max_ = maximum;
  }
  void update() override;

 protected:
  esphome::climate::ClimateTraits traits() override;
  void control(const esphome::climate::ClimateCall &call) override;

  CezaModbus *hub_;
  float target_temperature_min_{0.0f};
  float target_temperature_max_{0.0f};
  ClimateState read_state_;
  bool has_read_state_{false};
};

}  // namespace ceza_modbus
