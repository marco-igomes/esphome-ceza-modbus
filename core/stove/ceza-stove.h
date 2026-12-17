// A stove with a Ceza controller, by Ceza code: reads a code's value from the bus's register image through the
// register table, and sends a command for a code and says how it ended. Also the stove's states and alarms in
// words. No register address and no value of one controller family is named here: the table file holds them,
// in its CodeTable and StoveProfile. Platform-independent C++ with injected timestamps, so it also builds and
// runs on a host; ceza-stove-esphome.h binds it to ESPHome.
//
// A command for a setting is written to its register and read back. Three codes go another way:
//   D012 = 0     clear alarm (function 0x42); confirmed when the stove reports no alarm
//   D100, D104   pellet loading and burner cleaning (function 0x43): a motor run, which the stove runs as one
//                logic state, so each is confirmed when that run starts or ends. A start that went out waits
//                for that whatever the stove answered
// Read from the stove, D100 is Ceza's "pellet feeder 1 enabled" and D104 the extractor: both on while the fire
// burns too. D100 is an enable bit, not the feeder's instant state: in captures it stayed on through 10 min of
// burning while the feeder cycled.
//
// Safety rules kept here:
//   - a command goes out only when someone asks for it; nothing is sent again by itself
//   - a start-type command (F000 = 1, D012 = 0, D100 = 1, D104 = 1) is refused within start_rate_limit_ms of
//     the last one of the same code that the bus took; a stop is never limited
//   - the board starts the stove only through F000 = 1 (send_start, or send_command),
//     send_clear_alarm_and_start or a chrono program. The stove's own logic can relight it too: eco stop
//     (F004) going off relit it (seen live), and chrono programs likely do (not seen live), with no limit from
//     the board
//   - send_command_pair writes only whole numeric holding registers, never F000 or D012
//   - F000 = 1 is refused while an alarm is present or unread, whoever sends it
//   - F000 = 1, and the D012 = 0 of send_clear_alarm_and_start, is refused while a motor run is on, a motor-run
//     start is unfinished or the logic state (D006) is unread
//   - D012 = 0 goes out only through send_clear_alarm_and_start; its start follows only a confirmed clear, and
//     any F000 command asked for before that cancels it
//   - a motor run starts only with the stove off, no motor run on and no motor-run start unfinished; its stop
//     is sent while that run is on, or while its own start is unfinished with the stove off. A start that went
//     out is unfinished until a read shows its run, confirmation_timeout_ms passed or the link went down,
//     whatever the stove answered
//   - a motor run starts only while F000 reads 0, no F000 = 1 is on the bus and none went out in the last
//     motor_run_after_stove_start_ms
//   - the motor-run and stove-start rules refuse no stop: F000 = 0, D100 = 0 and D104 = 0 pass them all
//   - every write is refused while the controller firmware (D002) is unread, or not one the table was measured
//     on unless allow_unknown_firmware is set, and checked again at each write's turn. F000 = 0 alone also goes
//     out on the firmware code as last read since the link came up, once its block is stale: it reads no other
//     input register
//   - a command that needs a state the stove has not reported yet (D002, D006, D009, D012, D100, F000) is not
//     sent
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ceza-bus.h"
#include "ceza-register-table.h"

