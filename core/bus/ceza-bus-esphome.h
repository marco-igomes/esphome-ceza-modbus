// ESPHome binding of the Ceza Modbus master (ceza-bus.h): one Bus on the board's UART, its log lines, and the
// board's own values in the form the stove takes.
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
// The board's own values are read again this often.
constexpr uint32_t BOARD_INFO_REFRESH_MS = 1000;

// The singleton master of this board.
inline Bus &bus() {
  static Bus instance(bus_profile());
  return instance;
}

inline bool is_connected() { return bus().is_connected(esphome::millis()); }

// Reads "192.0.2.10" into four numbers. False for any other text.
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

// Binds the master to the UART at boot. Every exchange that is not part of a poll round is logged at DEBUG,
// a poll at VERBOSE.
inline void setup_bus(esphome::uart::UARTComponent *uart, bool read_only, bool sends_board_info) {
  bus().read_only = read_only;
  bus().sends_board_info = sends_board_info;
  bus().transmit = [uart](const Frame &frame) { uart->write_array(frame.data(), frame.size()); };
  bus().on_exchange = [](const Frame &request, AnswerStatus status, const Frame &answer) {
    if (is_poll_request(request)) {
      ESP_LOGV(BUS_TAG, "%s: %s", esphome::format_hex_pretty(request.data(), request.size()).c_str(),
               answer_status_to_string(status));
      return;
    }
    ESP_LOGD(BUS_TAG, "%s: %s %s", esphome::format_hex_pretty(request.data(), request.size()).c_str(),
             answer_status_to_string(status), esphome::format_hex_pretty(answer.data(), answer.size()).c_str());
  };
  ESP_LOGI(BUS_TAG, "master started%s", read_only ? ", read only: nothing is written to the stove" : "");
}

// The main loop, to call every few milliseconds: reads the UART and runs the master. `board_info` is a
// callable returning a BoardInfo.
template<typename BoardInfoProvider>
void loop_bus(esphome::uart::UARTComponent *uart, BoardInfoProvider board_info) {
  static uint32_t board_info_read_ms = 0;
  static bool has_board_info = false;
  static bool was_connected = false;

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
}

}  // namespace ceza_modbus
