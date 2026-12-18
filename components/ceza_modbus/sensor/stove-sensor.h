// The component's sensors: readings of the stove by Ceza code, and the counters of the bus and the stove.
#pragma once

#include "esphome/components/ceza_modbus/ceza-modbus.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// What a sensor reads: one code, or a value the board works out.
enum class SensorReading { CODE, CURRENT_ON_TIME, HOURS_UNTIL_SERVICE, COMBUSTION_AIRFLOW, PELLET_FEEDER_RATIO };

// A reading, unknown while disconnected or unread; updated at its interval and at each refresh.
class StoveSensor : public esphome::sensor::Sensor, public esphome::PollingComponent, public RefreshedEntity {
 public:
  explicit StoveSensor(CezaModbus *hub) : RefreshedEntity(hub), hub_(hub) {}
  void set_reading(SensorReading reading) { this->reading_ = reading; }
  void set_code(const char *code) { this->code_ = code; }
  void update() override;

 protected:
  float read_value();

  CezaModbus *hub_;
  SensorReading reading_{SensorReading::CODE};
  const char *code_{nullptr};
};

// Which counter since boot a counter sensor reads.
enum class Counter { REQUESTS, FAILED_REQUESTS, COMMANDS };

// A counter since boot, updated at its interval only.
class StoveCounterSensor : public esphome::sensor::Sensor, public esphome::PollingComponent {
 public:
  void set_counter(Counter counter) { this->counter_ = counter; }
  void update() override;

 protected:
  Counter counter_{Counter::REQUESTS};
};

}  // namespace ceza_modbus