namespace ceza_modbus {

// The codes the stove's logic and the thermostat read. An entity names any other code as text, such as "D507".
namespace codes {
constexpr const char *STOVE_POWER = "F000";         // 1 on, 0 off
constexpr const char *MODE = "F001";                // 0 manual, 1 automatic
constexpr const char *TARGET_TEMPERATURE = "E001";  // the room temperature the stove aims for
constexpr const char *POWER_LEVEL = "E600";         // the power level in manual mode
constexpr const char *ROOM_FAN_LEVEL = "E601";      // the room fan's level; one level means automatic
constexpr const char *FIRMWARE = "D002";            // the controller's firmware code
constexpr const char *STATE = "D009";               // see StoveProfile
constexpr const char *LOGIC_STATE = "D006";         // the step the stove is in
constexpr const char *ALARM = "D012";               // 0 or the alarm number; sending 0 clears it
constexpr const char *PELLET_LOADING = "D100";      // sent: a run of the pellet feeder with the stove off
constexpr const char *BURNER_CLEANING = "D104";     // sent: a run of the fumes extractor with the stove off
}  // namespace codes

// The text of one alarm number.
struct AlarmText {
  int alarm;
  const char *text;
};

// The values of one controller family that this layer's logic reads. Defined beside its register table.
struct StoveProfile {
  // Values of codes::STATE
  int state_off;
  int state_igniting;
  int state_on;
  int state_extinguishing;
  int state_failure;
  // Value of codes::LOGIC_STATE while pellet loading or burner cleaning runs
  int motor_run_logic_state;
  // The texts of codes::ALARM
  const AlarmText *alarm_texts;
  size_t alarm_text_count;
  // Percent of a level's value that one recipe step adds or takes away. The stove uses the large step on one
  // side of zero and the small step on the other.
  float large_step_percent;
  float small_step_percent;
};

// The profile in use. Defined by the table file the device includes, from tables/.
inline const StoveProfile &stove_profile();

// How a command ended.
enum class CommandResult {
  CONFIRMED,         // the stove holds or reports the sent value
  ALREADY_SET,       // nothing to send: the stove already held it
  NOT_CONFIRMED,     // sent, not reported within Stove::confirmation_timeout_ms
  NOT_KEPT,          // written, but the stove holds another value
  REFUSED,           // the stove refused it
  NO_ANSWER,         // sent, no valid answer
  NOT_READ_BACK,     // written and answered, but the read-back got no valid answer
  NOT_CONNECTED,     // not sent: the link is down
  READ_ONLY,         // not sent: the board is set to read only
  EXPIRED,           // not sent: it waited too long for its turn
  BUSY,              // not sent: too many commands wait
  RATE_LIMITED,      // not sent: the same start was sent too short a time ago
  UNKNOWN_FIRMWARE,  // not sent: the controller firmware is not one the table was measured on
  WRITES_BLOCKED,    // not sent: Bus::is_write_allowed said no at its turn, after the bus took the command
  ALARM_PRESENT,     // not sent: a start while the stove shows an alarm
  ALARM_UNKNOWN,     // not sent: the alarm was not read yet
  STOVE_NOT_OFF,     // not sent: a motor run starts, and is stopped before a read showed it, only with the stove off
  STOVE_TURNED_ON,   // not sent: a motor run starts only while F000 reads 0 and no F000 = 1 waits or just went out
  MOTOR_RUN_ON,      // not sent: the stove and a motor run start only while no motor run is on or starting
  STATE_UNKNOWN,     // not sent: a state the command needs (D002, D006, D009, D100, F000) is not read yet
  CANCELLED,         // not sent: the start after a clear, cancelled by a later F000 command
  OUT_OF_LIMITS,     // not sent: outside the limits the stove gave for the setting
  LIMITS_UNKNOWN,    // not sent: the stove's limits for the setting are not read yet
  INVALID_VALUE,     // not sent: the code cannot take this value
  NOT_WRITABLE,      // not sent: the code is read only, or not in the table
};

// The user-facing text of a CommandResult.
inline const char *command_result_to_string(CommandResult result) {
  switch (result) {
    case CommandResult::CONFIRMED:
      return "confirmed";
    case CommandResult::ALREADY_SET:
      return "confirmed: already set";
    case CommandResult::NOT_CONFIRMED:
      return "not confirmed by the stove";
    case CommandResult::NOT_KEPT:
      return "not kept by the stove";
    case CommandResult::REFUSED:
      return "refused by the stove";
    case CommandResult::NO_ANSWER:
      return "no answer from the stove";
    case CommandResult::NOT_READ_BACK:
      return "not confirmed (read-back lost)";
    case CommandResult::NOT_CONNECTED:
      return "not sent: no link to the stove";
    case CommandResult::READ_ONLY:
      return "not sent: the board is set to read only";
    case CommandResult::EXPIRED:
      return "not sent in time";
    case CommandResult::BUSY:
      return "not sent: too many commands waiting";
    case CommandResult::RATE_LIMITED:
      return "not sent: repeated too soon";
    case CommandResult::UNKNOWN_FIRMWARE:
      return "not sent: unknown controller firmware";
    case CommandResult::WRITES_BLOCKED:
      return "not sent: controller firmware unread or unknown";
    case CommandResult::ALARM_PRESENT:
      return "not sent: alarm present, clear it first";
    case CommandResult::ALARM_UNKNOWN:
      return "not sent: the alarm is not read yet";
    case CommandResult::STOVE_NOT_OFF:
      return "not sent: the stove is not off";
    case CommandResult::STOVE_TURNED_ON:
      return "not sent: the stove is turned on or was just turned on";
    case CommandResult::MOTOR_RUN_ON:
      return "not sent: pellet loading or burner cleaning is on";
    case CommandResult::STATE_UNKNOWN:
      return "not sent: the stove's state is not read yet";
    case CommandResult::CANCELLED:
      return "not sent: cancelled by a later stove command";
    case CommandResult::OUT_OF_LIMITS:
      return "not sent: outside the stove's limits";
    case CommandResult::LIMITS_UNKNOWN:
      return "not sent: the stove's limits are not read yet";
    case CommandResult::INVALID_VALUE:
      return "not sent: not a valid value";
    case CommandResult::NOT_WRITABLE:
      return "not sent: the code cannot be written";
  }
  return "";
}

inline CommandResult to_command_result(WriteResult result) {
  switch (result) {
    case WriteResult::CONFIRMED:
      return CommandResult::CONFIRMED;
    case WriteResult::ALREADY_SET:
      return CommandResult::ALREADY_SET;
    case WriteResult::NOT_KEPT:
      return CommandResult::NOT_KEPT;
    case WriteResult::REFUSED:
      return CommandResult::REFUSED;
    case WriteResult::NO_ANSWER:
      return CommandResult::NO_ANSWER;
    case WriteResult::NOT_READ_BACK:
      return CommandResult::NOT_READ_BACK;
    case WriteResult::NOT_CONNECTED:
      return CommandResult::NOT_CONNECTED;
    case WriteResult::READ_ONLY:
      return CommandResult::READ_ONLY;
    case WriteResult::EXPIRED:
      return CommandResult::EXPIRED;
    case WriteResult::BUSY:
      return CommandResult::BUSY;
    case WriteResult::BLOCKED:
      return CommandResult::WRITES_BLOCKED;
  }
  return CommandResult::NO_ANSWER;
}

// The pellet recipe's steps as the percent they change the feeder's running time by. NAN stays NAN.
inline float pellet_recipe_to_percent(float steps) {
  const StoveProfile &profile = stove_profile();
  return steps * (steps < 0.0f ? profile.large_step_percent : profile.small_step_percent);
}

// The combustion air offset's steps as the percent they change the airflow and the extractor speed by. NAN stays NAN.
inline float combustion_air_offset_to_percent(float steps) {
  const StoveProfile &profile = stove_profile();
  return steps * (steps < 0.0f ? profile.small_step_percent : profile.large_step_percent);
}

// True for the codes that start a motor run with the stove off: pellet loading and burner cleaning.
inline bool is_motor_run_code(const std::string &code) {
  return code == codes::PELLET_LOADING || code == codes::BURNER_CLEANING;
}

// The kind of register a row's value is in. Not for CHRONO rows: they are read with function 0x43.
inline RegisterKind register_kind(ValueLocation location) {
  return location == ValueLocation::HOLDING_REGISTER ? RegisterKind::HOLDING_REGISTER : RegisterKind::INPUT_REGISTER;
}

// True for a row whose registers hold a private value of the profile (overlaps_private_registers): kept out of
// "Log stove values".
inline bool is_private_row(const BusProfile &profile, const CodeRow &row) {
  if (row.location == ValueLocation::CHRONO) {
    return false;
  }
  return overlaps_private_registers(profile, register_kind(row.location), row.address, row.count);
}

// The start-type commands: each code with the value that starts. Rate limited, one record each.
struct StartCommand {
  const char *code;
  float value;
};
constexpr StartCommand START_COMMANDS[] = {{codes::STOVE_POWER, 1.0f},
                                           {codes::ALARM, 0.0f},
                                           {codes::PELLET_LOADING, 1.0f},
                                           {codes::BURNER_CLEANING, 1.0f}};
constexpr size_t START_COMMAND_COUNT = sizeof(START_COMMANDS) / sizeof(START_COMMANDS[0]);

// What the board remembers of the start-type commands of one code.
struct StartRecord {
  // Starts handed to the bus that the bus has not ended yet.
  uint8_t on_bus_count = 0;
  // When the last start the bus took was asked for. Empty once start_rate_limit_ms is over, or when that start
  // ended "already set".
  std::optional<uint32_t> taken_ms;
};

// True for a start-type command (F000 = 1, D012 = 0, D100 = 1, D104 = 1): rate limited.
inline bool is_start_command(const std::string &code, float value) {
  const bool is_on = value != 0.0f;
  for (const StartCommand &start : START_COMMANDS) {
    if (code == start.code) {
      return is_on == (start.value != 0.0f);
    }
  }
  return false;
}

// What a text sensor shows while its value is not known.
constexpr const char *UNKNOWN_TEXT = "unknown";

// One stove on one bus.
class Stove {
 public:
  // Called with "<code>=<value> from <source>: taken" each time the bus takes a command to send.
  std::function<void(const std::string &text)> on_command_taken;
  // Called with "<code>=<value> <result text>" and the command's source each time a command ends.
  std::function<void(const std::string &result, const std::string &source)> on_command_result;

