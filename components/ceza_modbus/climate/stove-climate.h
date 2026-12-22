// The component's thermostat: one climate entity over the stove's start, target, power level, fan and mode.
#pragma once

#include <array>
#include <string>

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/ceza_modbus/ceza-stove-climate.h"
#include "esphome/components/climate/climate.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// Shows only values read from the stove, and keeps its last values while they are unread. Sends one state
// update when something it shows changed. Restores nothing at boot.
// Its presets, fan modes and target range come from the stove's limits.
class StoveClimate : public esphome::climate::Climate,
                     public esphome::PollingComponent,
                     public RefreshedEntity,
                     public LimitsListener {
 public:
  explicit StoveClimate(CezaModbus *hub);
  void update() override;
  void apply_limits(const StoveLimits *limits) override;

 protected:
  esphome::climate::ClimateTraits traits() override;
  void control(const esphome::climate::ClimateCall &call) override;

  CezaModbus *hub_;
  // The lists point at these texts: set once, they last as long as the board runs.
  std::array<std::string, HIGHEST_LISTED_POWER_LEVEL> preset_texts_;
  std::array<std::string, HIGHEST_ROOM_FAN_AUTOMATIC_LEVEL - 1> fan_mode_texts_;
  ClimateState read_state_;
  bool has_read_state_{false};
  // Set when the stove gave no usable limits at boot: no client gets the thermostat until the next boot.
  bool is_not_available_{false};
};

}  // namespace ceza_modbus
