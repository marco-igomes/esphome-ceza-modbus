#include "stove-number.h"

namespace ceza_modbus {

void StoveNumber::update() {
  if (this->code_ == nullptr || this->is_not_available_) {
    return;
  }
  this->publish_state(get_number_if_connected(this->code_));
}

void StoveNumber::apply_limits(const StoveLimits *limits) {
  if (this->range_code_ == nullptr) {
    return;
  }
  const LimitRange *range = limits != nullptr ? limits->find(this->range_code_) : nullptr;
  if (range == nullptr) {
    this->is_not_available_ = true;
    this->set_internal(true);
    return;
  }
  this->traits.set_min_value(static_cast<float>(range->minimum));
  this->traits.set_max_value(static_cast<float>(range->maximum));
}

void StoveNumber::control(float value) {
  if (this->write_code_ == nullptr) {
    return;
  }
  send_number(stove(), this->hub_->get_limits(), this->range_code_, this->write_code_, this->second_write_code_, value,
              esphome::millis(), this->source_);
}

}  // namespace ceza_modbus