  // A command sent with function 0x42 or 0x43 is confirmed by what the stove reports within this time.
  uint32_t confirmation_timeout_ms = 10000;
  // A start-type command of one code is refused for this long after the bus took the last one.
  uint32_t start_rate_limit_ms = 30000;
  // A motor-run start is refused for this long after a stove start (F000 = 1) of the board went out.
  uint32_t motor_run_after_stove_start_ms = 30000;
  // Burner cleaning shows off for this long after the feeder bit (D100) went off in a motor run, or first read
  // off after unread values: at the end of pellet loading that bit can go off before the logic state leaves the
  // run (seen live once: 1.3 s).
  uint32_t feeder_off_before_motor_run_end_ms = 5000;
  // When true, writes go out whatever the controller's firmware code (D002) reads.
  bool allow_unknown_firmware = false;

  // Commands the bus took since boot. A taken command can still end unsent, or write nothing ("already set").
  uint32_t commands_taken_count = 0;
  // The last command's result as text, and the number of commands that ended.
  std::string last_command_result;
  uint32_t command_result_count = 0;

  // One Stove per Bus. The bus must outlive it with nothing queued: a queued write's handler holds this stove.
  Stove(Bus &bus, const CodeTable &table) : bus_(bus), table_(table) {
    // The bus asks this stove before each write and at its turn on the wire
    bus_.is_write_allowed = [this]() { return is_write_allowed(); };
  }
  // Unsets the bus's check: with no stove the bus takes no write.
  ~Stove() { bus_.is_write_allowed = nullptr; }
  // The bus holds this stove's address.
  Stove(const Stove &) = delete;
  Stove &operator=(const Stove &) = delete;

  const CodeTable &table() const { return table_; }

  // VALUES

  // True once the stove's value for this code was read. False for a code the table does not hold.
  bool has_value(const char *code) const {
    uint16_t registers[ROW_REGISTERS_MAX];
    const CodeRow *row = find_code(table_, code);
    return row != nullptr && read_registers(*row, registers);
  }

  // The code's value as a number. NAN when unread, not numeric or not in the table.
  float get_number(const char *code) const {
    uint16_t registers[ROW_REGISTERS_MAX];
    const CodeRow *row = find_code(table_, code);
    if (row == nullptr || !read_registers(*row, registers)) {
      return NAN;
    }
    return decode_number(*row, registers);
  }

  // The code's value as text. Empty when unread or not in the table.
  std::string get_string(const char *code) const {
    uint16_t registers[ROW_REGISTERS_MAX];
    const CodeRow *row = find_code(table_, code);
    if (row == nullptr || !read_registers(*row, registers)) {
      return std::string();
    }
    return decode_text(*row, registers);
  }

  // True when the code reads a number other than 0.
  bool is_on(const char *code) const {
    const float number = get_number(code);
    return !std::isnan(number) && number != 0.0f;
  }

  // True while the stove reports an alarm. False when unread: ask has_value(codes::ALARM) first.
  bool has_alarm() const { return get_number(codes::ALARM) > 0.0f; }

  // True while logic state 10 (motor_run_logic_state) shows and the feeder bit (D100) matches `code`: on for
  // pellet loading, off for burner cleaning.
  bool is_motor_run_on(const std::string &code) const {
    const bool is_motor_run = get_number(codes::LOGIC_STATE) == stove_profile().motor_run_logic_state;
    const bool is_feeder_on = is_on(codes::PELLET_LOADING);
    if (code == codes::PELLET_LOADING) {
      return is_motor_run && is_feeder_on;
    }
    return is_motor_run && !is_feeder_on;
  }

  // is_motor_run_on as the switches show it at `now_ms`. In a motor run in which the feeder bit (D100) was on,
  // burner cleaning shows on only once that bit has read off for feeder_off_before_motor_run_end_ms. It also
  // shows off while a pellet loading start of the board is unfinished, and for that long after it in the same
  // motor run.
  bool is_motor_run_shown_on(const std::string &code, uint32_t now_ms) const {
    const bool is_in_wait_after_pellet_loading =
        has_seen_pellet_loading_ && now_ms - pellet_loading_last_seen_ms_ < feeder_off_before_motor_run_end_ms;
    if (code == codes::BURNER_CLEANING && is_in_wait_after_pellet_loading) {
      return false;
    }
    return is_motor_run_on(code);
  }

  // True once both values is_motor_run_on reads were read: the logic state (D006) and the feeder bit (D100).
  bool is_motor_run_read() const { return has_value(codes::LOGIC_STATE) && has_value(codes::PELLET_LOADING); }

  // The three _if_connected readers: once the bus loop marks the link down, read_register gives nothing; these
  // readers give unknown from the moment the link is down.

  // The code's value as a number while the stove answers. NAN (unknown) while it does not, or while unread.
  float get_number_if_connected(const char *code, uint32_t now_ms) const {
    return bus_.is_connected(now_ms) ? get_number(code) : NAN;
  }

  // True while the stove answers and the code's value was read.
  bool has_value_if_connected(const char *code, uint32_t now_ms) const {
    return bus_.is_connected(now_ms) && has_value(code);
  }

  // The code's value for a text sensor; "unknown" while the stove does not answer or the code is unread.
  // `to_string`, when given, converts the code's number.
  std::string get_text_if_connected(const char *code, uint32_t now_ms,
                                    std::string (*to_string)(int) = nullptr) const {
    if (!has_value_if_connected(code, now_ms)) {
      return UNKNOWN_TEXT;
    }
    return to_string == nullptr ? get_string(code) : to_string(static_cast<int>(get_number(code)));
  }

  // True while the controller's firmware code (D002) was read and is one the table was measured on.
  bool is_firmware_measured() const {
    return has_value(codes::FIRMWARE) && is_measured_firmware(table_, get_string(codes::FIRMWARE));
  }

  // The controller's firmware code (D002) as last read since the link came up, also once its block is stale.
  // Empty when it was not read since then.
  std::string get_firmware_since_link_up() const {
    uint16_t registers[ROW_REGISTERS_MAX];
    const CodeRow *row = find_code(table_, codes::FIRMWARE);
    if (row == nullptr || row->location == ValueLocation::CHRONO) {
      return std::string();
    }
    for (size_t index = 0; index < row->count && index < ROW_REGISTERS_MAX; index++) {
      const uint16_t address = static_cast<uint16_t>(row->address + index);
      if (!bus_.read_register_since_link_up(register_kind(row->location), address, registers[index])) {
        return std::string();
      }
    }
    return decode_text(*row, registers);
  }

