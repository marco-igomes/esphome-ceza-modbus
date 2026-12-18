// The ceza_modbus hub: starts the master and the stove with the component's options, runs their loops, and
// updates the polled entities at each refresh.
#pragma once

#include <cstdint>
#include <vector>

#include "ceza-bus-esphome.h"
#include "esphome/core/defines.h"
#include CEZA_TABLE_HEADER
#include "ceza-stove-esphome.h"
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

class CezaModbus;

// An entity the hub also updates at a refresh: when a value read from the stove changed, or a command ended.
class RefreshedEntity {
 public:
  explicit RefreshedEntity(CezaModbus *hub);
  virtual ~RefreshedEntity() = default;
  virtual void update() = 0;
};

class CezaModbus : public esphome::Component {
 public:
  void setup() override;

  void set_uart(esphome::uart::UARTComponent *uart) { this->uart_ = uart; }
  void set_time(esphome::time::RealTimeClock *clock) { this->time_ = clock; }
  void set_read_only(bool read_only) { this->read_only_ = read_only; }
  void set_allow_unknown_firmware(bool allow_unknown_firmware) {
    this->allow_unknown_firmware_ = allow_unknown_firmware;
  }
  void set_send_board_info(bool send_board_info) { this->send_board_info_ = send_board_info; }
  void set_highest_power_level(int level) { this->highest_power_level_ = level; }
  void set_room_fan_automatic_level(int level) { this->room_fan_automatic_level_ = level; }
  // The text sensor that shows each command's result; none when the device file does not list it.
  void set_command_result_text_sensor(esphome::text_sensor::TextSensor *sensor) {
    this->command_result_text_sensor_ = sensor;
  }
  void register_refreshed_entity(RefreshedEntity *entity) { this->refreshed_entities_.push_back(entity); }

  int get_highest_power_level() const { return this->highest_power_level_; }
  int get_room_fan_automatic_level() const { return this->room_fan_automatic_level_; }
  // The board's clock as a Unix timestamp, 0 while it is not set.
  uint32_t read_timestamp();

 protected:
  BoardInfo read_board_info();

  esphome::uart::UARTComponent *uart_{nullptr};
  esphome::time::RealTimeClock *time_{nullptr};
  bool read_only_{true};
  bool allow_unknown_firmware_{false};
  bool send_board_info_{false};
  // 0 until the options set them: no level is valid then.
  int highest_power_level_{0};
  int room_fan_automatic_level_{0};
  esphome::text_sensor::TextSensor *command_result_text_sensor_{nullptr};
  std::vector<RefreshedEntity *> refreshed_entities_;
};

}  // namespace ceza_modbus
