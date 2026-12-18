#include "stove-button.h"

namespace ceza_modbus {

void StoveButton::press_action() {
  switch (this->action_) {
    case ButtonAction::CLEAR_ALARM:
      send_clear_alarm(this->source_);
      return;
    case ButtonAction::RESET_SERVICE_TIME:
      send_command("D005", 0.0f, this->source_);
      return;
    case ButtonAction::LOG_VALUES:
      start_logging_values();
      return;
  }
}

}  // namespace ceza_modbus
