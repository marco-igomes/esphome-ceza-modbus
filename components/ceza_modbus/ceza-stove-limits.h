// The stove's limits that shape the entities: the thermostat's presets, fan modes and target range, and the
// numbers' ranges. Read from the stove at every boot; a command of such an entity goes only while the stove gives
// the same range.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

#include "ceza-bus.h"
#include "ceza-register-table.h"
#include "ceza-stove.h"

namespace ceza_modbus {

// The codes whose range only a number takes.
constexpr const char *COMBUSTION_AIR_OFFSET_CODE = "E616";
constexpr const char *PELLET_RECIPE_CODE = "E618";
constexpr const char *SERVICE_INTERVAL_CODE = "C101";  // hours

// The codes whose limits the entities take, in the order of StoveLimits::ranges.
constexpr std::array<const char *, 6> LIMIT_CODES = {
    codes::TARGET_TEMPERATURE,  // the thermostat's and the number's target range
    codes::POWER_LEVEL,         // its highest value: the last power level preset
    codes::ROOM_FAN_LEVEL,      // its highest value: the level that means automatic
    COMBUSTION_AIR_OFFSET_CODE,
    PELLET_RECIPE_CODE,
    SERVICE_INTERVAL_CODE,
};
// The codes whose ranges the thermostat takes.
constexpr std::array<const char *, 3> THERMOSTAT_LIMIT_CODES = {
    codes::TARGET_TEMPERATURE,
    codes::POWER_LEVEL,
    codes::ROOM_FAN_LEVEL,
};
// The thermostat's presets and fan modes take one digit.
constexpr int32_t HIGHEST_LISTED_POWER_LEVEL = 9;
constexpr int32_t HIGHEST_ROOM_FAN_AUTOMATIC_LEVEL = 10;
// How long the boot waits for the stove's limits before Wi-Fi starts.
constexpr uint32_t LIMITS_WAIT_MS = 10000;

struct LimitRange {
  int32_t minimum = 0;
  int32_t maximum = 0;
  bool is_set = false;  // false: the stove gave no usable range for the code
  bool operator==(const LimitRange &other) const = default;
};

// Why a code's limits, or the thermostat's, are not used.
enum class LimitsProblem {
  NONE,
  NOT_READ,              // the bus has no answer yet for the code's limits block
  NO_THERMOSTAT_RANGE,   // one of the thermostat's three codes has no usable range
  NOT_IN_TABLE,
  WHOLE_RANGE,
  EMPTY_RANGE,
  TOO_MANY_POWER_LEVELS,
  TOO_MANY_ROOM_FAN_LEVELS,
};

// The limits of LIMIT_CODES.
struct StoveLimits {
  std::array<LimitRange, LIMIT_CODES.size()> ranges = {};

  bool operator==(const StoveLimits &other) const = default;

