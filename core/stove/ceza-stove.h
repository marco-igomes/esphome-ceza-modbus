// A stove with a Ceza controller, by Ceza code: reads a code's value from the bus's register image through the
// register table, and sends a command for a code and says how it ended. Also the stove's states and alarms in
// words. No register address is named here: the table holds them. Platform-independent C++ with injected
// timestamps, so it also builds and runs on a host; ceza-stove-esphome.h binds it to ESPHome.
//
// A command for a setting is written to its register and read back. Three codes go another way:
//   D012 = 0     clear alarm (function 0x42); confirmed when the stove reports no alarm
//   D100, D104   pellet loading and burner cleaning (function 0x43); the stove runs either as logic state 10,
//                so each is confirmed when that run starts or ends
// Read from the stove, D100 and D104 are the state of the feeder motor and the extractor motor: on while the
// fire burns too.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ceza-bus.h"
#include "ceza-register-table.h"

namespace ceza_modbus {

// A command sent with function 0x42 or 0x43 is confirmed by what the stove reports within this time.
constexpr uint32_t ACKNOWLEDGE_TIMEOUT_MS = 10000;

// The codes this layer's own logic reads. An entity names any other code as text, such as "D507".
namespace codes {
constexpr const char *STOVE_POWER = "F000";      // 1 on, 0 off
constexpr const char *MODE = "F001";             // 0 manual, 1 automatic
constexpr const char *STATE = "D009";            // states
constexpr const char *LOGIC_STATE = "D006";      // the step the stove is in; see logic_states
constexpr const char *ALARM = "D012";            // 0 or the alarm number; sending 0 clears it
constexpr const char *PELLET_LOADING = "D100";   // sent: a run of the pellet feeder with the stove off
constexpr const char *BURNER_CLEANING = "D104";  // sent: a run of the fumes extractor with the stove off
}  // namespace codes

// Values of codes::STATE.
namespace states {
constexpr int OFF = 1;
constexpr int IGNITING = 2;
constexpr int ON = 3;
constexpr int EXTINGUISHING = 4;
constexpr int FAILURE = 5;
}  // namespace states

// Values of codes::LOGIC_STATE this layer reads.
namespace logic_states {
constexpr int MANUAL_MOTOR_CONTROL = 10;  // pellet loading or burner cleaning, with the stove off
}  // namespace logic_states

// How a command ended.
enum class CommandResult {
  ACKNOWLEDGED,         // the stove holds or reports the sent value
  ALREADY_SET,          // nothing to send: the stove already held it
  ACKNOWLEDGE_TIMEOUT,  // sent and answered, not reported within ACKNOWLEDGE_TIMEOUT_MS
  NOT_KEPT,             // written, but the stove holds another value
  REFUSED,              // the stove refused it
  NO_ANSWER,            // sent, no valid answer
  NOT_CONNECTED,        // not sent: the link is down
  READ_ONLY,            // not sent: the board is set to read only
  STOVE_NOT_OFF,        // not sent: a manual run starts only with the stove off
  OUT_OF_LIMITS,        // not sent: outside the limits the stove gave for the setting
  LIMITS_UNKNOWN,       // not sent: the stove's limits for the setting are not read yet
  INVALID_VALUE,        // not sent: the code cannot take this value
  NOT_WRITABLE,         // not sent: the code is read only, or not in the table
};

// The user-facing text of a CommandResult.
inline const char *command_result_to_string(CommandResult result) {
  switch (result) {
    case CommandResult::ACKNOWLEDGED:
      return "confirmed";
    case CommandResult::ALREADY_SET:
      return "confirmed: already set";
    case CommandResult::ACKNOWLEDGE_TIMEOUT:
      return "not confirmed by the stove";
    case CommandResult::NOT_KEPT:
      return "not kept by the stove";
    case CommandResult::REFUSED:
      return "refused by the stove";
    case CommandResult::NO_ANSWER:
      return "no answer from the stove";
    case CommandResult::NOT_CONNECTED:
      return "not sent: no link to the stove";
    case CommandResult::READ_ONLY:
      return "not sent: the board is set to read only";
    case CommandResult::STOVE_NOT_OFF:
      return "not sent: the stove is not off";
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
      return CommandResult::ACKNOWLEDGED;
    case WriteResult::ALREADY_SET:
      return CommandResult::ALREADY_SET;
    case WriteResult::NOT_KEPT:
      return CommandResult::NOT_KEPT;
    case WriteResult::REFUSED:
      return CommandResult::REFUSED;
    case WriteResult::NO_ANSWER:
      return CommandResult::NO_ANSWER;
    case WriteResult::NOT_CONNECTED:
      return CommandResult::NOT_CONNECTED;
    case WriteResult::READ_ONLY:
      return CommandResult::READ_ONLY;
  }
  return CommandResult::NO_ANSWER;
}

// Percent of a level's value that one recipe step adds or takes away. The stove uses the large step on one side
// of zero and the small step on the other.
constexpr float RECIPE_LARGE_STEP_PERCENT = 100.0f / 30.0f;
constexpr float RECIPE_SMALL_STEP_PERCENT = 100.0f / 60.0f;

// The pellet recipe's steps as the percent they change the feeder's running time by. NAN stays NAN.
inline float pellet_recipe_to_percent(float steps) {
  return steps * (steps < 0.0f ? RECIPE_LARGE_STEP_PERCENT : RECIPE_SMALL_STEP_PERCENT);
}

// The combustion air offset's steps as the percent they change the airflow and the extractor speed by. NAN stays NAN.
inline float combustion_air_offset_to_percent(float steps) {
  return steps * (steps < 0.0f ? RECIPE_SMALL_STEP_PERCENT : RECIPE_LARGE_STEP_PERCENT);
}

// True for the codes that start a manual run with the stove off: pellet loading and burner cleaning.
inline bool is_manual_run_code(const std::string &code) {
  return code == codes::PELLET_LOADING || code == codes::BURNER_CLEANING;
}

// One stove on one bus.
class Stove {
 public:
  // Called with "<code>=<value> <result text>" each time a command ends.
  std::function<void(const std::string &)> on_command_result;

