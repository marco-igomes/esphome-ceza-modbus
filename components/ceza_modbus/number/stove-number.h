// The component's numbers: a setting of the stove by Ceza code, read back and sent through the stove's checks.
#pragma once

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/number/number.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// Shows the value read, unknown while disconnected or unread; updated at its interval and at each refresh.
// A number with a range code takes its range from the stove's limits.
class StoveNumber : public esphome::number::Number,
                    public esphome::PollingComponent,
                    public RefreshedEntity,
                    public LimitsListener {
 public:
  // Only a number with a range code waits for the stove's limits: it registers in set_range_code.
  explicit StoveNumber(CezaModbus *hub) : RefreshedEntity(hub), LimitsListener(nullptr), hub_(hub) {}
  void set_code(const char *code) { this->code_ = code; }
  // The code whose limits are the range.
  void set_range_code(const char *code) {
    this->range_code_ = code;
    this->hub_->register_limits_listener(this);
  }
  void set_write_code(const char *code) { this->write_code_ = code; }
  // The second of two adjacent settings that take the same value in one write.
  void set_second_write_code(const char *code) { this->second_write_code_ = code; }
  void set_source(const char *source) { this->source_ = source; }
  void update() override;
  void apply_limits(const StoveLimits *limits) override;

 protected:
  void control(float value) override;

  CezaModbus *hub_;
  const char *code_{nullptr};
  const char *range_code_{nullptr};
  const char *write_code_{nullptr};
  const char *second_write_code_{nullptr};
  const char *source_{""};
  // Set when the stove gave no usable range at boot: no client gets the number until the next boot.
  bool is_not_available_{false};
};

}  // namespace ceza_modbus
