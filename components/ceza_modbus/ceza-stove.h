// A stove with a Ceza controller, by Ceza code: reads a code's value through the register table, sends a command
// for a code and says how it ended. Its safety rules: docs/safety.md.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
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
constexpr const char *ROOM_THERMOSTAT = "F003";     // the room thermostat: 1 on, 0 off
constexpr const char *ECO_STOP = "F004";            // eco stop: 1 on, 0 off
constexpr const char *TARGET_TEMPERATURE = "E001";  // the room temperature the stove aims for
constexpr const char *POWER_LEVEL = "E600";         // the power level in manual mode
constexpr const char *ROOM_FAN_LEVEL = "E601";      // the room fan's level; one level means automatic
constexpr const char *ROOM_TEMPERATURE = "D508";    // the stove's own room probe, the thermostat's current temperature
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
};

// The profile in use. Defined by the table file the component includes.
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
  JUST_ANSWERING,    // not sent: a start sooner than Stove::start_after_answering_start_ms after answers started, or
                     // one the bus ended because answers started again after it was asked for
  NOT_ANSWERING,     // not sent: a start the bus ended at its turn, after no valid answer for a while
  UNKNOWN_FIRMWARE,  // not sent: the controller firmware is not one the table lists
  WRITES_BLOCKED,    // not sent: Bus::is_write_allowed said no at its turn, after the bus took the command
  TURNED_OFF_BEFORE_SENT,  // not sent: a stove start dropped by a stop asked for before its write went out
  ALARM_PRESENT,     // not sent: a start while the stove shows an alarm
  ALARM_UNKNOWN,     // not sent: the alarm was not read yet
  STOVE_NOT_OFF,     // not sent: a motor-run start, or the stop of a run no read shows yet, needs the stove off
  STOVE_TURNED_ON,   // not sent: a motor run starts only while F000 reads 0 and no F000 = 1 waits or just went out
  MOTOR_RUN_ON,      // not sent: the stove and a motor run start only while no motor run is on or starting
  STATE_UNKNOWN,     // not sent: a state the command needs is unread; for a start read too long ago or not known
  OUT_OF_LIMITS,     // not sent: outside the limits the stove gave for the setting
  LIMITS_UNKNOWN,    // not sent: the stove's limits for the setting are not read yet
  LIMITS_CHANGED,    // not sent: the stove gives other limits than the entity took at boot
  INVALID_VALUE,     // not sent: the code cannot take this value
  NOT_WRITABLE,      // not sent: the code cannot be written, or not this way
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
    case CommandResult::JUST_ANSWERING:
      return "not sent: the stove just started answering";
    case CommandResult::NOT_ANSWERING:
      return "not sent: the stove stopped answering";
    case CommandResult::UNKNOWN_FIRMWARE:
      return "not sent: unknown controller firmware";
    case CommandResult::WRITES_BLOCKED:
      return "not sent: controller firmware unread or unknown";
    case CommandResult::TURNED_OFF_BEFORE_SENT:
      return "not sent: turned off before it was sent";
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
    case CommandResult::OUT_OF_LIMITS:
      return "not sent: outside the stove's limits";
    case CommandResult::LIMITS_UNKNOWN:
      return "not sent: the stove's limits are not read yet";
    case CommandResult::LIMITS_CHANGED:
      return "not sent: the stove's limits changed, restart the board";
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
    case WriteResult::DROPPED:
      return CommandResult::TURNED_OFF_BEFORE_SENT;
    case WriteResult::JUST_ANSWERING:
      return CommandResult::JUST_ANSWERING;
    case WriteResult::NOT_ANSWERING:
      return CommandResult::NOT_ANSWERING;
  }
  return CommandResult::NO_ANSWER;
}

// True for the codes that start a motor run with the stove off: pellet loading and burner cleaning.
inline bool is_motor_run_code(const std::string &code) {
  return code == codes::PELLET_LOADING || code == codes::BURNER_CLEANING;
}

// The kind of register a row's value is in. Not for CHRONO rows: they are read with function 0x43.
inline RegisterKind register_kind(ValueLocation location) {
  return location == ValueLocation::HOLDING_REGISTER ? RegisterKind::HOLDING_REGISTER : RegisterKind::INPUT_REGISTER;
}

// True for a number kept in one whole holding register and written as a register.
inline bool is_whole_register(const CodeRow &row) {
  const bool is_number = row.type == ValueType::UNSIGNED || row.type == ValueType::SIGNED;
  return row.write == WriteMethod::REGISTER && row.location == ValueLocation::HOLDING_REGISTER && is_number &&
         row.count == 1;
}

// True for a row whose registers hold a private value of the profile (overlaps_private_registers): kept out of
// "Log stove values".
inline bool is_private_row(const BusProfile &profile, const CodeRow &row) {
  if (row.location == ValueLocation::CHRONO) {
    return false;
  }
  return overlaps_private_registers(profile, register_kind(row.location), row.address, row.count);
}

