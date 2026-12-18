// The component's numbers: a setting of the stove by Ceza code, read back and sent through the stove's checks.
#pragma once

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/number/number.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// Shows the value read, unknown while disconnected or unread; updated at its interval and at each refresh.
class StoveNumber : public esphome::number::Number, public esphome::PollingComponent, public RefreshedEntity {
 public:
  explicit StoveNumber(CezaModbus *hub) : RefreshedEntity(hub) {}
  void set_code(const char *code) { this->code_ = code; }
  void set_write_code(const char *code) { this->write_code_ = code; }
  // The second of two adjacent settings that take the same value in one write.
  void set_second_write_code(const char *code) { this->second_write_code_ = code; }
  void set_source(const char *source) { this->source_ = source; }
  void update() override;

 protected:
  void control(float value) override;

  const char *code_{nullptr};
  const char *write_code_{nullptr};
  const char *second_write_code_{nullptr};
  const char *source_{""};
};

}  // namespace ceza_modbus
