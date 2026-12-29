// The second source file of the stove's test program, as a firmware has more than one: a use of the start-type
// commands, and the address of each table of the stove as this file sees it.
#include <string>

#include CEZA_TABLE_HEADER
#include "ceza-stove-limits.h"
#include "ceza-stove.h"

namespace second_source_file {

bool is_start_code(const std::string &code) { return ceza_modbus::is_start_code(code); }

const void *start_commands() { return &ceza_modbus::START_COMMANDS; }
const void *start_state_codes() { return &ceza_modbus::START_STATE_CODES; }
const void *own_function_codes() { return &ceza_modbus::OWN_FUNCTION_CODES; }
const void *limit_codes() { return &ceza_modbus::LIMIT_CODES; }
const void *thermostat_limit_codes() { return &ceza_modbus::THERMOSTAT_LIMIT_CODES; }

}  // namespace second_source_file
