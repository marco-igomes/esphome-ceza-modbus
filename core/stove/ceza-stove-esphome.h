// ESPHome binding of the stove (ceza-stove.h): one ceza_modbus::Stove on the board's master, the current on
// time persisted in NVS, and the get_ and send_ helpers the entities call.
//
// Naming: get_ returns a value read from the stove and sends nothing; send_ sends a command to the stove.
#pragma once

#include <cmath>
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
// Codes logged per dump_statuses_page() call: a larger batch overflows the log buffer.
constexpr size_t STATUSES_PER_DUMP_PAGE = 100;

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

// Initialises the stove at boot: loads the persisted on time, and logs every command result.
inline void setup_stove() {
  stove().on_command_result = [](const std::string &result) { ESP_LOGI(STOVE_TAG, "command %s", result.c_str()); };
  load_on_time();
}

// To call every few milliseconds: ends the commands the stove reported or did not report in time.
inline void loop_stove() { stove().loop(esphome::millis()); }

// ON TIME

// Records the stove turning on or off in the current on time, and persists it. `timestamp` is the board's
// clock as a Unix timestamp, 0 while it is not set. Records nothing with no clock, while disconnected or
// before the stove's state was read.
inline void update_on_time(uint32_t timestamp) {
  if (timestamp == 0 || !is_connected() || !stove().has_status(codes::STATE)) {
    return;
  }
  const int state = static_cast<int>(stove().get_number(codes::STATE));
  if (on_time().update(is_burning_state(state), timestamp)) {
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

// DUMP

// Logs the next STATUSES_PER_DUMP_PAGE codes of the table with their values, wrapping to the first after the
// last. Sends nothing to the stove.
inline void dump_statuses_page() {
  static size_t next_index = 0;
  const CodeTable &table = stove().table();
  if (next_index >= table.row_count) {
    next_index = 0;
  }
  ESP_LOGI(STOVE_TAG, "statuses from %u of %u", static_cast<unsigned>(next_index),
           static_cast<unsigned>(table.row_count));
  const size_t end_index = std::min(next_index + STATUSES_PER_DUMP_PAGE, table.row_count);
  for (size_t index = next_index; index < end_index; index++) {
    const char *code = table.rows[index].code;
    if (stove().has_status(code)) {
      ESP_LOGI(STOVE_TAG, "status %s=%s", code, stove().get_string(code).c_str());
    } else {
      ESP_LOGI(STOVE_TAG, "status %s not read", code);
    }
  }
  next_index = end_index;
  ESP_LOGI(STOVE_TAG, "%s", next_index >= table.row_count ? "statuses end" : "statuses more");
}

// GETTERS: get_...

inline bool has_status(const char *code) { return stove().has_status(code); }

// The code's value as a float. NAN when unread or not numeric.
inline float get_number(const char *code) { return stove().get_number(code); }

// Like get_number, but NAN (unknown) while disconnected. For a sensor or a number.
inline float get_number_if_connected(const char *code) { return is_connected() ? get_number(code) : NAN; }

// The code's value for a text sensor: "unknown" while disconnected, no value while unread. `to_string`, when
// given, converts the code's number.
inline esphome::optional<std::string> get_string_if_connected(const char *code,
                                                              std::string (*to_string)(int) = nullptr) {
  if (!is_connected()) {
    return std::string("unknown");
  }
  if (!has_status(code)) {
    return {};
  }
  return to_string == nullptr ? stove().get_string(code) : to_string(static_cast<int>(get_number(code)));
}

// The value of an on/off code; no value while unread. A switch has no unknown state: while disconnected it
// keeps what it last showed.
inline esphome::optional<bool> get_bool(const char *code) {
  if (!has_status(code)) {
    return {};
  }
  return stove().is_on(code);
}

// Whether pellet loading or burner cleaning, whichever `code` is, runs (Stove::is_manual_run_on). No value
// while the logic state is unread.
inline esphome::optional<bool> get_manual_run_bool(const char *code) {
  if (!has_status(codes::LOGIC_STATE)) {
    return {};
  }
  return stove().is_manual_run_on(code);
}

// True while the stove reports an alarm.
inline bool has_alarm() { return stove().has_alarm(); }

// COMMANDS: send_...
// Each returns false when nothing was sent; the last command result says why.

inline bool send_command(const char *code, float value) { return stove().send_command(code, value, esphome::millis()); }

// Sets an on/off code.
inline bool send_on(const char *code) { return send_command(code, 1.0f); }
inline bool send_off(const char *code) { return send_command(code, 0.0f); }

}  // namespace ceza_modbus