// The start-type commands: each code with the value that can light the stove or start a motor run. Rate
// limited, one record each.
struct StartCommand {
  const char *code;
  float value;
};
inline constexpr StartCommand START_COMMANDS[] = {{codes::STOVE_POWER, 1.0f},     {codes::ALARM, 0.0f},
                                                  {codes::PELLET_LOADING, 1.0f},  {codes::BURNER_CLEANING, 1.0f},
                                                  {codes::ECO_STOP, 0.0f},        {codes::ROOM_THERMOSTAT, 0.0f},
                                                  {codes::MODE, 0.0f}};
constexpr size_t START_COMMAND_COUNT = sizeof(START_COMMANDS) / sizeof(START_COMMANDS[0]);

// The codes a start-type command needs read within Stove::start_state_max_age_ms.
inline constexpr const char *START_STATE_CODES[] = {codes::ALARM, codes::STATE};

// What the board remembers of the start-type commands of one code.
struct StartRecord {
  // Starts handed to the bus that the bus has not ended yet.
  uint8_t on_bus_count = 0;
  // When the last start the bus took was asked for. Empty once start_rate_limit_ms is over, or when that start
  // ended "already set".
  std::optional<uint32_t> taken_ms;
};

// The entry of START_COMMANDS for a code, or nullptr for a code that is not in it.
inline const StartCommand *find_start_command(const std::string &code) {
  for (const StartCommand &start : START_COMMANDS) {
    if (code == start.code) {
      return &start;
    }
  }
  return nullptr;
}

// True for a start-type command, one of START_COMMANDS: rate limited.
inline bool is_start_command(const std::string &code, float value) {
  const StartCommand *start = find_start_command(code);
  const bool is_on = value != 0.0f;
  return start != nullptr && is_on == (start->value != 0.0f);
}

// True for a code of START_COMMANDS, whatever the value.
inline bool is_start_code(const std::string &code) { return find_start_command(code) != nullptr; }

// The write methods with a function of their own, each with the one start-type code sent with it.
struct OwnFunctionCode {
  WriteMethod write;
  const char *code;
};
inline constexpr OwnFunctionCode OWN_FUNCTION_CODES[] = {
    {WriteMethod::CLEAR_ALARM, codes::ALARM},
    {WriteMethod::PELLET_LOADING, codes::PELLET_LOADING},
    {WriteMethod::BURNER_CLEANING, codes::BURNER_CLEANING},
};

// True when the row's code and write method go together: D012, D100 and D104 each with its own function, any other
// code with none of the three. Their start checks run only for that code with that function.
inline bool is_written_with_the_function_of_its_code(const CodeRow &row) {
  for (const OwnFunctionCode &own : OWN_FUNCTION_CODES) {
    const bool has_function = row.write == own.write;
    const bool is_its_code = std::strcmp(row.code, own.code) == 0;
    if (has_function != is_its_code) {
      return false;
    }
  }
  return true;
}

// The bits of one register: a row's bit number is below it.
constexpr uint8_t REGISTER_BIT_COUNT = 16;

// Bits of holding registers: `mask` in each of `register_count` registers from `first_register`. No bit: mask 0.
struct HoldingBits {
  uint16_t first_register;
  uint16_t register_count;
  uint16_t mask;
};

// The bits a row is kept in when it is a holding register row, and the bits its write as a register changes.
inline HoldingBits holding_bits(const CodeRow &row) {
  const bool is_in_holding_registers =
      row.location == ValueLocation::HOLDING_REGISTER || row.write == WriteMethod::REGISTER;
  if (!is_in_holding_registers) {
    return {0, 0, 0};
  }
  if (row.type == ValueType::BIT) {
    // A bit number past the register counts as every bit of it
    const uint16_t mask = row.bit < REGISTER_BIT_COUNT ? static_cast<uint16_t>(1u << row.bit) : UINT16_MAX;
    return {row.address, 1, mask};
  }
  const uint16_t written_count = row.type == ValueType::UNSIGNED_32 ? 2 : 1;
  return {row.address, std::max<uint16_t>(row.count, written_count), UINT16_MAX};
}

// True when both hold a bit of the same holding register.
inline bool share_a_bit(const HoldingBits &first, const HoldingBits &second) {
  const uint32_t first_end = static_cast<uint32_t>(first.first_register) + first.register_count;
  const uint32_t second_end = static_cast<uint32_t>(second.first_register) + second.register_count;
  const bool share_a_register = first.first_register < second_end && second.first_register < first_end;
  return share_a_register && (first.mask & second.mask) != 0;
}

// True when the row's write as a register changes a bit that a start-type code of another name is kept in: a
// command for the row would write that code with none of its start checks.
inline bool writes_bits_of_another_start_code(const CodeTable &table, const CodeRow &row) {
  if (row.write != WriteMethod::REGISTER) {
    return false;
  }
  const HoldingBits written = holding_bits(row);
  for (size_t index = 0; index < table.row_count; index++) {
    const CodeRow &other = table.rows[index];
    const bool is_another_start_code = is_start_code(other.code) && std::strcmp(other.code, row.code) != 0;
    if (is_another_start_code && share_a_bit(written, holding_bits(other))) {
      return true;
    }
  }
  return false;
}