  // The set range of `code`; nullptr when it is not one of LIMIT_CODES or the stove gave none.
  const LimitRange *find(const char *code) const {
    for (size_t index = 0; index < LIMIT_CODES.size(); index++) {
      if (std::strcmp(LIMIT_CODES[index], code) == 0) {
        return this->ranges[index].is_set ? &this->ranges[index] : nullptr;
      }
    }
    return nullptr;
  }
  bool has_any_range() const {
    return std::any_of(this->ranges.begin(), this->ranges.end(), [](const LimitRange &range) { return range.is_set; });
  }
  // Both: called only after thermostat_limits_problem gave NONE.
  int highest_power_level() const { return this->find(codes::POWER_LEVEL)->maximum; }
  int room_fan_automatic_level() const { return this->find(codes::ROOM_FAN_LEVEL)->maximum; }
};

// What the stove gives now for one code of LIMIT_CODES; fills `range` when the result is NONE.
inline LimitsProblem read_limit(const Bus &bus, const CodeTable &table, const char *code, LimitRange &range) {
  const CodeRow *row = find_code(table, code);
  if (row == nullptr) {
    return LimitsProblem::NOT_IN_TABLE;
  }
  RegisterLimits read;
  if (!bus.read_limits(row->address, read)) {
    return LimitsProblem::NOT_READ;
  }
  if (read.is_whole_range()) {
    return LimitsProblem::WHOLE_RANGE;
  }
  if (read.minimum >= read.maximum) {
    return LimitsProblem::EMPTY_RANGE;
  }
  range = {read.minimum, read.maximum, true};
  return LimitsProblem::NONE;
}

// The limits of every code, once the stove gave each code of the table its limits; none before.
inline std::optional<StoveLimits> read_stove_limits(const Bus &bus, const CodeTable &table) {
  StoveLimits limits;
  for (size_t index = 0; index < LIMIT_CODES.size(); index++) {
    if (read_limit(bus, table, LIMIT_CODES[index], limits.ranges[index]) == LimitsProblem::NOT_READ) {
      return std::nullopt;
    }
  }
  return limits;
}

// NONE when `limits` gives the thermostat its three ranges and both lists fit one digit.
inline LimitsProblem thermostat_limits_problem(const StoveLimits &limits) {
  for (const char *code : THERMOSTAT_LIMIT_CODES) {
    if (limits.find(code) == nullptr) {
      return LimitsProblem::NO_THERMOSTAT_RANGE;
    }
  }
  if (limits.highest_power_level() > HIGHEST_LISTED_POWER_LEVEL) {
    return LimitsProblem::TOO_MANY_POWER_LEVELS;
  }
  if (limits.room_fan_automatic_level() > HIGHEST_ROOM_FAN_AUTOMATIC_LEVEL) {
    return LimitsProblem::TOO_MANY_ROOM_FAN_LEVELS;
  }
  return LimitsProblem::NONE;
}

// The texts below name both values.
static_assert(HIGHEST_LISTED_POWER_LEVEL == 9 && HIGHEST_ROOM_FAN_AUTOMATIC_LEVEL == 10);

// The log text of a problem; empty for NONE.
inline const char *limits_problem_to_string(LimitsProblem problem) {
  switch (problem) {
    case LimitsProblem::NOT_READ:
      return "the stove has not given them yet";
    case LimitsProblem::NO_THERMOSTAT_RANGE:
      return "no usable limits read";
    case LimitsProblem::NOT_IN_TABLE:
      return "the table has no such code";
    case LimitsProblem::WHOLE_RANGE:
      return "the stove gives no limit for it";
    case LimitsProblem::EMPTY_RANGE:
      return "the stove gave a minimum that is not below its maximum";
    case LimitsProblem::TOO_MANY_POWER_LEVELS:
      return "the stove's highest power level is above 9";
    case LimitsProblem::TOO_MANY_ROOM_FAN_LEVELS:
      return "the stove's room fan automatic level is above 10";
    case LimitsProblem::NONE:
      break;
  }
  return "";
}

// The limits as one line for a text sensor; "none" for a code with no set range.
inline std::string stove_limits_to_string(const StoveLimits &limits) {
  if (!limits.has_any_range()) {
    return "none";
  }
  const LimitRange *power_level = limits.find(codes::POWER_LEVEL);
  const LimitRange *room_fan_level = limits.find(codes::ROOM_FAN_LEVEL);
  const auto range_text = [&limits](const char *code, const char *unit) {
    const LimitRange *found = limits.find(code);
    return found == nullptr ? std::string("none")
                            : std::to_string(found->minimum) + " to " + std::to_string(found->maximum) + unit;
  };
  const std::string power_levels =
      power_level == nullptr ? std::string("none") : "1 to " + std::to_string(power_level->maximum);
  const std::string room_fan_levels = room_fan_level == nullptr
                                          ? std::string("none")
                                          : "1 to " + std::to_string(room_fan_level->maximum - 1) + " and automatic";
  return "power levels " + power_levels + ", room fan levels " + room_fan_levels + ", target " +
         range_text(codes::TARGET_TEMPERATURE, " °C") + ", combustion air offset " +
         range_text(COMBUSTION_AIR_OFFSET_CODE, "") + ", pellet recipe " + range_text(PELLET_RECIPE_CODE, "") +
         ", service interval " + range_text(SERVICE_INTERVAL_CODE, " h");
}

// Why a command of the entity that takes `code`'s range may not go now; none when the stove gives that range now.
// `code` nullptr: the entity's range is fixed.
inline std::optional<CommandResult> limits_refusal(const Bus &bus, const CodeTable &table, const StoveLimits *limits,
                                                   const char *code) {
  if (code == nullptr) {
    return std::nullopt;
  }
  const LimitRange *boot_range = limits != nullptr ? limits->find(code) : nullptr;
  if (boot_range == nullptr) {
    return CommandResult::LIMITS_UNKNOWN;
  }
  LimitRange range;
  const LimitsProblem problem = read_limit(bus, table, code, range);
  if (problem == LimitsProblem::NOT_READ) {
    return CommandResult::LIMITS_UNKNOWN;
  }
  if (problem != LimitsProblem::NONE || range != *boot_range) {
    return CommandResult::LIMITS_CHANGED;
  }
  return std::nullopt;
}

// The same for a ranged command of the thermostat: a change of any of its three ranges wins over one unread.
inline std::optional<CommandResult> thermostat_limits_refusal(const Bus &bus, const CodeTable &table,
                                                              const StoveLimits *limits) {
  if (limits == nullptr || thermostat_limits_problem(*limits) != LimitsProblem::NONE) {
    return CommandResult::LIMITS_UNKNOWN;
  }
  std::optional<CommandResult> refusal;
  for (const char *code : THERMOSTAT_LIMIT_CODES) {
    const std::optional<CommandResult> code_refusal = limits_refusal(bus, table, limits, code);
    if (code_refusal == CommandResult::LIMITS_CHANGED) {
      return code_refusal;
    }
    if (code_refusal.has_value()) {
      refusal = code_refusal;
    }
  }
  return refusal;
}

// Sends `value` to `code`, and to `second_code` when given; not sent while limits_refusal of `range_code` says why.
inline bool send_number(Stove &stove, const StoveLimits *limits, const char *range_code, const char *code,
                        const char *second_code, float value, uint32_t now_ms, const std::string &source) {
  const std::optional<CommandResult> refusal = limits_refusal(stove.bus(), stove.table(), limits, range_code);
  if (refusal.has_value()) {
    const std::string shown_code = second_code != nullptr ? pair_code(code, second_code) : code;
    return stove.report_not_sent(shown_code.c_str(), value, *refusal, source);
  }
  if (second_code != nullptr) {
    return stove.send_command_pair(code, second_code, value, now_ms, source);
  }
  return stove.send_command(code, value, now_ms, source);
}

// Where the entities' limits came from.
enum class LimitsSource {
  WAITING,  // boot: nothing chosen yet
  STOVE,    // read from the stove at this boot
  NONE,     // the stove was late: the ranged entities are not available at this boot
};

// What the hub does after one LimitsChooser::update.
struct LimitsStep {
  bool is_applied = false;         // give the entities limits() (or none, for NONE)
  bool is_reboot_due = false;      // restart once so every client gets the entities
  bool is_restart_needed = false;  // the limits came late and the board may not restart itself: say so
  bool is_changed = false;         // the stove gives other limits than at boot: say so
  bool is_status_changed = false;  // publish the two status entities
};

// Chooses the limits at boot, then follows the stove's reads. `wait_ms`: how long the boot waits for the stove.
class LimitsChooser {
 public:
  // `can_reboot`: false when this boot followed a software restart.
  LimitsChooser(uint32_t wait_ms, bool can_reboot) : wait_ms_(wait_ms), can_reboot_(can_reboot) {}

