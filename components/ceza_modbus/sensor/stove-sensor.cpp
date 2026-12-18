#include "stove-sensor.h"

#include <cmath>

namespace ceza_modbus {

// Reads D154 as cubic feet per minute and shows cubic metres per hour.
constexpr float CUBIC_METRES_PER_HOUR_IN_A_CUBIC_FOOT_PER_MINUTE = 1.699f;

float StoveSensor::read_value() {
  switch (this->reading_) {
    case SensorReading::CODE:
      return this->code_ == nullptr ? NAN : get_number_if_connected(this->code_);
    case SensorReading::CURRENT_ON_TIME:
      return is_connected() ? get_current_on_time_hours(this->hub_->read_timestamp()) : NAN;
    case SensorReading::HOURS_UNTIL_SERVICE: {
      const float interval_hours = get_number_if_connected("C101");
      return interval_hours - get_number_if_connected("D005");
    }
    case SensorReading::COMBUSTION_AIRFLOW: {
      const float airflow = get_number_if_connected("D154");
      return std::ceil(airflow * CUBIC_METRES_PER_HOUR_IN_A_CUBIC_FOOT_PER_MINUTE);
    }
    case SensorReading::PELLET_FEEDER_RATIO: {
      const float time_on = get_number_if_connected("D150");
      const float time_off = get_number_if_connected("D151");
      if (std::isnan(time_on) || std::isnan(time_off) || time_on + time_off <= 0.0f) {
        return NAN;
      }
      return time_on / (time_on + time_off) * 100.0f;
    }
  }
  return NAN;
}

void StoveSensor::update() { this->publish_state(this->read_value()); }

void StoveCounterSensor::update() {
  switch (this->counter_) {
    case Counter::REQUESTS:
      this->publish_state(static_cast<float>(bus().request_count));
      return;
    case Counter::FAILED_REQUESTS:
      this->publish_state(static_cast<float>(bus().failed_request_count));
      return;
    case Counter::COMMANDS:
      this->publish_state(static_cast<float>(stove().commands_taken_count));
      return;
  }
}

}  // namespace ceza_modbus