// What a text sensor shows while its value is not known.
constexpr const char *UNKNOWN_TEXT = "unknown";

// The code a command of two codes shows, such as `E615+E616`.
inline std::string pair_code(const char *first_code, const char *second_code) {
  return std::string(first_code) + "+" + second_code;
}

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

// True for a value of codes::STATE that starts a run of the on time: igniting or on.
inline bool is_run_start_state(int state) {
  const StoveProfile &profile = stove_profile();
  return state == profile.state_igniting || state == profile.state_on;
}

// One stove on one bus.
class Stove {
 public:
  // Called with "<code>=<value> from <source>: taken" each time the bus takes a command to send.
  std::function<void(const std::string &text)> on_command_taken;
  // Called with "<code>=<value> <result text>", the command's source, and for the log a detail such as
  // "unread: D006" or "read 1.8 s ago: D012" (empty for most results), each time a command ends.
  std::function<void(const std::string &result, const std::string &source, const std::string &detail)>
      on_command_result;

  // A command sent with function 0x42 or 0x43 is confirmed by what the stove reports within this time.
  uint32_t confirmation_timeout_ms = 10000;
  // A start-type command of one code is refused for this long after the bus took the last one.
  uint32_t start_rate_limit_ms = 30000;
  // A motor-run start is refused for this long after a stove start (F000 = 1) of the board went out.
  uint32_t motor_run_after_stove_start_ms = 30000;
  // Every start-type command is refused for this long after a motor-run start of the board went out, also
  // across a link loss.
  uint32_t start_after_motor_run_start_ms = 10000;
  // Every start-type command is refused for this long after the stove started answering (Bus::answering_start_ms):
  // after a power cut the stove first reads the state it had, then resets.
  uint32_t start_after_answering_start_ms = 35000;
  // A start-type command is refused when a code of START_STATE_CODES was read longer ago than this when it was
  // asked for.
  uint32_t start_state_max_age_ms = 1500;
  // Burner cleaning shows off for this long after the feeder bit (D100) went off in a motor run, or first read
  // off after unread values: at the end of pellet loading that bit can go off before the logic state leaves the
  // run.
  uint32_t feeder_off_before_motor_run_end_ms = 5000;
  // When true, writes go out whatever the controller's firmware code (D002) reads.
  bool allow_unknown_firmware = false;
  // When true, "Stove" (F000) stays on at an alarm, as the stove keeps it; false: it goes off at each new alarm.
  bool allow_stove_to_stay_on_during_alarm = false;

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
  const Bus &bus() const { return bus_; }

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

  // True while the motor-run logic state (motor_run_logic_state) shows and the feeder bit (D100) matches `code`:
  // on for pellet loading, off for burner cleaning.
  bool is_motor_run_on(const std::string &code) const {
    const bool is_motor_run = get_number(codes::LOGIC_STATE) == stove_profile().motor_run_logic_state;
    const bool is_feeder_on = is_on(codes::PELLET_LOADING);
    if (code == codes::PELLET_LOADING) {
      return is_motor_run && is_feeder_on;
    }
    return is_motor_run && !is_feeder_on;
  }

  // is_motor_run_on as the switches show it at `now_ms`: burner cleaning shows off during a pellet loading start
  // of the board and for feeder_off_before_motor_run_end_ms after the feeder bit read off.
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

  // The _if_connected readers: once the bus loop marks the link down, read_register gives nothing; these readers
  // give unknown from the moment the link is down.

  // The code's value as a number while the stove answers. NAN (unknown) while it does not, or while unread.
  float get_number_if_connected(const char *code, uint32_t now_ms) const {
    return bus_.is_connected(now_ms) ? get_number(code) : NAN;
  }

  // True while the stove answers and the code's value was read.
  bool has_value_if_connected(const char *code, uint32_t now_ms) const {
    return bus_.is_connected(now_ms) && has_value(code);
  }

  // The code's value for a text sensor; "unknown" while the stove does not answer or the code is unread.
  // `to_string`, when given, converts the code's number: only for an UNSIGNED, SIGNED or BIT row of scale 1.
  std::string get_text_if_connected(const char *code, uint32_t now_ms,
                                    std::string (*to_string)(int) = nullptr) const {
    if (!has_value_if_connected(code, now_ms)) {
      return UNKNOWN_TEXT;
    }
    return to_string == nullptr ? get_string(code) : to_string(static_cast<int>(get_number(code)));
  }