  // `read`: read_stove_limits now. `elapsed_ms`: time since the boot wait started. `is_idle`: no command is
  // unfinished, D006 is read and shows no motor run on or starting, and no start's rate limit or wait after a stove
  // start runs.
  LimitsStep update(const std::optional<StoveLimits> &read, uint32_t elapsed_ms, bool is_idle) {
    LimitsStep step;
    if (this->source_ == LimitsSource::WAITING) {
      if (read.has_value()) {
        this->limits_ = *read;
        this->source_ = LimitsSource::STOVE;
        this->is_same_as_stove_ = true;
      } else if (elapsed_ms >= this->wait_ms_) {
        this->source_ = LimitsSource::NONE;
      } else {
        return step;
      }
      step.is_applied = true;
      step.is_status_changed = true;
      return step;
    }
    if (this->source_ == LimitsSource::NONE) {
      // Once per boot; never after a software restart, so never twice in a row
      const bool is_usable_read = read.has_value() && read->has_any_range();
      if (!is_usable_read || this->is_reboot_asked_) {
        return step;
      }
      if (!this->can_reboot_) {
        this->is_reboot_asked_ = true;
        step.is_restart_needed = true;
      } else if (is_idle) {
        this->is_reboot_asked_ = true;
        step.is_reboot_due = true;
      }
      return step;
    }
    // The entities keep the boot's limits: a client gets lists only when it connects
    const bool is_same = read.has_value() && *read == this->limits_;
    if (read.has_value() && !is_same && !this->is_change_reported_) {
      this->is_change_reported_ = true;
      step.is_changed = true;
    }
    if (is_same != this->is_same_as_stove_) {
      this->is_same_as_stove_ = is_same;
      step.is_status_changed = true;
    }
    return step;
  }

  LimitsSource source() const { return this->source_; }
  bool has_limits() const { return this->source_ == LimitsSource::STOVE; }
  // The limits the entities show; meaningful only while has_limits().
  const StoveLimits &limits() const { return this->limits_; }
  // has_limits(), and the last read gave the same limits.
  bool is_same_as_stove() const { return this->is_same_as_stove_; }

 protected:
  uint32_t wait_ms_;
  bool can_reboot_;
  LimitsSource source_{LimitsSource::WAITING};
  StoveLimits limits_;
  bool is_same_as_stove_{false};
  bool is_reboot_asked_{false};
  bool is_change_reported_{false};
};

}  // namespace ceza_modbus
