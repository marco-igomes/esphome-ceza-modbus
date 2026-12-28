// The component's selects: an on/off code of the stove as two options, sent through the stove's checks.
#pragma once

#include <cstddef>

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/select/select.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// Option 0 is the code's 0, option 1 its 1. Keeps its last option while the code is unread; updated at its
// interval and at each refresh.
class StoveSelect : public esphome::select::Select, public esphome::PollingComponent, public RefreshedEntity {
 public:
  explicit StoveSelect(CezaModbus *hub) : RefreshedEntity(hub) {}
  void set_code(const char *code) { this->code_ = code; }
  void set_source(const char *source) { this->source_ = source; }
  void update() override;

 protected:
  void control(size_t index) override;

  const char *code_{nullptr};
  const char *source_{""};
};

}  // namespace ceza_modbus
