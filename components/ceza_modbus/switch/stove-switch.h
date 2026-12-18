// The component's switches: an on/off code of the stove, sent through the stove's checks.
#pragma once

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/switch/switch.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// Shows the code read at every loop; keeps its last state while unread. "On" of F000 is a stove start.
class StoveSwitch : public esphome::switch_::Switch, public esphome::Component {
 public:
  void set_code(const char *code);
  void set_source(const char *source) { this->source_ = source; }
  // Restores no state: a restart of the board must not send a command.
  void setup() override {}
  void loop() override;

 protected:
  void write_state(bool state) override;

  const char *code_{nullptr};
  bool is_motor_run_{false};
  bool is_stove_power_{false};
  const char *source_{""};
};

}  // namespace ceza_modbus
