// A time source a test can stop: the computer's clock, or no time after set_has_time(false).
#pragma once

#include <ctime>

#include "esphome/components/time/real_time_clock.h"

namespace test_clock {

class TestClock : public esphome::time::RealTimeClock {
 public:
  void update() override {}
  // 0 reads as a time that is not valid, as on a board that has no time yet.
  time_t timestamp_now() override { return this->has_time_ ? ::time(nullptr) : 0; }
  void set_has_time(bool has_time) { this->has_time_ = has_time; }

 protected:
  bool has_time_{true};
};

}  // namespace test_clock