  // True while the controller's firmware code (D002) was read and is one the table lists.
  bool is_firmware_known() const {
    return has_value(codes::FIRMWARE) && is_known_firmware(table_, get_string(codes::FIRMWARE));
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

  // True when the firmware code of get_firmware_since_link_up was read and is one the table lists.
  bool is_firmware_known_since_link_up() const {
    const std::string firmware_code = get_firmware_since_link_up();
    return !firmware_code.empty() && is_known_firmware(table_, firmware_code);
  }

  // COMMANDS
  // Each returns false when nothing was sent; the result then says why. Every command ends with one result, at
  // once or after the stove answered. A setting the stove already holds is not sent. `source` names who asked,
  // for the log.

  // Sends `value` for a code. D012 is cleared only by send_clear_alarm.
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
    const Command command = {pair_code(first_code, second_code), value, now_ms, source};
    if (!is_sendable(first, command) || !is_sendable(second, command)) {
      return false;
    }
    const bool are_whole_adjacent_registers = is_whole_register(*first) && is_whole_register(*second) &&
                                              second->address == first->address + 1;
    // A start-type code goes only through send, with its checks
    const bool has_start_code = is_start_code(first_code) || is_start_code(second_code);
    if (!are_whole_adjacent_registers || has_start_code) {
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

  // Starts the stove (F000 = 1) when every start check passes.
  bool send_start(uint32_t now_ms, const std::string &source) {
    now_ms_ = now_ms;
    return send({codes::STOVE_POWER, 1.0f, now_ms, source});
  }

  // Clears the alarm (D012 = 0) and sends nothing after it. With no alarm it sends nothing.
  bool send_clear_alarm(uint32_t now_ms, const std::string &source) {
    now_ms_ = now_ms;
    return send({codes::ALARM, 0.0f, now_ms, source});
  }

  // Ends a command that was not sent for a reason found outside this class, such as a preset with no level.
  bool report_not_sent(const char *code, float value, CommandResult result, const std::string &source) {
    return report({code, value, now_ms_, source}, result);
  }

  // To call every few milliseconds: ends the commands the stove reported, and those it did not report in time or
  // before the link went down; notes when pellet loading was last seen, for is_motor_run_shown_on; forgets the
  // starts whose rate limit or wait is over, and the start of answering whose start_after_answering_start_ms is over;
  // sends "Stove" off at a new alarm, see turn_stove_off_at_new_alarm.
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
    if (motor_run_start_went_out_ms_.has_value() &&
        now_ms - *motor_run_start_went_out_ms_ >= start_after_motor_run_start_ms) {
      motor_run_start_went_out_ms_.reset();
    }
    if (bus_.answering_start_count() != answering_starts_waited_ &&
        answering_for_ms(now_ms) >= start_after_answering_start_ms) {
      answering_starts_waited_ = bus_.answering_start_count();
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
    // A command still waiting when the link comes back must not confirm late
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
      finish(command, is_confirmed_now ? CommandResult::CONFIRMED : CommandResult::NOT_CONFIRMED);
    }
    turn_stove_off_at_new_alarm();
  }

  // True while no command the board took is on the bus or waits for the stove's report, the logic state (D006) is
  // read and shows no motor run on or starting, and no start's rate limit or wait after a stove start runs.
  bool is_idle() const {
    const bool is_start_remembered =
        stove_start_went_out_ms_.has_value() ||
        std::any_of(starts_.begin(), starts_.end(), [](const StartRecord &start) { return start.taken_ms.has_value(); });
    return !bus_.has_unfinished_write() && waiting_for_confirmation_.empty() && has_value(codes::LOGIC_STATE) &&
           !is_motor_run_on_or_starting() && !is_start_remembered;
  }

 private:
  // Sends "Stove" off (F000 = 0) once at a new alarm, unless allow_stove_to_stay_on_during_alarm. A new alarm is
  // one read after a read of none. An alarm first read after unread values is not new: after a restart, a link
  // loss, or a block that went stale.
  void turn_stove_off_at_new_alarm() {
    if (!has_value(codes::ALARM)) {
      has_read_no_alarm_ = false;
      return;
    }
    if (!has_alarm()) {
      has_read_no_alarm_ = true;
      return;
    }
    // The alarm stays new until F000 is read too
    if (!has_read_no_alarm_ || !has_value(codes::STOVE_POWER)) {
      return;
    }
    has_read_no_alarm_ = false;
    // Also an on that still waits: the stop drops it, or goes out after it
    const bool is_on_or_starting = is_on(codes::STOVE_POWER) || is_start_unfinished(codes::STOVE_POWER);
    // Read only: nothing to try, so no "not sent" result at each alarm
    if (!allow_stove_to_stay_on_during_alarm && !bus_.read_only && is_on_or_starting) {
      send_command(codes::STOVE_POWER, 0.0f, now_ms_, "alarm");
    }
  }

  // One command: the code and value asked for, when and by whom.
  struct Command {
    std::string code;
    float value;
    uint32_t at_ms;
    std::string source;
    // While it waits for the stove's report: Bus::link_loss_count() when it started to wait.
    uint32_t link_losses_before = 0;
  };

  // Sends a command after every check: the path to the bus for each code, D012 included. Only
  // send_command_pair writes on its own, and only whole numeric holding registers of codes outside START_COMMANDS.
  bool send(const Command &command) {
    const CodeRow *row = find_code(table_, command.code.c_str());
    if (!is_sendable(row, command)) {
      return false;
    }
    // Before the value is read as on or off: any other value would count as on. NAN is refused too
    const bool is_on_off_code = row->type == ValueType::BIT || is_start_code(command.code);
    if (is_on_off_code && command.value != 0.0f && command.value != 1.0f) {
      return report(command, CommandResult::INVALID_VALUE);
    }
    // A stove stop drops a waiting stove start only as a bit write of its register
    const bool is_stove_start = command.code == codes::STOVE_POWER && command.value != 0.0f;
    if (is_stove_start && !is_one_register_bit(*row)) {
      return report(command, CommandResult::NOT_WRITABLE);
    }
    const bool is_start = is_start_command(command.code, command.value);
    if (is_start && (!is_answering_long_enough(command) || !is_start_state_fresh(command))) {
      return false;
    }
    // The clear and the motor runs have checks of their own
    const bool has_stove_start_checks = is_start && command.code != codes::ALARM && !is_motor_run_code(command.code);
    if (has_stove_start_checks &&
        (!is_free_of_alarm(command) || !is_free_of_motor_run(command) || !is_start_state_read(command))) {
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
        is_taken = send_clear_alarm_command(command);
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

  // Reads the row's registers from the bus's image; for CHRONO the row's byte of its program.
  bool read_registers(const CodeRow &row, uint16_t *registers) const {
    if (row.location == ValueLocation::CHRONO) {
      ChronoPrograms programs;
      if (!bus_.read_chrono_programs(programs) || chrono_program_index(row) >= CHRONO_PROGRAM_COUNT ||
          chrono_byte_index(row) >= CHRONO_RECORD_SIZE) {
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

  // How long before `at_ms` the code's oldest register was last read. False for a code not in the table, a CHRONO
  // code, a row with no register, or a register whose poll block is unread or stale.
  bool get_read_age_ms(const char *code, uint32_t at_ms, uint32_t &age_ms) const {
    const CodeRow *row = find_code(table_, code);
    if (row == nullptr || row->location == ValueLocation::CHRONO || row->count == 0) {
      return false;
    }
    uint32_t oldest_age_ms = 0;
    for (size_t index = 0; index < row->count && index < ROW_REGISTERS_MAX; index++) {
      uint32_t read_ms = 0;
      const uint16_t address = static_cast<uint16_t>(row->address + index);
      if (!bus_.read_time_ms(register_kind(row->location), address, read_ms)) {
        return false;
      }
      // A read after `at_ms` is no age
      const int32_t since_read_ms = static_cast<int32_t>(at_ms - read_ms);
      if (since_read_ms > 0 && static_cast<uint32_t>(since_read_ms) > oldest_age_ms) {
        oldest_age_ms = static_cast<uint32_t>(since_read_ms);
      }
    }
    age_ms = oldest_age_ms;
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
    if (!is_start_command(command.code, command.value)) {
      return nullptr;
    }
    return &starts_[find_start_command(command.code) - START_COMMANDS];
  }

  // Counts a start-type command as on the bus. To call right before the bus call: the bus calls the command's
  // handler once, also for a write it does not take.
  void begin_on_bus(const Command &command) {
    StartRecord *start = find_start(command);
    if (start != nullptr) {
      start->on_bus_count += 1;
    }
  }

  // To call first in the command's handler: the bus ended it. Empties `taken_ms` of a start that ended "already
  // set"; notes when a stove start (F000 = 1) or a motor-run start that may have gone out ended.
  void end_on_bus(const Command &command, WriteResult result) {
    StartRecord *start = find_start(command);
    if (start == nullptr) {
      return;
    }
    if (start->on_bus_count > 0) {
      start->on_bus_count -= 1;
    }
    // A bit already set wrote nothing: the start does not count toward the rate limit
    if (result == WriteResult::ALREADY_SET && start->taken_ms == command.at_ms) {
      start->taken_ms.reset();
    }
    // The stove may act on a start that went out, whatever it answered
    if (!is_frame_sent(result)) {
      return;
    }
    // The master ended the write in the bus loop running now
    if (command.code == codes::STOVE_POWER) {
      stove_start_went_out_ms_ = bus_.loop_time_ms();
    } else if (is_motor_run_code(command.code)) {
      motor_run_start_went_out_ms_ = bus_.loop_time_ms();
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

  // True while a motor run shows (logic state motor_run_logic_state), a start of either motor run is unfinished,
  // or one went out less than start_after_motor_run_start_ms ago.
  bool is_motor_run_on_or_starting() const {
    return get_number(codes::LOGIC_STATE) == stove_profile().motor_run_logic_state ||
           is_start_unfinished(codes::PELLET_LOADING) || is_start_unfinished(codes::BURNER_CLEANING) ||
           motor_run_start_went_out_ms_.has_value();
  }

  // True when the row's registers hold `raw` and no write to them waits: a value queued behind another is not
  // "held".
  bool is_held(const CodeRow &row, const uint16_t *raw) const {
    uint16_t held[ROW_REGISTERS_MAX];
    return !bus_.has_waiting_write(row.address) && read_registers(row, held) &&
           std::equal(raw, raw + std::min<size_t>(row.count, ROW_REGISTERS_MAX), held);
  }

  // CHECKS

  // True while the controller firmware, as last read since the link came up, is one the table lists, or
  // allow_unknown_firmware is set. A stale firmware code does not block: a stop taken before its block went stale
  // still goes out.
  bool is_write_allowed() const { return allow_unknown_firmware || is_firmware_known_since_link_up(); }

  // True for "Stove" off: F000 = 0.
  static bool is_stove_stop(const Command &command) {
    return command.code == codes::STOVE_POWER && command.value == 0.0f;
  }

  // True for a row that is one bit, written as a register.
  static bool is_one_register_bit(const CodeRow &row) {
    return row.write == WriteMethod::REGISTER && row.type == ValueType::BIT;
  }

  // The checks every command passes before its own: writable, not read only, connected, known firmware. The
  // firmware code (D002) must be read now; for F000 = 0 its last read since the link came up is enough. Reports
  // why not.
  bool is_sendable(const CodeRow *row, const Command &command) {
    // "Stove" off goes out as one bit inside its register, whatever else the table keeps in that bit
    const bool is_stop_of_one_bit =
        row != nullptr && is_stove_stop(command) && is_one_register_bit(*row) && row->bit < REGISTER_BIT_COUNT;
    // Any other start-type write goes out only for its own code, where its start checks run
    const bool is_writable = row != nullptr && row->write != WriteMethod::NONE &&
                             is_written_with_the_function_of_its_code(*row) &&
                             (is_stop_of_one_bit || !writes_bits_of_another_start_code(table_, *row));
    if (!is_writable) {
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
      return report_unread(command, codes::FIRMWARE);
    }
    if (!is_write_allowed()) {
      return report(command, CommandResult::UNKNOWN_FIRMWARE);
    }
    return true;
  }

  // How long the stove was answering at `at_ms`, since Bus::answering_start_ms: 0 for a time before it.
  uint32_t answering_for_ms(uint32_t at_ms) const {
    // Signed: the bus may take the start at a later time than a loop or a command of the stove
    const int32_t since_start_ms = static_cast<int32_t>(at_ms - bus_.answering_start_ms());
    return since_start_ms > 0 ? static_cast<uint32_t>(since_start_ms) : 0;
  }

  // A start goes out only once the stove was answering for start_after_answering_start_ms when it was asked for.
  // Reports why not.
  bool is_answering_long_enough(const Command &command) {
    if (bus_.answering_start_count() == answering_starts_waited_) {
      return true;
    }
    const uint32_t answering_ms = answering_for_ms(command.at_ms);
    if (answering_ms >= start_after_answering_start_ms) {
      return true;
    }
    // Rounded down to a tenth, so a refused time never shows as the wait
    const float answering_seconds = std::floor(static_cast<float>(answering_ms) / 100.0f) / 10.0f;
    return report(command, CommandResult::JUST_ANSWERING,
                  "answering for " + format_number(answering_seconds, 1) + " s");
  }

  // A start goes out only with no read of a code of START_STATE_CODES older than start_state_max_age_ms when it
  // was asked for. Reports why not.
  bool is_start_state_fresh(const Command &command) {
    for (const char *code : START_STATE_CODES) {
      uint32_t age_ms = 0;
      if (get_read_age_ms(code, command.at_ms, age_ms) && age_ms > start_state_max_age_ms) {
        // Rounded up to a tenth, so a refused age never shows as the limit
        const float age_seconds = std::ceil(static_cast<float>(age_ms) / 100.0f) / 10.0f;
        return report(command, CommandResult::STATE_UNKNOWN,
                      "read " + format_number(age_seconds, 1) + " s ago: " + code);
      }
    }
    return true;
  }

  // A start goes out only with every code of START_STATE_CODES read, and the stove state one the profile names.
  // Reports why not.
  bool is_start_state_read(const Command &command) {
    for (const char *code : START_STATE_CODES) {
      uint32_t unused_age_ms = 0;
      if (!get_read_age_ms(code, command.at_ms, unused_age_ms)) {
        return report_unread(command, code);
      }
    }
    // The stove reads 0 while it resets after a power cut
    const float state = get_number(codes::STATE);
    if (!is_known_state(static_cast<int>(state))) {
      return report(command, CommandResult::STATE_UNKNOWN,
                    std::string("not a known state: ") + codes::STATE + "=" + format_number(state, 0));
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

  // Every start-type command goes out only with the logic state read and no motor run on or starting
  // (is_motor_run_on_or_starting). Reports why not.
  bool is_free_of_motor_run(const Command &command) {
    if (!has_value(codes::LOGIC_STATE)) {
      return report_unread(command, codes::LOGIC_STATE);
    }
    if (is_motor_run_on_or_starting()) {
      return report(command, CommandResult::MOTOR_RUN_ON);
    }
    return true;
  }

  // A motor-run start, or the stop of a run no read shows yet, goes out only with the stove state read and off.
  // Reports why not.
  bool is_stove_off(const Command &command) {
    if (!has_value(codes::STATE)) {
      return report_unread(command, codes::STATE);
    }
    if (get_number(codes::STATE) != stove_profile().state_off) {
      return report(command, CommandResult::STOVE_NOT_OFF);
    }
    return true;
  }

  // A motor run starts only with the stove off and not turned on (F000 reads 0, no stove start on the bus, none
  // that went out in the last motor_run_after_stove_start_ms), no motor run on and no motor-run start
  // unfinished. Nothing is sent while a value it reads is unread. Reports why not.
  bool is_motor_run_start_sendable(const Command &command) {
    if (!is_stove_off(command)) {
      return false;
    }
    if (!has_value(codes::STOVE_POWER)) {
      return report_unread(command, codes::STOVE_POWER);
    }
    // The stove state follows a stove start by seconds, and F000 can stay on while the state reads off
    const bool is_stove_turned_on =
        is_on(codes::STOVE_POWER) || is_start_unfinished(codes::STOVE_POWER) || stove_start_went_out_ms_.has_value();
    if (is_stove_turned_on) {
      return report(command, CommandResult::STOVE_TURNED_ON);
    }
    // The stove keeps a second run's request and starts it when the first ends. A start the last read does not
    // show yet counts as a run on. The codes of START_STATE_CODES must be read too.
    return is_free_of_motor_run(command) && is_start_state_read(command);
  }

  // A motor run's stop is sent while that run is on, or while its own start is unfinished with the stove off.
  // Nothing is sent while a value that decides it is unread. Reports why not.
  bool is_motor_run_stop_sendable(const Command &command) {
    if (!is_motor_run_read()) {
      return report_unread(command, has_value(codes::LOGIC_STATE) ? codes::PELLET_LOADING : codes::LOGIC_STATE);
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
    const bool is_start = is_start_command(command.code, command.value);
    if (row.type == ValueType::BIT) {
      const uint16_t mask = static_cast<uint16_t>(1u << row.bit);
      const uint16_t bits = command.value != 0.0f ? mask : 0;
      begin_on_bus(command);
      // A stop does not wait for the poll that follows a request with no answer
      const bool is_taken = mark_taken_if(bus_.write_register_bits(row.address, mask, bits, command.at_ms, on_done,
                                                                   is_stove_stop(command), is_start),
                                          command);
      // A stove start whose write frame has not gone out is not sent after a stop, also a stop the bus did not take
      if (is_stove_stop(command)) {
        const uint16_t start_bits = mask;
        bus_.drop_unsent_bit_writes(row.address, mask, start_bits);
      }
      return is_taken;
    }
    std::vector<uint16_t> registers;
    if (!encode_within_limits(row, command, registers)) {
      return false;
    }
    if (is_held(row, registers.data())) {
      return report(command, CommandResult::ALREADY_SET);
    }
    begin_on_bus(command);
    return mark_taken_if(
        bus_.write_registers(row.address, registers, command.at_ms, on_done, is_stove_stop(command), is_start),
        command);
  }

  // Sends the clear (function 0x42) when an alarm is present and its checks pass.
  bool send_clear_alarm_command(const Command &command) {
    if (!has_value(codes::ALARM)) {
      return report(command, CommandResult::ALARM_UNKNOWN);
    }
    if (!has_alarm()) {
      return report(command, CommandResult::ALREADY_SET);
    }
    // A stove can relight by itself once cleared: the clear passes the motor-run and read checks of a stove start
    if (!is_free_of_motor_run(command) || !is_start_state_read(command)) {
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
    if (!bus_.read_chrono_programs(programs) || program_index >= CHRONO_PROGRAM_COUNT ||
        chrono_byte_index(row) >= CHRONO_RECORD_SIZE) {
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
        program, command.at_ms, [this, command](WriteResult result) { finish(command, to_command_result(result)); },
        is_start_command(command.code, command.value));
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
      finish(command, CommandResult::CONFIRMED);
      return;
    }
    start_waiting(command);
  }

  // Keeps the command until the stove reports it, confirmation_timeout_ms pass or the link goes down.
  void start_waiting(Command command) {
    command.link_losses_before = bus_.link_loss_count();
    waiting_for_confirmation_.push_back(std::move(command));
  }

  // Ends a command that was not sent. Always false, the value send_ returns then. `detail` goes to the log only.
  bool report(const Command &command, CommandResult result, const std::string &detail = std::string()) {
    finish(command, result, detail);
    return false;
  }

  // Ends a command that was not sent because `code` is unread.
  bool report_unread(const Command &command, const char *code) {
    return report(command, CommandResult::STATE_UNKNOWN, std::string("unread: ") + code);
  }

  static std::string value_text(const Command &command) {
    const bool is_whole = command.value == std::floor(command.value);
    return command.code + "=" + format_number(command.value, is_whole ? 0 : 2);
  }

  // Ends a command with `result`: keeps it as the last result, counts it and calls on_command_result last, so a
  // command asked for from inside the call finds this one ended.
  void finish(const Command &command, CommandResult result, const std::string &detail = std::string()) {
    std::string text = value_text(command) + " " + command_result_to_string(result);
    if (result == CommandResult::REFUSED) {
      text += " (exception " + std::to_string(bus_.last_exception_code()) + ")";
    }
    last_command_result = text;
    command_result_count += 1;
    if (on_command_result) {
      on_command_result(text, command.source, detail);
    }
  }

  Bus &bus_;
  const CodeTable &table_;
  uint32_t now_ms_ = 0;
  // True once the alarm (D012) read none since it was last unread: the next alarm read is then a new one.
  bool has_read_no_alarm_ = false;
  // Commands sent with function 0x42 or 0x43 that the stove answered and has not reported yet, and motor-run
  // starts that went out with any other answer or none.
  std::vector<Command> waiting_for_confirmation_;
  // One record per entry of START_COMMANDS, in the same order.
  std::array<StartRecord, START_COMMAND_COUNT> starts_;
  // When the bus last ended a stove start (F000 = 1) that may have gone out. Empty once
  // motor_run_after_stove_start_ms is over.
  std::optional<uint32_t> stove_start_went_out_ms_;
  // When the bus last ended a motor-run start that may have gone out. Empty once start_after_motor_run_start_ms
  // is over.
  std::optional<uint32_t> motor_run_start_went_out_ms_;
  // Bus::answering_start_count() once the start_after_answering_start_ms of that start was over: 0 before the
  // first. answering_for_ms alone would hold starts again from 24.8 days of answers on.
  uint32_t answering_starts_waited_ = 0;
  // True from pellet loading, or a pellet loading start of the board that is unfinished, until a read shows the
  // logic state left the motor run.
  bool has_seen_pellet_loading_ = false;
  // When pellet loading last showed (the motor-run logic state with D100 on), a value of the run was last unread
  // after it, or a pellet loading start of the board was last unfinished.
  uint32_t pellet_loading_last_seen_ms_ = 0;
};

// ON TIME

constexpr float SECONDS_PER_HOUR = 3600.0f;

// How long the stove has been on since it was last turned on: the start and the end of that run, as Unix
// timestamps. Its start and end are persisted by the board, so a reboot does not restart the count.
struct OnTime {
  uint32_t started_at = 0;  // 0: never turned on
  uint32_t ended_at = 0;    // 0: still on
  // Time of the last update_on_time that read the stove burning; RAM only, 0 after a restart.
  uint32_t last_seen_burning_at = 0;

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

// True while the stove answers and its state reads a value the profile names; `state` gets that value.
inline bool read_known_state(const Stove &stove, uint32_t now_ms, int &state) {
  if (!stove.has_value_if_connected(codes::STATE, now_ms)) {
    return false;
  }
  state = static_cast<int>(stove.get_number(codes::STATE));
  return is_known_state(state);
}

// Records the stove turning on or off in `on_time` at `timestamp`, the board's clock as a Unix timestamp (0: not
// set); nothing with no clock or no known state (read_known_state). A run starts when the stove reads igniting or
// on; extinguishing goes on with a run and starts none. A run ends at the last call that read the stove burning,
// or at `timestamp` with none since the board started. Returns true when that started or ended a run.
inline bool update_on_time(OnTime &on_time, const Stove &stove, uint32_t now_ms, uint32_t timestamp) {
  int state = 0;
  if (timestamp == 0 || !read_known_state(stove, now_ms, state)) {
    return false;
  }
  const bool is_burning = is_burning_state(state);
  if (is_burning) {
    on_time.last_seen_burning_at = timestamp;
  }
  const bool has_burning_read = on_time.last_seen_burning_at != 0;
  const uint32_t recorded_at = is_burning || !has_burning_read ? timestamp : on_time.last_seen_burning_at;
  // After "Clear alarm" the stove reads extinguishing with no start
  const bool is_in_run = is_burning && (on_time.is_running() || is_run_start_state(state));
  return on_time.update(is_in_run, recorded_at);
}

// The hours of the current on time at `timestamp`. While a run goes on (`is_running()`): up to `timestamp` while the
// stove reads burning, up to `last_seen_burning_at`, when known, while it reads off or failure; NAN otherwise. Else
// the last run's hours.
inline float current_on_time_hours(const OnTime &on_time, const Stove &stove, uint32_t now_ms, uint32_t timestamp) {
  if (!on_time.is_running()) {
    return on_time.hours(timestamp);
  }
  int state = 0;
  if (timestamp == 0 || !read_known_state(stove, now_ms, state)) {
    return NAN;
  }
  if (is_burning_state(state)) {
    return on_time.hours(timestamp);
  }
  return on_time.last_seen_burning_at == 0 ? NAN : on_time.hours(on_time.last_seen_burning_at);
}

// REFRESH

// When the entities should update: at once after a command ended, and at most once per interval_ms after a value
// read from the stove changed.
struct EntityRefresh {
  uint32_t interval_ms;
  uint32_t shown_data_version = 0;
  uint32_t shown_command_result_count = 0;
  uint32_t refreshed_ms = 0;

  // True once per refresh that is due. `data_version` is Bus::data_version(), `command_result_count`
  // Stove::command_result_count.
  bool is_due(uint32_t data_version, uint32_t command_result_count, uint32_t now_ms) {
    const bool has_new_data = data_version != shown_data_version;
    const bool has_new_command_result = command_result_count != shown_command_result_count;
    const bool is_interval_over = now_ms - refreshed_ms >= interval_ms;
    const bool is_due_now = has_new_command_result || (has_new_data && is_interval_over);
    if (!is_due_now) {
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

// A value of codes::ALARM as text, "none" for 0.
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
