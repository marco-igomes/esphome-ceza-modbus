// ESPHome binding of the stove (ceza-stove.h): one ceza_modbus::Stove on the board's master, the current on
// time persisted in NVS, and the helpers the entities call.
//
// Naming: get_, has_ and is_ read a value from the stove and send nothing; send_ sends a command to the stove.
// Every send_ takes a source, the entity or path that asked, for the log.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>

#include "ceza-bus-esphome.h"
#include "ceza-stove.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/optional.h"
#include "nvs.h"

namespace ceza_modbus {

static const char *const STOVE_TAG = "ceza_stove";
// NVS location of the current on time: the Unix timestamps the stove was last turned on and off.
static const char *const STORAGE_NAMESPACE = "ceza_modbus";
static const char *const STORAGE_ON_TIME_STARTED_KEY = "on_started_at";
static const char *const STORAGE_ON_TIME_ENDED_KEY = "on_ended_at";
// Codes logged per loop_stove() call while "Log stove values" runs: more lines at once stall the loop.
constexpr size_t VALUES_PER_LOG_PAGE = 10;
// Entities show a changed stove value at most this often; a command result shows at once.
constexpr uint32_t REFRESH_INTERVAL_MS = 1000;

// The singleton stove of this board.
inline Stove &stove() {
  static Stove instance(bus(), code_table());
  return instance;
}

// The current on time of this board's stove.
inline OnTime &on_time() {
  static OnTime instance;
  return instance;
}

// PERSISTENCE

// Writes the current on time to NVS. Returns true when it was written.
inline bool save_on_time() {
  nvs_handle_t storage;
  if (nvs_open(STORAGE_NAMESPACE, NVS_READWRITE, &storage) != ESP_OK) {
    ESP_LOGW(STOVE_TAG, "on time not saved: nvs_open failed");
    return false;
  }
  const bool is_saved = nvs_set_u32(storage, STORAGE_ON_TIME_STARTED_KEY, on_time().started_at) == ESP_OK &&
                        nvs_set_u32(storage, STORAGE_ON_TIME_ENDED_KEY, on_time().ended_at) == ESP_OK &&
                        nvs_commit(storage) == ESP_OK;
  nvs_close(storage);
  if (!is_saved) {
    ESP_LOGW(STOVE_TAG, "on time not saved: NVS write failed");
  }
  return is_saved;
}

// Loads the current on time persisted before the last reboot. A missing key leaves its timestamp at 0.
inline void load_on_time() {
  nvs_handle_t storage;
  if (nvs_open(STORAGE_NAMESPACE, NVS_READONLY, &storage) != ESP_OK) {
    return;
  }
  nvs_get_u32(storage, STORAGE_ON_TIME_STARTED_KEY, &on_time().started_at);
  nvs_get_u32(storage, STORAGE_ON_TIME_ENDED_KEY, &on_time().ended_at);
  nvs_close(storage);
}

// Initialises the stove at boot: loads the persisted on time, logs every command taken and every result with its
// source, and hands each result to `publish_result`, such as a text sensor's publish_state.
inline void setup_stove(bool allow_unknown_firmware, std::function<void(const std::string &)> publish_result) {
  stove().allow_unknown_firmware = allow_unknown_firmware;
  stove().on_command_taken = [](const std::string &text) { ESP_LOGI(STOVE_TAG, "command %s", text.c_str()); };
  stove().on_command_result = [publish_result](const std::string &result, const std::string &source) {
    ESP_LOGI(STOVE_TAG, "command %s (from %s)", result.c_str(), source.c_str());
    if (publish_result) {
      publish_result(result);
    }
  };
  load_on_time();
  if (allow_unknown_firmware) {
    ESP_LOGW(STOVE_TAG, "writes allowed whatever the controller firmware is");
  }
}

// LOG STOVE VALUES

// The next row "Log stove values" logs; past the table's last row while it does not run.
inline size_t &next_logged_row() {
  static size_t next_row = SIZE_MAX;
  return next_row;
}

// Starts logging every code of the table with its value, and the limits of the settings, a few codes per
// loop_stove() call. Sends nothing to the stove.
inline void start_logging_values() {
  next_logged_row() = 0;
  ESP_LOGI(STOVE_TAG, "values of the %s table, %u codes; controller firmware %s", stove().table().family,
           static_cast<unsigned>(stove().table().row_count),
           stove().has_value(codes::FIRMWARE) ? stove().get_string(codes::FIRMWARE).c_str() : "not read");
}

// Logs the next VALUES_PER_LOG_PAGE codes while "Log stove values" runs.
inline void log_values_page() {
  const CodeTable &table = stove().table();
  size_t &next_row = next_logged_row();
  if (next_row >= table.row_count) {
    return;
  }
  const size_t end_row = std::min(next_row + VALUES_PER_LOG_PAGE, table.row_count);
  for (size_t index = next_row; index < end_row; index++) {
    const CodeRow &row = table.rows[index];
    if (is_private_row(bus_profile(), row)) {
      ESP_LOGI(STOVE_TAG, "value %s not logged: private", row.code);
      continue;
    }
    const std::string value = stove().has_value(row.code) ? stove().get_string(row.code) : std::string("not read");
    RegisterLimits limits;
    const bool has_limits = row.write == WriteMethod::REGISTER && row.location == ValueLocation::HOLDING_REGISTER &&
                            bus().read_limits(row.address, limits) && !limits.is_whole_range();
    if (has_limits) {
      ESP_LOGI(STOVE_TAG, "value %s=%s limits %d to %d step %u", row.code, value.c_str(),
               static_cast<int>(limits.minimum), static_cast<int>(limits.maximum),
               static_cast<unsigned>(limits.step));
    } else {
      ESP_LOGI(STOVE_TAG, "value %s=%s", row.code, value.c_str());
    }
  }
  next_row = end_row;
  if (next_row >= table.row_count) {
    ESP_LOGI(STOVE_TAG, "values end");
  }
}

// To call every few milliseconds: ends the commands the stove reported or did not report in time, logs the
// next page of values, and says when the controller firmware is not one the table was measured on.
inline void loop_stove() {
  static int shown_firmware_state = -1;
  stove().loop(esphome::millis());
  log_values_page();
  if (!stove().has_value(codes::FIRMWARE)) {
    return;
  }
  const int firmware_state = stove().is_firmware_measured() ? 1 : 0;
  if (firmware_state != shown_firmware_state) {
    shown_firmware_state = firmware_state;
    if (firmware_state == 0) {
      ESP_LOGW(STOVE_TAG, "controller firmware %s is not one the %s table was measured on: %s",
               stove().get_string(codes::FIRMWARE).c_str(), stove().table().family,
               stove().allow_unknown_firmware ? "writes allowed by stove_allow_unknown_firmware"
                                              : "every write is refused");
    }
  }
}

// True when the stove file's entities should update now (EntityRefresh::is_due).
inline bool is_refresh_due() {
  static EntityRefresh refresh = {REFRESH_INTERVAL_MS};
  return refresh.is_due(bus().data_version(), stove().command_result_count, esphome::millis());
}

// ON TIME

// Records the stove turning on or off in the current on time (ceza_modbus::update_on_time), and persists it.
// `timestamp` is the board's clock as a Unix timestamp, 0 while it is not set.
inline void update_on_time(uint32_t timestamp) {
  if (update_on_time(on_time(), stove(), esphome::millis(), timestamp)) {
    save_on_time();
    ESP_LOGI(STOVE_TAG, "on time %s", on_time().is_running() ? "started" : "ended");
  }
}

// The hours of the current on time (OnTime::hours). NAN (unknown) while it runs and the clock is not set.
inline float get_current_on_time_hours(uint32_t timestamp) {
  if (on_time().is_running() && timestamp == 0) {
    return NAN;
  }
  return on_time().hours(timestamp);
}

// READERS: get_, has_, is_

inline bool has_value(const char *code) { return stove().has_value(code); }

// True when an on/off code reads on. False while unread.
inline bool is_on(const char *code) { return stove().is_on(code); }

// The code's value as a float. NAN when unread or not numeric.
inline float get_number(const char *code) { return stove().get_number(code); }

// Like get_number, but NAN (unknown) while disconnected. For a sensor or a number.
inline float get_number_if_connected(const char *code) {
  return stove().get_number_if_connected(code, esphome::millis());
}

// The code's value for a text sensor: "unknown" while disconnected or unread (Stove::get_text_if_connected).
// `to_string`, when given, converts the code's number.
inline esphome::optional<std::string> get_text_if_connected(const char *code,
                                                            std::string (*to_string)(int) = nullptr) {
  return stove().get_text_if_connected(code, esphome::millis(), to_string);
}

// The value of an on/off code for a binary sensor: true when it reads a number other than 0, so for D012 the
// same as has_alarm(). No value, and `sensor` invalidated, while disconnected or unread.
template<typename BinarySensor>
esphome::optional<bool> get_bool_if_connected(const char *code, BinarySensor *sensor) {
  if (!stove().has_value_if_connected(code, esphome::millis())) {
    if (sensor->has_state()) {
      sensor->invalidate_state();
    }
    return {};
  }
  return stove().is_on(code);
}

// The value of an on/off code; no value while unread. A switch has no unknown state: while disconnected it
// keeps what it last showed.
inline esphome::optional<bool> get_bool(const char *code) {
  if (!has_value(code)) {
    return {};
  }
  return stove().is_on(code);
}

// The value of the pellet loading (D100) or burner cleaning (D104) switch, as `code` names it
// (Stove::is_motor_run_shown_on). No value while the logic state (D006) or the feeder bit (D100) is unread.
inline esphome::optional<bool> get_motor_run_bool(const char *code) {
  if (!stove().is_motor_run_read()) {
    return {};
  }
  return stove().is_motor_run_shown_on(code, esphome::millis());
}

// True while the stove reports an alarm.
inline bool has_alarm() { return stove().has_alarm(); }

// True while the stove's state (D009) was read and is a value the profile names.
inline bool has_known_state() {
  return has_value(codes::STATE) && is_known_state(static_cast<int>(get_number(codes::STATE)));
}

// COMMANDS: send_
// Each returns false when nothing was sent; the last command result says why.

inline bool send_command(const char *code, float value, const char *source) {
  return stove().send_command(code, value, esphome::millis(), source);
}

// Sets an on/off code.
inline bool send_on(const char *code, const char *source) { return send_command(code, 1.0f, source); }
inline bool send_off(const char *code, const char *source) { return send_command(code, 0.0f, source); }

// Sends one value to two settings of adjacent registers in one write (Stove::send_command_pair).
inline bool send_command_pair(const char *first_code, const char *second_code, float value, const char *source) {
  return stove().send_command_pair(first_code, second_code, value, esphome::millis(), source);
}

// Starts the stove; refused while an alarm is present or unread, or a motor run is on or starting
// (Stove::send_start).
inline bool send_start(const char *source) { return stove().send_start(esphome::millis(), source); }

// Clears the alarm, then starts the stove (Stove::send_clear_alarm_and_start).
inline bool send_clear_alarm_and_start(const char *source) {
  return stove().send_clear_alarm_and_start(esphome::millis(), source);
}

// Ends a command that was not sent, such as a preset with no power level, so its result shows.
inline bool report_not_sent(const char *code, float value, CommandResult result, const char *source) {
  return stove().report_not_sent(code, value, result, source);
}

}  // namespace ceza_modbus