  // Commands that went out on the wire since boot.
  uint32_t commands_sent_count = 0;
  // The last command's result as text, and the number of commands that ended.
  std::string last_command_result;
  uint32_t command_result_count = 0;

  Stove(Bus &bus, const CodeTable &table) : bus_(bus), table_(table) {}

  Bus &bus() { return bus_; }
  const CodeTable &table() const { return table_; }

  // STATUSES

  // True once the stove's value for this code was read. False for a code the table does not hold.
  bool has_status(const char *code) const {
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

  // True while the stove reports an alarm.
  bool has_alarm() const { return get_number(codes::ALARM) > 0.0f; }

  // True while the stove runs pellet loading or burner cleaning, whichever `code` is. It runs either as logic
  // state 10, with the feeder motor on for pellet loading.
  bool is_manual_run_on(const std::string &code) const {
    const bool is_manual_motor_control = get_number(codes::LOGIC_STATE) == logic_states::MANUAL_MOTOR_CONTROL;
    const bool is_feeder_on = is_on(codes::PELLET_LOADING);
    if (code == codes::PELLET_LOADING) {
      return is_manual_motor_control && is_feeder_on;
    }
    return is_manual_motor_control && !is_feeder_on;
  }

  // COMMANDS

  // Sends `value` for a code. Returns false when nothing was sent; the result then says why. Every command
  // ends with one result, at once or after the stove answered. A setting the stove already holds is not sent.
  bool send_command(const char *code, float value, uint32_t now_ms) {
    const CodeRow *row = find_code(table_, code);
    const Command command = {code, value, now_ms};
    if (row == nullptr || row->write == WriteMethod::NONE) {
      return refuse(command, CommandResult::NOT_WRITABLE);
    }
    if (bus_.read_only) {
      return refuse(command, CommandResult::READ_ONLY);
    }
    if (!bus_.is_connected(now_ms)) {
      return refuse(command, CommandResult::NOT_CONNECTED);
    }
    switch (row->write) {
      case WriteMethod::REGISTER:
        return send_register_write(*row, command);
      case WriteMethod::CLEAR_ALARM:
        return send_clear_alarm(command);
      case WriteMethod::PELLET_LOADING:
        return send_manual_run(command_groups::PELLET_LOADING, command);
      case WriteMethod::FUMES_EXTRACTOR:
        return send_manual_run(command_groups::FUMES_EXTRACTOR, command);
      case WriteMethod::CHRONO:
        return send_chrono_write(*row, command);
      default:
        return refuse(command, CommandResult::NOT_WRITABLE);
    }
  }

  // To call every few milliseconds: ends the commands the stove reported, and those it did not report in time.
  void loop(uint32_t now_ms) {
    for (auto waiting = unacknowledged_.begin(); waiting != unacknowledged_.end();) {
      const bool is_acknowledged = is_reported(*waiting);
      if (!is_acknowledged && now_ms - waiting->at_ms <= ACKNOWLEDGE_TIMEOUT_MS) {
        ++waiting;
        continue;
      }
      const Command command = *waiting;
      waiting = unacknowledged_.erase(waiting);
      finish(command, is_acknowledged ? CommandResult::ACKNOWLEDGED : CommandResult::ACKNOWLEDGE_TIMEOUT);
    }
  }

 private:
  struct Command {
    std::string code;
    float value;
    uint32_t at_ms;
  };

  // Reads the row's registers from the bus's image; for CHRONO the row's byte of its program.
  bool read_registers(const CodeRow &row, uint16_t *registers) const {
    if (row.location == ValueLocation::CHRONO) {
      ChronoPrograms programs;
      if (!bus_.read_chrono_programs(programs) || row.address >= CHRONO_PROGRAM_COUNT) {
        return false;
      }
      registers[0] = chrono_byte(programs[row.address], row.count);
      return true;
    }
    const RegisterKind kind = row.location == ValueLocation::HOLDING ? RegisterKind::HOLDING : RegisterKind::INPUT;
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
  bool is_reported(const Command &command) const {
    if (is_manual_run_code(command.code)) {
      return has_status(codes::LOGIC_STATE) && is_manual_run_on(command.code) == (command.value != 0.0f);
    }
    return has_status(command.code.c_str()) && get_number(command.code.c_str()) == command.value;
  }

  // SENDING

  bool send_register_write(const CodeRow &row, const Command &command) {
    const WriteHandler on_done = [this, command](WriteResult result) { finish(command, to_command_result(result)); };
    if (row.type == ValueType::BIT) {
      const uint16_t mask = static_cast<uint16_t>(1u << row.bit);
      commands_sent_count += 1;
      bus_.write_register_bits(row.address, mask, command.value != 0.0f ? mask : 0, command.at_ms, on_done);
      return true;
    }
    std::vector<uint16_t> registers;
    if (!encode_number(row, command.value, registers)) {
      return refuse(command, CommandResult::INVALID_VALUE);
    }
    for (size_t index = 0; index < registers.size(); index++) {
      RegisterLimits limits;
      if (!bus_.read_limits(static_cast<uint16_t>(row.address + index), limits)) {
        return refuse(command, CommandResult::LIMITS_UNKNOWN);
      }
      if (!limits.is_whole_range() && !limits.allows(limit_value(row, registers[index]))) {
        return refuse(command, CommandResult::OUT_OF_LIMITS);
      }
    }
    uint16_t held[ROW_REGISTERS_MAX];
    const bool is_already_set = read_registers(row, held) && std::equal(registers.begin(), registers.end(), held);
    if (is_already_set) {
      finish(command, CommandResult::ALREADY_SET);
      return false;
    }
    commands_sent_count += 1;
    bus_.write_registers(row.address, registers, command.at_ms, on_done);
    return true;
  }

  // Sends nothing with no alarm present.
  bool send_clear_alarm(const Command &command) {
    if (command.value != 0.0f) {
      return refuse(command, CommandResult::INVALID_VALUE);
    }
    if (has_status(codes::ALARM) && !has_alarm()) {
      finish(command, CommandResult::ALREADY_SET);
      return false;
    }
    commands_sent_count += 1;
    bus_.clear_alarm(command.at_ms, [this, command](WriteResult result) { wait_for_report(command, result); });
    return true;
  }

  // A run starts only with the stove off; a stop is always sent.
  bool send_manual_run(uint8_t group, const Command &command) {
    const bool is_start = command.value != 0.0f;
    if (is_start && get_number(codes::STATE) != states::OFF) {
      return refuse(command, CommandResult::STOVE_NOT_OFF);
    }
    commands_sent_count += 1;
    bus_.run_motor(group, is_start, command.at_ms,
                   [this, command](WriteResult result) { wait_for_report(command, result); });
    return true;
  }

  // Changes one field of a chrono program and writes the whole program.
  bool send_chrono_write(const CodeRow &row, const Command &command) {
    ChronoPrograms programs;
    if (!bus_.read_chrono_programs(programs) || row.address >= CHRONO_PROGRAM_COUNT) {
      return refuse(command, CommandResult::NOT_WRITABLE);
    }
    ChronoProgram program = programs[row.address];
    uint8_t byte = chrono_byte(program, row.count);
    if (row.type == ValueType::BIT) {
      const uint8_t mask = static_cast<uint8_t>(1u << row.bit);
      byte = static_cast<uint8_t>(command.value != 0.0f ? byte | mask : byte & ~mask);
    } else {
      std::vector<uint16_t> registers;
      if (!encode_number(row, command.value, registers) || registers[0] > 0xFF) {
        return refuse(command, CommandResult::INVALID_VALUE);
      }
      byte = static_cast<uint8_t>(registers[0]);
    }
    set_chrono_byte(program, row.count, byte);
    if (!program.has_valid_times()) {
      return refuse(command, CommandResult::INVALID_VALUE);
    }
    if (program == programs[row.address]) {
      finish(command, CommandResult::ALREADY_SET);
      return false;
    }
    commands_sent_count += 1;
    bus_.write_chrono_program(program, command.at_ms,
                              [this, command](WriteResult result) { finish(command, to_command_result(result)); });
    return true;
  }

  // RESULTS

  // After the stove answered a function 0x42 or 0x43 command: waits for the stove to report what it asked for.
  void wait_for_report(const Command &command, WriteResult result) {
    if (result != WriteResult::CONFIRMED) {
      finish(command, to_command_result(result));
      return;
    }
    if (is_reported(command)) {
      finish(command, CommandResult::ACKNOWLEDGED);
      return;
    }
    unacknowledged_.push_back(command);
  }

  bool refuse(const Command &command, CommandResult result) {
    finish(command, result);
    return false;
  }

  void finish(const Command &command, CommandResult result) {
    const bool is_whole = command.value == std::floor(command.value);
    last_command_result =
        command.code + "=" + format_number(command.value, is_whole ? 0 : 2) + " " + command_result_to_string(result);
    command_result_count += 1;
    if (on_command_result) {
      on_command_result(last_command_result);
    }
  }

  Bus &bus_;
  const CodeTable &table_;
  // Commands sent with function 0x42 or 0x43 that the stove answered and has not reported yet.
  std::vector<Command> unacknowledged_;
};

// ON TIME

// True for a value of codes::STATE in which the stove burns: igniting, on or extinguishing.
inline bool is_burning_state(int state) {
  return state == states::IGNITING || state == states::ON || state == states::EXTINGUISHING;
}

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
    return end > started_at ? static_cast<float>(end - started_at) / 3600.0f : 0.0f;
  }
};

// STRING CONVERSIONS

// A value of codes::STATE as text. An unknown value is returned as its number.
inline std::string state_to_string(int state) {
  switch (state) {
    case states::OFF:
      return "off";
    case states::IGNITING:
      return "igniting";
    case states::ON:
      return "on";
    case states::EXTINGUISHING:
      return "extinguishing";
    case states::FAILURE:
      return "failure";
    default:
      return std::to_string(state);
  }
}

// A value of codes::ALARM as text, "none" for 0. Every alarm stops the stove until it is cleared.
inline std::string alarm_to_string(int alarm) {
  switch (alarm) {
    case 0:
      return "none";
    case 1:
      return "Ignition failed";
    case 2:
      return "Flame went out";
    case 3:
      return "Pellet tank too hot";
    case 4:
      return "Fumes too hot";
    case 5:
      return "Fumes pressure switch";
    case 6:
      return "Combustion airflow";
    case 7:
      return "Door open";
    case 8:
      return "Fumes extractor fault";
    case 9:
      return "Fumes temperature sensor fault";
    case 10:
      return "Igniter fault";
    case 11:
      return "Pellet feeder fault";
    case 15:
      return "Pellet level";
    case 16:
      return "Water pressure";
    case 18:
      return "Water too hot";
    default:
      return "Alarm A" + std::to_string(alarm);
  }
}

}  // namespace ceza_modbus
