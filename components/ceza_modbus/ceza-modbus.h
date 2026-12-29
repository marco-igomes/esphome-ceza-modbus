// The ceza_modbus hub: starts the master and the stove with the component's options, runs their loops, updates
// the polled entities at each refresh, and gives the entities the stove's limits at boot.
#pragma once

#include <cstdint>
#include <vector>

#include "ceza-bus-esphome.h"
#include "esphome/core/defines.h"
#include CEZA_TABLE_HEADER
#include "ceza-stove-esphome.h"
#include "ceza-stove-limits.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/time/real_time_clock.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"

namespace ceza_modbus {

// How often each loop runs.
constexpr uint32_t BUS_LOOP_INTERVAL_MS = 10;
constexpr uint32_t STOVE_LOOP_INTERVAL_MS = 50;
constexpr uint32_t ON_TIME_LOOP_INTERVAL_MS = 1000;
constexpr uint32_t REFRESH_LOOP_INTERVAL_MS = 20;
constexpr uint32_t LIMITS_LOOP_INTERVAL_MS = 100;

class CezaModbus;

// An entity the hub also updates at a refresh: when a value read from the stove changed, or a command ended.
class RefreshedEntity {
 public:
  explicit RefreshedEntity(CezaModbus *hub);
  virtual void update() = 0;

 protected:
  // Never deleted through this class: the hub keeps each entity for the board's life.
  ~RefreshedEntity() = default;
};

// An entity whose ranges or lists come from the stove's limits. Each one calls register_limits_listener(this) itself.
class LimitsListener {
 public:
  // Called once at boot, before any client connects; nullptr when the stove gave none.
  virtual void apply_limits(const StoveLimits *limits) = 0;

 protected:
  // Never deleted through this class, as RefreshedEntity.
  ~LimitsListener() = default;
};

class CezaModbus : public esphome::Component {
 public:
  CezaModbus();
  // Before Wi-Fi and the API: each client then gets the lists the stove's limits give.
  float get_setup_priority() const override { return esphome::setup_priority::DATA; }
  void setup() override;
  // With no LimitsListener nothing waits for the stove's limits.
  bool can_proceed() override {
    return this->limits_listeners_.empty() || this->limits_chooser_.source() != LimitsSource::WAITING;
  }

  void set_uart(esphome::uart::UARTComponent *uart) { this->uart_ = uart; }
  void set_time(esphome::time::RealTimeClock *clock) { this->time_ = clock; }
  void set_read_only(bool read_only) { this->read_only_ = read_only; }
  void set_allow_unknown_firmware(bool allow_unknown_firmware) {
    this->allow_unknown_firmware_ = allow_unknown_firmware;
  }
  void set_send_board_info(bool send_board_info) { this->send_board_info_ = send_board_info; }
  void set_allow_stove_to_stay_on_during_alarm(bool allow_stove_to_stay_on_during_alarm) {
    this->allow_stove_to_stay_on_during_alarm_ = allow_stove_to_stay_on_during_alarm;
  }
  // The text sensor that shows each command's result; none when the device file does not list it.
  void set_command_result_text_sensor(esphome::text_sensor::TextSensor *sensor) {
    this->command_result_text_sensor_ = sensor;
  }
  void set_limits_from_stove_binary_sensor(esphome::binary_sensor::BinarySensor *sensor) {
    this->limits_from_stove_binary_sensor_ = sensor;
  }
  void set_stove_limits_text_sensor(esphome::text_sensor::TextSensor *sensor) {
    this->stove_limits_text_sensor_ = sensor;
  }
  void register_refreshed_entity(RefreshedEntity *entity) { this->refreshed_entities_.push_back(entity); }
  void register_limits_listener(LimitsListener *listener) { this->limits_listeners_.push_back(listener); }

  // The limits the entities took at boot; nullptr while there are none.
  const StoveLimits *get_limits() const {
    return this->limits_chooser_.has_limits() ? &this->limits_chooser_.limits() : nullptr;
  }
  // The board's clock as a Unix timestamp, 0 while it is not set.
  uint32_t read_timestamp();

 protected:
  BoardInfo read_board_info();
  void update_limits();
  void publish_limits_status();

  esphome::uart::UARTComponent *uart_{nullptr};
  esphome::time::RealTimeClock *time_{nullptr};
  bool read_only_{true};
  bool allow_unknown_firmware_{false};
  bool send_board_info_{false};
  bool allow_stove_to_stay_on_during_alarm_{false};
  esphome::text_sensor::TextSensor *command_result_text_sensor_{nullptr};
  esphome::binary_sensor::BinarySensor *limits_from_stove_binary_sensor_{nullptr};
  esphome::text_sensor::TextSensor *stove_limits_text_sensor_{nullptr};
  std::vector<RefreshedEntity *> refreshed_entities_;
  std::vector<LimitsListener *> limits_listeners_;
  LimitsChooser limits_chooser_;
  uint32_t limits_wait_started_ms_{0};
};

}  // namespace ceza_modbus