  // True when the firmware code of get_firmware_since_link_up was read and is one the table was measured on.
  bool is_firmware_measured_since_link_up() const {
    const std::string firmware_code = get_firmware_since_link_up();
    return !firmware_code.empty() && is_measured_firmware(table_, firmware_code);
  }

  // COMMANDS
  // Each returns false when nothing was sent; the result then says why. Every command ends with one result, at
  // once or after the stove answered. A setting the stove already holds is not sent. `source` names who asked,
  // for the log.

  // Sends `value` for a code. D012 is cleared only by send_clear_alarm_and_start.
  bool send_command(const char *code, float value, uint32_t now_ms, const std::string &source) {
    now_ms_ = now_ms;
    const Command command = {code, value, now_ms, source};
    if (command.code == codes::ALARM) {
      return report(command, CommandResult::NOT_WRITABLE);
    }
    return send(command);
  }

  // Sends the same value to two settings of adjacent holding registers in one write, such as one setting for
  // starting and stopping and one for running. The result names both: "E617+E618=3 confirmed".
  bool send_command_pair(const char *first_code, const char *second_code, float value, uint32_t now_ms,
                         const std::string &source) {
    now_ms_ = now_ms;
    const CodeRow *first = find_code(table_, first_code);
    const CodeRow *second = find_code(table_, second_code);
    const Command command = {std::string(first_code) + "+" + second_code, value, now_ms, source};
    if (!is_sendable(first, command) || !is_sendable(second, command)) {
      return false;
    }
    const bool are_whole_adjacent_registers = is_whole_register(*first) && is_whole_register(*second) &&
                                              second->address == first->address + 1;
    if (!are_whole_adjacent_registers) {
      return report(command, CommandResult::NOT_WRITABLE);
    }
    std::vector<uint16_t> registers;
    std::vector<uint16_t> second_registers;
    if (!encode_within_limits(*first, command, registers) ||
        !encode_within_limits(*second, command, second_registers)) {
      return false;
    }
    registers.push_back(second_registers[0]);
    const bool is_already_set = is_held(*first, &registers[0]) && is_held(*second, &registers[1]);
    if (is_already_set) {
      return report(command, CommandResult::ALREADY_SET);
    }
    const WriteHandler on_done = [this, command](WriteResult result) { finish(command, to_command_result(result)); };
    return mark_taken_if(bus_.write_registers(first->address, registers, command.at_ms, on_done), command);
  }

  // Starts the stove (F000 = 1). Refused while an alarm is present or unread: an alarm is cleared only by
  // send_clear_alarm_and_start. Refused too while a motor run is on or starting, or the logic state is unread.
  bool send_start(uint32_t now_ms, const std::string &source) {
    now_ms_ = now_ms;
    return send({codes::STOVE_POWER, 1.0f, now_ms, source});
  }

  // Clears the alarm (D012 = 0) and, once the stove confirmed it, starts the stove (F000 = 1), unless an F000
  // command was asked for in between. With no alarm it only starts. Sends nothing while the alarm is unread, nor
  // while a motor run is on or starting or the logic state is unread.
  bool send_clear_alarm_and_start(uint32_t now_ms, const std::string &source) {
    now_ms_ = now_ms;
    const bool is_without_alarm = can_reach_stove(now_ms) && has_value(codes::ALARM) && !has_alarm();
    if (is_without_alarm) {
      return send({codes::STOVE_POWER, 1.0f, now_ms, source});
    }
    Command clear = {codes::ALARM, 0.0f, now_ms, source};
    clear.stove_power_commands_before = stove_power_command_count_;
    return send(clear);
  }

  // Ends a command that was not sent for a reason found outside this class, such as a preset with no level.
  bool report_not_sent(const char *code, float value, CommandResult result, const std::string &source) {
    return report({code, value, now_ms_, source}, result);
  }

  // To call every few milliseconds: ends the commands the stove reported, and those it did not report in time or
  // before the link went down; notes when pellet loading was last seen, for is_motor_run_shown_on; forgets the
  // starts whose rate limit or wait is over.
  void loop(uint32_t now_ms) {
    now_ms_ = now_ms;
    // Forgotten once over: 49.7 days later the 32-bit clock reads the same time again
    for (StartRecord &start : starts_) {
      if (start.taken_ms.has_value() && now_ms - *start.taken_ms >= start_rate_limit_ms) {
        start.taken_ms.reset();
      }
    }
    if (stove_start_went_out_ms_.has_value() &&
        now_ms - *stove_start_went_out_ms_ >= motor_run_after_stove_start_ms) {
      stove_start_went_out_ms_.reset();
    }
    if (is_start_unfinished(codes::PELLET_LOADING)) {
      // The stove may run a pellet loading no read has shown: its end can read as a run with the feeder bit off
      has_seen_pellet_loading_ = true;
      pellet_loading_last_seen_ms_ = now_ms;
    } else if (has_seen_pellet_loading_ && !is_motor_run_read()) {
      // Pellet loading may still be on while a value of the run is unread: the wait starts at the next read
      pellet_loading_last_seen_ms_ = now_ms;
    } else if (is_motor_run_on(codes::PELLET_LOADING)) {
      has_seen_pellet_loading_ = true;
      pellet_loading_last_seen_ms_ = now_ms;
    } else if (get_number(codes::LOGIC_STATE) != stove_profile().motor_run_logic_state) {
      has_seen_pellet_loading_ = false;
    }
    // A command still waiting when the link comes back must not confirm late, nor start the stove after a clear
    const bool is_link_down = !bus_.is_connected(now_ms);
    for (auto waiting = waiting_for_confirmation_.begin(); waiting != waiting_for_confirmation_.end();) {
      // Also a link that went down and came back inside one bus loop
      const bool is_link_lost = is_link_down || bus_.link_loss_count() != waiting->link_losses_before;
      const bool is_confirmed_now = !is_link_lost && is_confirmed(*waiting);
      const bool is_in_time = !is_link_lost && now_ms - waiting->at_ms <= confirmation_timeout_ms;
      if (!is_confirmed_now && is_in_time) {
        ++waiting;
        continue;
      }
      const Command command = *waiting;
      waiting = waiting_for_confirmation_.erase(waiting);
      if (is_confirmed_now) {
        finish_confirmed(command, now_ms);
      } else {
        finish(command, CommandResult::NOT_CONFIRMED);
      }
    }
  }

