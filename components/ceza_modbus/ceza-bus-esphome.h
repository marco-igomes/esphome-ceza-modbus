// ESPHome binding of the Ceza Modbus master: one Bus on the board's UART, its log lines, and the
// board info in the form the stove takes. One stove per board: bus() and stove() are singletons.
#pragma once

#include <array>
#include <cstdio>
#include <string>

#include "ceza-bus.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace ceza_modbus {

static const char *const BUS_TAG = "ceza_bus";
// The longest Modbus RTU frame, in bytes: a VERBOSE log line shows at most this much of a frame.
constexpr size_t LOGGED_FRAME_MAX = 256;
// The board info is read again this often.
constexpr uint32_t BOARD_INFO_REFRESH_MS = 1000;
// Bytes with no request out are reported at most this often.
constexpr uint32_t STRAY_BYTES_WARNING_INTERVAL_MS = 60 * 1000;

// The singleton master of this board.
inline Bus &bus() {
  static Bus instance(bus_profile());
  return instance;
}

inline bool is_connected() { return bus().is_connected(esphome::millis()); }

// Reads "192.0.2.10" into four numbers up to 255; `%3u` also takes white space and a sign before a number.
inline bool parse_ip_address(const std::string &text, std::array<uint8_t, 4> &ip_address) {
  unsigned numbers[4];
  char rest;
  const int read = std::sscanf(text.c_str(), "%3u.%3u.%3u.%3u%c", &numbers[0], &numbers[1], &numbers[2], &numbers[3],
                               &rest);
  if (read != 4) {
    return false;
  }
  for (size_t index = 0; index < 4; index++) {
    if (numbers[index] > 255) {
      return false;
    }
    ip_address[index] = static_cast<uint8_t>(numbers[index]);
  }
  return true;
}

inline const char *answer_status_to_string(AnswerStatus status) {
  switch (status) {
    case AnswerStatus::ANSWERED:
      return "answered";
    case AnswerStatus::REFUSED:
      return "refused";
    case AnswerStatus::NO_ANSWER:
      return "no answer";
  }
  return "";
}

// True for the requests of a poll round: the register reads and the two chrono reads.
inline bool is_poll_request(const Frame &request) {
  const bool is_register_read =
      request[1] == functions::READ_HOLDING_REGISTERS || request[1] == functions::READ_INPUT_REGISTERS;
  const bool is_chrono_read =
      request[1] == functions::COMMAND && request[2] == command_groups::CLOCK_AND_CHRONO &&
      (request[3] == chrono_operations::READ_PROGRAMS || request[3] == chrono_operations::READ_STATE);
  return is_register_read || is_chrono_read;
}

// True for a request whose bytes hold a private value, logged without them: a write over the board's IP address,
// the Wi-Fi name or the technical menu's password.
inline bool is_private_request(const Frame &request) {
  if (request[1] != functions::WRITE_REGISTERS) {
    return false;
  }
  const uint16_t first = static_cast<uint16_t>(request[2] << 8 | request[3]);
  const uint16_t count = static_cast<uint16_t>(request[4] << 8 | request[5]);
  return overlaps_private_registers(bus_profile(), RegisterKind::HOLDING_REGISTER, first, count);
}

// Binds the master to the UART at boot. Exchanges are logged at VERBOSE: a poll with its status, any other with
// its answer. A private request is logged without its bytes. Each clock write is logged at INFO when the stove
// confirmed it, else at WARNING, then after a confirmed one the stove clock registers at INFO.
inline void setup_bus(esphome::uart::UARTComponent *uart, bool read_only, bool sends_board_info) {
  bus().read_only = read_only;
  bus().sends_board_info = sends_board_info;
  bus().transmit = [uart](const Frame &frame) { uart->write_array(frame.data(), frame.size()); };
  bus().on_clock_result = [](bool is_confirmed, const std::string &text) {
    if (is_confirmed) {
      ESP_LOGI(BUS_TAG, "%s", text.c_str());
    } else {
      ESP_LOGW(BUS_TAG, "%s", text.c_str());
    }
  };
  bus().on_stove_clock_read = [](const std::string &text) { ESP_LOGI(BUS_TAG, "%s", text.c_str()); };
#ifdef ESPHOME_LOG_HAS_VERBOSE
  bus().on_exchange = [](const Frame &request, AnswerStatus status, const Frame &answer) {
    if (is_private_request(request)) {
      ESP_LOGV(BUS_TAG, "board info write: %s", answer_status_to_string(status));
      return;
    }
    // Stack buffers: no heap use per exchange. A longer frame is cut short.
    char request_hex[esphome::format_hex_pretty_size(LOGGED_FRAME_MAX)];
    esphome::format_hex_pretty_to(request_hex, request.data(), request.size());
    if (is_poll_request(request)) {
      ESP_LOGV(BUS_TAG, "%s: %s", request_hex, answer_status_to_string(status));
      return;
    }
    char answer_hex[esphome::format_hex_pretty_size(LOGGED_FRAME_MAX)];
    esphome::format_hex_pretty_to(answer_hex, answer.data(), answer.size());
    ESP_LOGV(BUS_TAG, "%s: %s %s", request_hex, answer_status_to_string(status), answer_hex);
  };
#endif
  ESP_LOGI(BUS_TAG, "master started%s", read_only ? ", read only: nothing is written to the stove" : "");
}

// The main loop, to call every few milliseconds: reads the UART and runs the master. `board_info` is a
// callable returning a BoardInfo.
template<typename BoardInfoProvider>
void loop_bus(esphome::uart::UARTComponent *uart, BoardInfoProvider board_info) {
  static uint32_t board_info_read_ms = 0;
  static bool has_board_info = false;
  static bool was_connected = false;
  static uint32_t reported_stray_byte_count = 0;
  static uint32_t stray_bytes_reported_ms = 0;
  static bool has_reported_stray_bytes = false;

  const uint32_t now_ms = esphome::millis();
  uint8_t byte = 0;
  while (uart->available() > 0 && uart->read_byte(&byte)) {
    bus().feed_byte(byte, now_ms);
  }
  if (!has_board_info || now_ms - board_info_read_ms >= BOARD_INFO_REFRESH_MS) {
    has_board_info = true;
    board_info_read_ms = now_ms;
    bus().set_board_info(board_info());
  }
  bus().loop(now_ms);

  const bool is_connected_now = bus().is_connected(now_ms);
  if (is_connected_now != was_connected) {
    was_connected = is_connected_now;
    ESP_LOGI(BUS_TAG, "%s", is_connected_now ? "the stove answers" : "the stove stopped answering");
  }

  const bool has_new_stray_bytes = bus().stray_byte_count != reported_stray_byte_count;
  const bool is_warning_due =
      !has_reported_stray_bytes || now_ms - stray_bytes_reported_ms >= STRAY_BYTES_WARNING_INTERVAL_MS;
  if (has_new_stray_bytes && is_warning_due) {
    ESP_LOGW(BUS_TAG, "%u bytes on the line with no request out: a late answer, or another master on the wire?",
             static_cast<unsigned>(bus().stray_byte_count - reported_stray_byte_count));
    reported_stray_byte_count = bus().stray_byte_count;
    stray_bytes_reported_ms = now_ms;
    has_reported_stray_bytes = true;
  }
}

}  // namespace ceza_modbus
