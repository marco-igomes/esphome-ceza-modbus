#include "ceza-modbus.h"

#include <functional>
#include <optional>
#include <string>

#include "esphome/core/application.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32
#include <esp_system.h>

#include "esphome/components/network/ip_address.h"
#include "esphome/components/wifi/wifi_component.h"
#else
#include <cstdlib>
#endif

namespace ceza_modbus {

static const char *const HUB_TAG = "ceza_modbus";

#ifndef USE_ESP32
// The host platform has no reset reason: a test sets this variable when it starts a program again after its restart
static const char *const SOFTWARE_RESTART_VARIABLE = "CEZA_MODBUS_SOFTWARE_RESTART";
#endif

// True when this boot follows a restart by software, such as the hub's own restart for the stove's limits.
static bool is_software_restart() {
#ifdef USE_ESP32
  return esp_reset_reason() == ESP_RST_SW;
#else
  return std::getenv(SOFTWARE_RESTART_VARIABLE) != nullptr;
#endif
}

RefreshedEntity::RefreshedEntity(CezaModbus *hub) { hub->register_refreshed_entity(this); }

CezaModbus::CezaModbus() : limits_chooser_(LIMITS_WAIT_MS, !is_software_restart()) {}

void CezaModbus::setup() {
  setup_bus(this->uart_, this->read_only_, this->send_board_info_);
  std::function<void(const std::string &)> publish_result;
  if (this->command_result_text_sensor_ != nullptr) {
    esphome::text_sensor::TextSensor *sensor = this->command_result_text_sensor_;
    // Published in the next loop, so a command sent from the result's on_value starts after this one, not inside it
    publish_result = [this, sensor](const std::string &result) {
      this->defer([sensor, result]() { sensor->publish_state(result); });
    };
  }
  setup_stove(this->allow_unknown_firmware_, this->allow_stove_to_stay_on_during_alarm_, publish_result);
  this->limits_wait_started_ms_ = esphome::millis();

  this->set_interval("bus", BUS_LOOP_INTERVAL_MS,
                     [this]() { loop_bus(this->uart_, [this]() { return this->read_board_info(); }); });
  this->set_interval("stove", STOVE_LOOP_INTERVAL_MS, []() { loop_stove(); });
  this->set_interval("on_time", ON_TIME_LOOP_INTERVAL_MS, [this]() { update_on_time(this->read_timestamp()); });
  if (this->limits_listeners_.empty()) {
    this->publish_limits_status();
  } else {
    this->set_interval("limits", LIMITS_LOOP_INTERVAL_MS, [this]() { this->update_limits(); });
  }
  this->set_interval("refresh", REFRESH_LOOP_INTERVAL_MS, [this]() {
    // Nothing before the boot wait ends; the first refresh can still come before the entities' setup
    if (!this->can_proceed() || !is_refresh_due()) {
      return;
    }
    for (RefreshedEntity *entity : this->refreshed_entities_) {
      entity->update();
    }
  });
}

void CezaModbus::update_limits() {
  const std::optional<StoveLimits> read = read_stove_limits(bus(), code_table());
  const LimitsStep step =
      this->limits_chooser_.update(read, esphome::millis() - this->limits_wait_started_ms_, stove().is_idle());
  if (step.is_applied) {
    const StoveLimits *limits = this->get_limits();
    if (limits == nullptr) {
      ESP_LOGW(HUB_TAG,
               "the stove gave no limits in %u s: the thermostat and the numbers with a stove range are not "
               "available",
               static_cast<unsigned>(LIMITS_WAIT_MS / 1000));
    } else {
      ESP_LOGI(HUB_TAG, "stove limits read %u ms after boot", static_cast<unsigned>(esphome::millis()));
      for (const char *code : LIMIT_CODES) {
        LimitRange range;
        const LimitsProblem problem = read_limit(bus(), code_table(), code, range);
        if (problem != LimitsProblem::NONE) {
          ESP_LOGW(HUB_TAG, "stove limits of %s not used: %s", code, limits_problem_to_string(problem));
        }
      }
      const LimitsProblem thermostat_problem = thermostat_limits_problem(*limits);
      if (thermostat_problem != LimitsProblem::NONE) {
        ESP_LOGW(HUB_TAG, "the thermostat is not available: %s", limits_problem_to_string(thermostat_problem));
      }
    }
    for (LimitsListener *listener : this->limits_listeners_) {
      listener->apply_limits(limits);
    }
  }
  if (step.is_reboot_due) {
    ESP_LOGW(HUB_TAG, "stove limits read after the boot wait: restarting once so every client gets the entities");
    esphome::App.safe_reboot();
  }
  if (step.is_restart_needed) {
    ESP_LOGW(HUB_TAG,
             "stove limits read after the boot wait: restart the board to get the thermostat and the numbers");
  }
  if (step.is_changed) {
    ESP_LOGW(HUB_TAG, "the stove gives other limits than at boot: restart the board");
  }
  if (step.is_status_changed) {
    this->publish_limits_status();
  }
}

void CezaModbus::publish_limits_status() {
  if (this->limits_from_stove_binary_sensor_ != nullptr) {
    this->limits_from_stove_binary_sensor_->publish_state(this->limits_chooser_.is_same_as_stove());
  }
  if (this->stove_limits_text_sensor_ != nullptr) {
    this->stove_limits_text_sensor_->publish_state(
        this->limits_chooser_.has_limits() ? stove_limits_to_string(this->limits_chooser_.limits()) : "none");
  }
}

uint32_t CezaModbus::read_timestamp() {
  const esphome::ESPTime now = this->time_->now();
  return now.is_valid() ? static_cast<uint32_t>(now.timestamp) : 0;
}

BoardInfo CezaModbus::read_board_info() {
  BoardInfo info;
#ifdef USE_ESP32
  esphome::wifi::WiFiComponent *wifi = esphome::wifi::global_wifi_component;
  char ip_address[esphome::network::IP_ADDRESS_BUFFER_SIZE];
  wifi->get_ip_addresses()[0].str_to(ip_address);
  info.is_wifi_connected = wifi->is_connected() && parse_ip_address(ip_address, info.ip_address);
  if (info.is_wifi_connected) {
    char ssid[esphome::wifi::SSID_BUFFER_SIZE];
    info.ssid = wifi->wifi_ssid_to(ssid);
    info.signal_dbm = wifi->wifi_rssi();
  }
#endif
  const esphome::ESPTime now = this->time_->now();
  if (now.is_valid()) {
    info.local_time = static_cast<uint32_t>(now.timestamp + now.timezone_offset());
  }
  return info;
}

}  // namespace ceza_modbus