 private:
  // One command: the code and value asked for, when and by whom.
  struct Command {
    std::string code;
    float value;
    uint32_t at_ms;
    std::string source;
    // For a clear (D012 = 0): stove_power_command_count_ when it was asked for. A later F000 command cancels its
    // start.
    uint32_t stove_power_commands_before = 0;
    // While it waits for the stove's report: Bus::link_loss_count() when it started to wait.
    uint32_t link_losses_before = 0;
  };

  // Sends a command after every check: the path to the bus for each code, D012 included. Only
  // send_command_pair writes on its own, and only whole numeric holding registers.
  bool send(const Command &command) {
    const CodeRow *row = find_code(table_, command.code.c_str());
    if (command.code == codes::STOVE_POWER) {
      stove_power_command_count_ += 1;
    }
    if (!is_sendable(row, command)) {
      return false;
    }
    // Before the value is read as on or off: any other value would count as on. NAN is refused too
    const bool is_on_off_code = row->type == ValueType::BIT || is_motor_run_code(command.code);
    if (is_on_off_code && command.value != 0.0f && command.value != 1.0f) {
      return report(command, CommandResult::INVALID_VALUE);
    }
    const bool is_start = is_start_command(command.code, command.value);
    const bool is_stove_start = command.code == codes::STOVE_POWER && is_start;
    if (is_stove_start && (!is_free_of_alarm(command) || !is_free_of_motor_run(command))) {
      return false;
    }
    if (is_start && is_rate_limited(command)) {
      return report(command, CommandResult::RATE_LIMITED);
    }
    bool is_taken = false;
    switch (row->write) {
      case WriteMethod::REGISTER:
        is_taken = send_register_write(*row, command);
        break;
      case WriteMethod::CLEAR_ALARM:
        is_taken = send_clear_alarm(command);
        break;
      case WriteMethod::PELLET_LOADING:
        is_taken = send_motor_run(command_groups::PELLET_FEEDER, command);
        break;
      case WriteMethod::BURNER_CLEANING:
        is_taken = send_motor_run(command_groups::FUMES_EXTRACTOR, command);
        break;
      case WriteMethod::CHRONO:
        is_taken = send_chrono_write(*row, command);
        break;
      default:
        return report(command, CommandResult::NOT_WRITABLE);
    }
    return is_taken;
  }

  static bool is_whole_register(const CodeRow &row) {
    const bool is_number = row.type == ValueType::UNSIGNED || row.type == ValueType::SIGNED;
    return row.write == WriteMethod::REGISTER && row.location == ValueLocation::HOLDING_REGISTER && is_number &&
           row.count == 1;
  }

  // True when the board may send to the stove now: not read only, and the stove answers.
  bool can_reach_stove(uint32_t now_ms) const { return !bus_.read_only && bus_.is_connected(now_ms); }

  // Reads the row's registers from the bus's image; for CHRONO the row's byte of its program.
  bool read_registers(const CodeRow &row, uint16_t *registers) const {
    if (row.location == ValueLocation::CHRONO) {
      ChronoPrograms programs;
      if (!bus_.read_chrono_programs(programs) || chrono_program_index(row) >= CHRONO_PROGRAM_COUNT) {
        return false;
      }
      registers[0] = chrono_byte(programs[chrono_program_index(row)], chrono_byte_index(row));
      return true;
    }
    const RegisterKind kind = register_kind(row.location);
    for (size_t index = 0; index < row.count && index < ROW_REGISTERS_MAX; index++) {
      if (!bus_.read_register(kind, static_cast<uint16_t>(row.address + index), registers[index])) {
        return false;
      }
    }
    return true;
  }

  static uint8_t chrono_byte(const ChronoProgram &program, uint8_t byte) {
    const uint8_t record[CHRONO_RECORD_SIZE] = {program.index,           program.start_quarter_hours,
                                                program.stop_quarter_hours, program.room_temperature,
                                                program.heating_temperature, program.power_level,
                                                program.days};
    return byte < CHRONO_RECORD_SIZE ? record[byte] : 0;
  }

  static void set_chrono_byte(ChronoProgram &program, uint8_t byte, uint8_t value) {
    uint8_t *const fields[CHRONO_RECORD_SIZE] = {&program.index,           &program.start_quarter_hours,
                                                 &program.stop_quarter_hours, &program.room_temperature,
                                                 &program.heating_temperature, &program.power_level,
                                                 &program.days};
    if (byte < CHRONO_RECORD_SIZE) {
      *fields[byte] = value;
    }
  }

  // True when the stove reports what a function 0x42 or 0x43 command asked for.
  bool is_confirmed(const Command &command) const {
    if (is_motor_run_code(command.code)) {
      const bool is_start = is_start_command(command.code, command.value);
      // Until its start ends, a stop's "off" can be a read from before the stove got the start
      if (!is_start && is_start_unfinished(command.code)) {
        return false;
      }
      return has_value(codes::LOGIC_STATE) && is_motor_run_on(command.code) == is_start;
    }
    return has_value(command.code.c_str()) && get_number(command.code.c_str()) == command.value;
  }

  // STARTS

  // The record of the command's code when the command is start-type, else nullptr.
  StartRecord *find_start(const Command &command) {
    for (size_t index = 0; index < START_COMMAND_COUNT; index++) {
      if (command.code == START_COMMANDS[index].code && is_start_command(command.code, command.value)) {
        return &starts_[index];
      }
    }
    return nullptr;
  }

  // Counts a start-type command as on the bus. To call right before the bus call: the bus calls the command's
  // handler once, also for a write it does not take.
  void begin_on_bus(const Command &command) {
    StartRecord *start = find_start(command);
    if (start != nullptr) {
      start->on_bus_count += 1;
    }
  }

  // To call first in the command's handler: the bus ended it. Notes when a stove start (F000 = 1) that may have
  // gone out ended.
  void end_on_bus(const Command &command, WriteResult result) {
    StartRecord *start = find_start(command);
    if (start == nullptr) {
      return;
    }
    if (start->on_bus_count > 0) {
      start->on_bus_count -= 1;
    }
    // The stove may act on a start that went out, whatever it answered
    if (command.code == codes::STOVE_POWER && is_frame_sent(result)) {
      // A result that sent a frame comes only from inside Bus::loop
      stove_start_went_out_ms_ = bus_.loop_time_ms();
    }
  }

  // True while a start-type command of `code` is on the bus or waits for the stove to show it.
  bool is_start_unfinished(const std::string &code) const {
    for (size_t index = 0; index < START_COMMAND_COUNT; index++) {
      if (code == START_COMMANDS[index].code && starts_[index].on_bus_count > 0) {
        return true;
      }
    }
    return std::any_of(waiting_for_confirmation_.begin(), waiting_for_confirmation_.end(),
                       [&code](const Command &waiting) {
                         return waiting.code == code && is_start_command(waiting.code, waiting.value);
                       });
  }

