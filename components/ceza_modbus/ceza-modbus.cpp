#include "ceza-modbus.h"

#include <functional>
#include <string>

#include "esphome/components/network/ip_address.h"
#include "esphome/components/wifi/wifi_component.h"

namespace ceza_modbus {

RefreshedEntity::RefreshedEntity(CezaModbus *hub) {
  if (hub != nullptr) {
    hub->register_refreshed_entity(this);
  }
}

void CezaModbus::setup() {
  setup_bus(this->uart_, this->read_only_, this->send_board_info_);
  std::function<void(const std::string &)> publish_result;
  if (this->command_result_text_sensor_ != nullptr) {
    esphome::text_sensor::TextSensor *sensor = this->command_result_text_sensor_;
    publish_result = [sensor](const std::string &result) { sensor->publish_state(result); };
  }
  setup_stove(this->allow_unknown_firmware_, publish_result);

  this->set_interval("bus", BUS_LOOP_INTERVAL_MS,
                     [this]() { loop_bus(this->uart_, [this]() { return this->read_board_info(); }); });
  this->set_interval("stove", STOVE_LOOP_INTERVAL_MS, []() { loop_stove(); });
  this->set_interval("on_time", ON_TIME_LOOP_INTERVAL_MS, [this]() { update_on_time(this->read_timestamp()); });
  this->set_interval("refresh", REFRESH_LOOP_INTERVAL_MS, [this]() {
    if (!is_refresh_due()) {
      return;
    }
    for (RefreshedEntity *entity : this->refreshed_entities_) {
      entity->update();
    }
  });
}

uint32_t CezaModbus::read_timestamp() {
  const esphome::ESPTime now = this->time_->now();
  return now.is_valid() ? static_cast<uint32_t>(now.timestamp) : 0;
}

BoardInfo CezaModbus::read_board_info() {
  BoardInfo info;
  esphome::wifi::WiFiComponent *wifi = esphome::wifi::global_wifi_component;
  char ip_address[esphome::network::IP_ADDRESS_BUFFER_SIZE];
  wifi->get_ip_addresses()[0].str_to(ip_address);
  info.is_wifi_connected = wifi->is_connected() && parse_ip_address(ip_address, info.ip_address);
  if (info.is_wifi_connected) {
    char ssid[esphome::wifi::SSID_BUFFER_SIZE];
    info.ssid = wifi->wifi_ssid_to(ssid);
    info.signal_dbm = wifi->wifi_rssi();
  }
  const esphome::ESPTime now = this->time_->now();
  if (now.is_valid()) {
    info.local_time = static_cast<uint32_t>(now.timestamp + now.timezone_offset());
  }
  return info;
}

}  // namespace ceza_modbus
