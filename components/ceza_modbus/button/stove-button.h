// The component's buttons: one command of the stove each, sent through the stove's checks, or a log of the values.
#pragma once

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/button/button.h"

namespace ceza_modbus {

// What a button does.
enum class ButtonAction { CLEAR_ALARM, RESET_SERVICE_TIME, LOG_VALUES };

class StoveButton : public esphome::button::Button {
 public:
  void set_action(ButtonAction action) { this->action_ = action; }
  void set_source(const char *source) { this->source_ = source; }

 protected:
  void press_action() override;

  ButtonAction action_{ButtonAction::LOG_VALUES};
  const char *source_{""};
};

}  // namespace ceza_modbus