  // True while a motor run shows (logic state motor_run_logic_state) or a start of either motor run is unfinished.
  bool is_motor_run_on_or_starting() const {
    return get_number(codes::LOGIC_STATE) == stove_profile().motor_run_logic_state ||
           is_start_unfinished(codes::PELLET_LOADING) || is_start_unfinished(codes::BURNER_CLEANING);
  }

  // True when the row's registers hold `raw` and no write to them waits: a value queued behind another is not
  // "held".
  bool is_held(const CodeRow &row, const uint16_t *raw) const {
    uint16_t held[ROW_REGISTERS_MAX];
    return !bus_.has_waiting_write(row.address) && read_registers(row, held) &&
           std::equal(raw, raw + std::min<size_t>(row.count, ROW_REGISTERS_MAX), held);
  }

  // CHECKS

  // True while the controller firmware, as last read since the link came up, is one the table was measured on, or
  // allow_unknown_firmware is set. A stale firmware code does not block: a stop taken before its block went stale
  // still goes out.
  bool is_write_allowed() const { return allow_unknown_firmware || is_firmware_measured_since_link_up(); }

  // True for "Stove" off: F000 = 0.
  static bool is_stove_stop(const Command &command) {
    return command.code == codes::STOVE_POWER && command.value == 0.0f;
  }

  // The checks every command passes before its own: writable, not read only, connected, known firmware. Reports
  // why not. The firmware code (D002) must be read now; for F000 = 0 its last read since the link came up is enough.
  bool is_sendable(const CodeRow *row, const Command &command) {
    if (row == nullptr || row->write == WriteMethod::NONE) {
      return report(command, CommandResult::NOT_WRITABLE);
    }
    if (bus_.read_only) {
      return report(command, CommandResult::READ_ONLY);
    }
    if (!bus_.is_connected(command.at_ms)) {
      return report(command, CommandResult::NOT_CONNECTED);
    }
    if (allow_unknown_firmware) {
      return true;
    }
    // F000 = 0 reads no input register, so a stale input block must not refuse it
    const bool is_firmware_read =
        has_value(codes::FIRMWARE) || (is_stove_stop(command) && !get_firmware_since_link_up().empty());
    if (!is_firmware_read) {
      return report(command, CommandResult::STATE_UNKNOWN);
    }
    if (!is_write_allowed()) {
      return report(command, CommandResult::UNKNOWN_FIRMWARE);
    }
    return true;
  }

  // A start goes out only with the alarm read and none present. Reports why not.
  bool is_free_of_alarm(const Command &command) {
    if (!has_value(codes::ALARM)) {
      return report(command, CommandResult::ALARM_UNKNOWN);
    }
    if (has_alarm()) {
      return report(command, CommandResult::ALARM_PRESENT);
    }
    return true;
  }

  // A stove start, the clear before one and a motor-run start go out only with the logic state read, no motor run
  // on and no motor-run start unfinished. Reports why not.
  bool is_free_of_motor_run(const Command &command) {
    if (!has_value(codes::LOGIC_STATE)) {
      return report(command, CommandResult::STATE_UNKNOWN);
    }
    if (is_motor_run_on_or_starting()) {
      return report(command, CommandResult::MOTOR_RUN_ON);
    }
    return true;
  }

  // A motor run, and the stop of one no read has shown yet, goes out only with the stove state read and off.
  // Reports why not.
  bool is_stove_off(const Command &command) {
    if (!has_value(codes::STATE)) {
      return report(command, CommandResult::STATE_UNKNOWN);
    }
    if (get_number(codes::STATE) != stove_profile().state_off) {
      return report(command, CommandResult::STOVE_NOT_OFF);
    }
    return true;
  }

  // A motor run starts only with the stove off and not turned on (F000 reads 0, no stove start on the bus, none
  // that went out in the last motor_run_after_stove_start_ms), no motor run on and no motor-run start
  // unfinished. Nothing is sent while a value that decides it is unread. Reports why not.
  bool is_motor_run_start_sendable(const Command &command) {
    if (!is_stove_off(command)) {
      return false;
    }
    if (!has_value(codes::STOVE_POWER)) {
      return report(command, CommandResult::STATE_UNKNOWN);
    }
    // The stove state follows a stove start by seconds, and F000 can stay on while the state reads off
    const bool is_stove_turned_on =
        is_on(codes::STOVE_POWER) || is_start_unfinished(codes::STOVE_POWER) || stove_start_went_out_ms_.has_value();
    if (is_stove_turned_on) {
      return report(command, CommandResult::STOVE_TURNED_ON);
    }
    // The stove keeps a second run's request and starts it when the first ends. A start the last read does not
    // show yet counts as a run on.
    return is_free_of_motor_run(command);
  }

  // A motor run's stop is sent while that run is on, or while its own start is unfinished with the stove off.
  // Nothing is sent while a value that decides it is unread. Reports why not.
  bool is_motor_run_stop_sendable(const Command &command) {
    if (!is_motor_run_read()) {
      return report(command, CommandResult::STATE_UNKNOWN);
    }
    if (is_motor_run_on(command.code)) {
      return true;
    }
    if (!is_start_unfinished(command.code)) {
      return report(command, CommandResult::ALREADY_SET);
    }
    // A stop asked for before a read showed its start still goes out, never to a stove that is not off
    return is_stove_off(command);
  }

  // True for a start-type command asked for less than start_rate_limit_ms after the bus took the last one of
  // its code.
  bool is_rate_limited(const Command &command) {
    const StartRecord *start = find_start(command);
    return start != nullptr && start->taken_ms.has_value() &&
           command.at_ms - *start->taken_ms < start_rate_limit_ms;
  }

  // Encodes the command's value for the row, within the stove's limits. Reports why not and returns false.
  bool encode_within_limits(const CodeRow &row, const Command &command, std::vector<uint16_t> &registers) {
    if (!encode_number(row, command.value, registers)) {
      return report(command, CommandResult::INVALID_VALUE);
    }
    for (size_t index = 0; index < registers.size(); index++) {
      RegisterLimits limits;
      if (!bus_.read_limits(static_cast<uint16_t>(row.address + index), limits)) {
        return report(command, CommandResult::LIMITS_UNKNOWN);
      }
      if (!limits.is_whole_range() && !limits.allows(limit_value(row, registers[index]))) {
        return report(command, CommandResult::OUT_OF_LIMITS);
      }
    }
    return true;
  }

  // SENDING

  // True for a result after which the stove may have got the command: every one but "already set" and those
  // that say the bus sent nothing. "No answer" and "refused" count: they can follow the frame that writes.
  static bool is_frame_sent(WriteResult result) {
    return result == WriteResult::CONFIRMED || result == WriteResult::NOT_KEPT ||
           result == WriteResult::NOT_READ_BACK || result == WriteResult::NO_ANSWER ||
           result == WriteResult::REFUSED;
  }

  // Counts and logs a command the bus took; a start-type one counts toward its rate limit from the time it was
  // asked for. Returns `is_taken`: a write not taken already has its result.
  bool mark_taken_if(bool is_taken, const Command &command) {
    if (!is_taken) {
      return false;
    }
    StartRecord *start = find_start(command);
    if (start != nullptr) {
      start->taken_ms = command.at_ms;
    }
    commands_taken_count += 1;
    if (on_command_taken) {
      on_command_taken(value_text(command) + " from " + command.source + ": taken");
    }
    return true;
  }

  // Writes a setting held in registers.
  bool send_register_write(const CodeRow &row, const Command &command) {
    const WriteHandler on_done = [this, command](WriteResult result) {
      end_on_bus(command, result);
      finish(command, to_command_result(result));
    };
    if (row.type == ValueType::BIT) {
      const uint16_t mask = static_cast<uint16_t>(1u << row.bit);
      const uint16_t bits = command.value != 0.0f ? mask : 0;
      begin_on_bus(command);
      // A stop does not wait for the poll that follows a request with no answer
      return mark_taken_if(
          bus_.write_register_bits(row.address, mask, bits, command.at_ms, on_done, is_stove_stop(command)), command);
    }
    std::vector<uint16_t> registers;
    if (!encode_within_limits(row, command, registers)) {
      return false;
    }
    if (is_held(row, registers.data())) {
      return report(command, CommandResult::ALREADY_SET);
    }
    begin_on_bus(command);
    return mark_taken_if(bus_.write_registers(row.address, registers, command.at_ms, on_done), command);
  }

  // Sends nothing with no alarm present, nor while a motor run is on or starting.
  bool send_clear_alarm(const Command &command) {
    if (command.value != 0.0f) {
      return report(command, CommandResult::INVALID_VALUE);
    }
    if (!has_value(codes::ALARM)) {
      return report(command, CommandResult::ALARM_UNKNOWN);
    }
    if (!has_alarm()) {
      return report(command, CommandResult::ALREADY_SET);
    }
    // A stove can relight by itself once cleared: the clear passes the motor-run check of a stove start
    if (!is_free_of_motor_run(command)) {
      return false;
    }
    const WriteHandler on_done = [this, command](WriteResult result) {
      end_on_bus(command, result);
      wait_for_confirmation(command, result);
    };
    begin_on_bus(command);
    return mark_taken_if(bus_.clear_alarm(command.at_ms, on_done), command);
  }

  // Starts or stops a motor run, after is_motor_run_start_sendable or is_motor_run_stop_sendable. A start that
  // went out waits for a read to show its run, whatever the stove answered.
  bool send_motor_run(uint8_t group, const Command &command) {
    const bool is_start = command.value != 0.0f;
    if (is_start ? !is_motor_run_start_sendable(command) : !is_motor_run_stop_sendable(command)) {
      return false;
    }
    const WriteHandler on_done = [this, command, is_start](WriteResult result) {
      end_on_bus(command, result);
      if (is_start && is_frame_sent(result)) {
        start_waiting(command);
        return;
      }
      wait_for_confirmation(command, result);
    };
    begin_on_bus(command);
    return mark_taken_if(bus_.run_motor(group, is_start, command.at_ms, on_done), command);
  }

  // Changes one field of a chrono program and writes the whole program.
  bool send_chrono_write(const CodeRow &row, const Command &command) {
    ChronoPrograms programs;
    const uint16_t program_index = chrono_program_index(row);
    if (!bus_.read_chrono_programs(programs) || program_index >= CHRONO_PROGRAM_COUNT) {
      return report(command, CommandResult::NOT_WRITABLE);
    }
    ChronoProgram program = programs[program_index];
    uint8_t byte = chrono_byte(program, chrono_byte_index(row));
    if (row.type == ValueType::BIT) {
      const uint8_t mask = static_cast<uint8_t>(1u << row.bit);
      byte = static_cast<uint8_t>(command.value != 0.0f ? byte | mask : byte & ~mask);
    } else {
      std::vector<uint16_t> registers;
      if (!encode_number(row, command.value, registers) || registers[0] > UINT8_MAX) {
        return report(command, CommandResult::INVALID_VALUE);
      }
      byte = static_cast<uint8_t>(registers[0]);
    }
    set_chrono_byte(program, chrono_byte_index(row), byte);
    if (!program.has_valid_times()) {
      return report(command, CommandResult::INVALID_VALUE);
    }
    if (program == programs[program_index]) {
      return report(command, CommandResult::ALREADY_SET);
    }
    const bool is_taken = bus_.write_chrono_program(
        program, command.at_ms, [this, command](WriteResult result) { finish(command, to_command_result(result)); });
    return mark_taken_if(is_taken, command);
  }

  // RESULTS

  // After the stove answered a function 0x42 or 0x43 command: waits for the stove to report what it asked for.
  void wait_for_confirmation(const Command &command, WriteResult result) {
    if (result != WriteResult::CONFIRMED) {
      finish(command, to_command_result(result));
      return;
    }
    if (is_confirmed(command)) {
      // CONFIRMED comes only from inside Bus::loop
      finish_confirmed(command, bus_.loop_time_ms());
      return;
    }
    start_waiting(command);
  }

  // Keeps the command until the stove reports it, confirmation_timeout_ms pass or the link goes down.
  void start_waiting(Command command) {
    command.link_losses_before = bus_.link_loss_count();
    waiting_for_confirmation_.push_back(std::move(command));
  }

  // Ends a function 0x42 or 0x43 command the stove reported at `now_ms`. A clear (D012 = 0) is followed by its
  // start.
  void finish_confirmed(const Command &command, uint32_t now_ms) {
    finish(command, CommandResult::CONFIRMED);
    if (command.code == codes::ALARM) {
      send_start_after_clear(command, now_ms);
    }
  }

  // Starts the stove (F000 = 1) at `now_ms`, after a confirmed clear, unless an F000 command was asked for, sent
  // or refused, since the clear was.
  void send_start_after_clear(const Command &clear, uint32_t now_ms) {
    const Command start = {codes::STOVE_POWER, 1.0f, now_ms, clear.source};
    if (stove_power_command_count_ != clear.stove_power_commands_before) {
      report(start, CommandResult::CANCELLED);
      return;
    }
    send(start);
  }

  // Ends a command that was not sent. Always false, the value send_ returns then.
  bool report(const Command &command, CommandResult result) {
    finish(command, result);
    return false;
  }

  static std::string value_text(const Command &command) {
    const bool is_whole = command.value == std::floor(command.value);
    return command.code + "=" + format_number(command.value, is_whole ? 0 : 2);
  }

  // Ends a command with `result`: keeps it as the last result, counts it and calls on_command_result. A start
  // that ended "already set" no longer counts toward its rate limit.
  void finish(const Command &command, CommandResult result) {
    std::string text = value_text(command) + " " + command_result_to_string(result);
    if (result == CommandResult::REFUSED) {
      text += " (exception " + std::to_string(bus_.last_exception_code()) + ")";
    }
    last_command_result = text;
    command_result_count += 1;
    if (on_command_result) {
      on_command_result(text, command.source);
    }
    // A bit already set wrote nothing: the start does not count toward the rate limit
    StartRecord *start = find_start(command);
    if (result == CommandResult::ALREADY_SET && start != nullptr && start->taken_ms == command.at_ms) {
      start->taken_ms.reset();
    }
  }

  Bus &bus_;
  const CodeTable &table_;
  uint32_t now_ms_ = 0;
  // Commands sent with function 0x42 or 0x43 that the stove answered and has not reported yet, and motor-run
  // starts that went out with any other answer or none.
  std::vector<Command> waiting_for_confirmation_;
  // One record per entry of START_COMMANDS, in the same order.
  std::array<StartRecord, START_COMMAND_COUNT> starts_;
  // When the bus last ended a stove start (F000 = 1) that may have gone out. Empty once
  // motor_run_after_stove_start_ms is over.
  std::optional<uint32_t> stove_start_went_out_ms_;
  // F000 commands asked for since boot, sent or not.
  uint32_t stove_power_command_count_ = 0;
  // True from pellet loading, or a pellet loading start of the board that is unfinished, until a read shows the
  // logic state left the motor run; and when the feeder bit (D100) was last on or unread in it, or that start
  // was last unfinished.
  bool has_seen_pellet_loading_ = false;
  uint32_t pellet_loading_last_seen_ms_ = 0;
};

// STATES

// True for a value of codes::STATE the profile names.
inline bool is_known_state(int state) {
  const StoveProfile &profile = stove_profile();
  return state == profile.state_off || state == profile.state_igniting || state == profile.state_on ||
         state == profile.state_extinguishing || state == profile.state_failure;
}

// True for a value of codes::STATE in which the stove burns: igniting, on or extinguishing.
inline bool is_burning_state(int state) {
  const StoveProfile &profile = stove_profile();
  return state == profile.state_igniting || state == profile.state_on || state == profile.state_extinguishing;
}

// ON TIME

constexpr float SECONDS_PER_HOUR = 3600.0f;

// How long the stove has been on since it was last turned on: the start and the end of that run, as Unix
// timestamps. Persisted by the board, so a reboot does not restart the count.
struct OnTime {
  uint32_t started_at = 0;  // 0: never turned on
  uint32_t ended_at = 0;    // 0: still on

  bool is_running() const { return started_at != 0 && ended_at == 0; }

  // Records the stove turning on or off at `timestamp`. Returns true when that started or ended a run.
  bool update(bool is_burning, uint32_t timestamp) {
    if (is_burning == is_running()) {
      return false;
    }
    if (is_burning) {
      started_at = timestamp;
      ended_at = 0;
    } else {
      ended_at = timestamp;
    }
    return true;
  }

  // The hours of the run, up to `timestamp` while it still runs. NAN before the first run.
  float hours(uint32_t timestamp) const {
    if (started_at == 0) {
      return NAN;
    }
    const uint32_t end = is_running() ? timestamp : ended_at;
    return end > started_at ? static_cast<float>(end - started_at) / SECONDS_PER_HOUR : 0.0f;
  }
};

// Records the stove turning on or off in `on_time` at `timestamp`, the board's clock as a Unix timestamp, 0 while
// it is not set. Records nothing with no clock, while the stove does not answer, or while its state is unread or
// a value the profile does not name. Returns true when that started or ended a run.
inline bool update_on_time(OnTime &on_time, const Stove &stove, uint32_t now_ms, uint32_t timestamp) {
  if (timestamp == 0 || !stove.has_value_if_connected(codes::STATE, now_ms)) {
    return false;
  }
  const int state = static_cast<int>(stove.get_number(codes::STATE));
  if (!is_known_state(state)) {
    return false;
  }
  return on_time.update(is_burning_state(state), timestamp);
}

// REFRESH

// When the entities should update: at once after a command ended, and at most once per interval_ms after a value
// read from the stove changed.
struct EntityRefresh {
  uint32_t interval_ms;
  uint32_t shown_data_version = 0;
  uint32_t shown_command_result_count = 0;
  uint32_t refreshed_ms = 0;

  // `data_version` is Bus::data_version(), `command_result_count` Stove::command_result_count. True once per
  // refresh that is due.
  bool is_due(uint32_t data_version, uint32_t command_result_count, uint32_t now_ms) {
    const bool has_new_data = data_version != shown_data_version;
    const bool has_new_command_result = command_result_count != shown_command_result_count;
    const bool is_interval_over = now_ms - refreshed_ms >= interval_ms;
    if (!has_new_command_result && !(has_new_data && is_interval_over)) {
      return false;
    }
    shown_data_version = data_version;
    shown_command_result_count = command_result_count;
    refreshed_ms = now_ms;
    return true;
  }
};

// STRING CONVERSIONS

// A value of codes::STATE as text; "unknown" for a value the profile does not name.
inline std::string state_to_string(int state) {
  const StoveProfile &profile = stove_profile();
  if (state == profile.state_off) {
    return "off";
  }
  if (state == profile.state_igniting) {
    return "igniting";
  }
  if (state == profile.state_on) {
    return "on";
  }
  if (state == profile.state_extinguishing) {
    return "extinguishing";
  }
  if (state == profile.state_failure) {
    return "failure";
  }
  return UNKNOWN_TEXT;
}

// A value of codes::ALARM as text, "none" for 0. Alarm 5 stopped the fire until cleared (seen live); the other
// alarms per Ceza's tables.
inline std::string alarm_to_string(int alarm) {
  if (alarm == 0) {
    return "none";
  }
  const StoveProfile &profile = stove_profile();
  for (size_t index = 0; index < profile.alarm_text_count; index++) {
    if (profile.alarm_texts[index].alarm == alarm) {
      return profile.alarm_texts[index].text;
    }
  }
  return "Alarm A" + std::to_string(alarm);
}

}  // namespace ceza_modbus
