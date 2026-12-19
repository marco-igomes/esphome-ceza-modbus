"""Fails when the component or an example breaks a safety rule the stove's own checks cannot keep.

In the examples (examples/*.yaml):
  - a switch or climate of another platform than ceza_modbus without `restore_mode: DISABLED` or
    `restore_mode: NO_RESTORE`: a reboot of the board would send a command
  - a lambda that starts the stove (F000 = 1) other than through send_start, or sends D012 other than through
    send_clear_alarm; the code as text or as codes::STOVE_POWER and codes::ALARM
  - a lambda that calls a write of the bus (write_registers, write_register_bits, clear_alarm, run_motor,
    write_chrono_program) or stove().send: each skips every check of the stove
  - a lambda that names the master's write check, read only, transmit, allow_unknown_firmware, a wait or limit
    of the bus or the stove, or a hook of its log, or calls setup_bus or setup_stove: each would undo a check
  - a switch of another platform than ceza_modbus that sends D100 or D104 without `entity_category: config`
  - `actions:` (or the older `services:`) under `api:`, a `web_server:`, an `mqtt:` or a `zigbee:`: a way in that
    sends commands
In the component's own code (components/ceza_modbus/ceza-modbus.* and <entity type>/stove-*):
  - the same rules for the start, the alarm, the writes and the members, outside `//` comments
  - setup_bus and setup_stove called other than once each, in ceza-modbus.cpp
  - a restore of a state at boot (get_initial_state, restore_state_, make_entity_preference, ESPPreferenceObject)
  - the switch class without its stove start through send_start
  - an entity class with an update() that is not a RefreshedEntity, but the counter sensor
In the component's Python tables, read as text:
  - switch/__init__.py without its refusal of `restore_mode`, `initial_state` and `restore_state`, with a
    default restore mode other than DISABLED, or without `block_inverted=True` in its switch schema
  - a switch row of D100 or D104 without `entity_category: config`
  - climate/__init__.py that names a restore, or another POWER_PRESET_PREFIX than ceza-stove-climate.h
  - the F001 select with its options in another order than manual, automatic: its index 1 sends F001 = 1
  - F000 in a command row other than the stove switch, or D012 in any command row
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import ast
import re
import sys
from collections.abc import Iterator
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
EXAMPLES = Path("examples")
COMPONENT = Path("components") / "ceza_modbus"
COMPONENT_NAME = "ceza_modbus"

TOP_LEVEL_KEY = re.compile(r"^(\w[\w ]*):")
# Any list item of a top-level key starts an entity, whichever key comes first
ENTITY_START = re.compile(r"^  - ")
RESTORE_MODE = re.compile(r"^    restore_mode: (\w+)")
PLATFORM = re.compile(r"^  (?:- |  )platform: (\w+)")
# F000 as text or as its name in codes::
STOVE_POWER = r"(?:\"F000\"|(?:\w+::)*codes::STOVE_POWER\b)"
# A start sent as a plain on/off or number command, such as send_on("F000", ...) or send_command("F000", 1, ...)
PLAIN_START = re.compile(rf"send_on\(\s*{STOVE_POWER}|send_command\(\s*{STOVE_POWER}\s*,(?!\s*0(?:\.0f?)?\s*,)")
# D012 in any send_ call: only send_clear_alarm may clear the alarm
ALARM_COMMAND = re.compile(r"send_\w+\(\s*(?:\"D012\"|(?:\w+::)*codes::ALARM\b)")
# A write of the bus, called on bus() or on a variable that holds it
BUS_WRITE = re.compile(r"\b(?:write_registers|write_register_bits|clear_alarm|run_motor|write_chrono_program)\s*\(")
STOVE_SEND = re.compile(r"\bstove\(\)\s*(?:\.|->)\s*send\s*\(")
# Members of the bus and the stove that hold a check of the board, one of its waits and limits, or a hook of its log
BOARD_CHECK_MEMBERS = (
    "is_write_allowed", "read_only", "transmit", "sends_board_info", "answer_timeout_ms", "request_gap_ms",
    "silent_interval_ms", "late_answer_wait_ms", "frame_gap_ms", "poll_interval_ms", "stale_block_ms",
    "input_block_max_age_ms", "connection_timeout_ms", "command_max_age_ms", "max_waiting_writes",
    "board_info_interval_ms", "allow_unknown_firmware", "confirmation_timeout_ms", "start_rate_limit_ms",
    "motor_run_after_stove_start_ms", "start_after_motor_run_start_ms", "start_state_max_age_ms",
    "feeder_off_before_motor_run_end_ms", "on_command_taken", "on_command_result", "on_exchange", "on_clock_result",
    "on_stove_clock_read",
)
# One of those members, named in a lambda or in the component's code
WRITE_CONTROL = re.compile(rf"(?:\.|->)(?:{'|'.join(BOARD_CHECK_MEMBERS)})\b")
SETUP_CALL = re.compile(r"\b(setup_bus|setup_stove)\s*\(")
# The one file that may call each setup function, once
SETUP_FILE = COMPONENT / "ceza-modbus.cpp"
# The two motor-run codes, as text or as their names in codes::
MOTOR_RUN_CODES = ("D100", "D104")
MOTOR_RUN_CODE = re.compile(r"send_\w+\(\s*(?:\"D10[04]\"|(?:\w+::)*codes::(?:PELLET_LOADING|BURNER_CLEANING)\b)")
ENTITY_CATEGORY = re.compile(r"^    entity_category: (\w+)")
# At any indent under `api:`, also with a comment after `api:`
API_ACTIONS = re.compile(r"^api:[ \t]*(?:#.*)?$(?:\n(?:[ #].*)?$)*?\n[ \t]+(?:actions|services):", re.MULTILINE)
# Each way in that sends commands: its pattern, the key it names, and who can then send
WAYS_IN = (
    (API_ACTIONS, "api: actions:", "a client"),
    (re.compile(r"^web_server:", re.MULTILINE), "web_server:", "a browser"),
    (re.compile(r"^mqtt:", re.MULTILINE), "mqtt:", "a broker client"),
    (re.compile(r"^zigbee:", re.MULTILINE), "zigbee:", "a Zigbee network"),
)

# The restore mode each entity domain of another platform must have
RESTORE_MODES = {"switch": "DISABLED", "climate": "NO_RESTORE"}

# The component's C++ files the rules read: the hub and the entity classes, one folder per entity type
CODE_FILES = ("ceza-modbus.*", "*/stove-*")
RESTORE_CALL = re.compile(r"\b(?:get_initial_state\w*|restore_state_|make_entity_preference)\b|\bESPPreferenceObject\b")
CLASS_START = re.compile(r"^class (\w+)\s*:([^{]*)\{", re.MULTILINE)
UPDATE_DECLARED = re.compile(r"\bvoid update\(\) override\b")
REFRESHED_BASE = re.compile(r"\bpublic RefreshedEntity\b")
# The polled class that updates at its interval only, as the counters always did
NOT_REFRESHED_CLASSES = {"StoveCounterSensor"}
SWITCH_CLASS_FILE = COMPONENT / "switch" / "stove-switch.cpp"
STOVE_START = re.compile(r"\bsend_start\s*\(")
STOVE_POWER_NAME = re.compile(r"\bcodes::STOVE_POWER\b")

# The Python tables of the component's command entities, by file
COMMAND_TABLES = {"number/__init__.py": "NUMBERS", "select/__init__.py": "SELECTS", "switch/__init__.py": "SWITCHES"}
STOVE_POWER_CODE = "F000"
ALARM_CODE = "D012"
SWITCH_FILE = "switch/__init__.py"
CLIMATE_FILE = "climate/__init__.py"
SELECT_FILE = "select/__init__.py"
CLIMATE_HEADER = "ceza-stove-climate.h"
HEADER_PRESET_PREFIX = re.compile(r'\bPOWER_PRESET_PREFIX = "([^"]*)"')
# The mode's select: its options by the code's values 0 and 1, as the select class sends them
MODE_CODE = "F001"
MODE_OPTIONS = ["manual", "automatic"]
# The one command row that may send F000: the stove switch, whose "on" is a stove start
STOVE_POWER_ROW = (SWITCH_FILE, "stove")
# The keys of ESPHome's switch schema that set a state at boot, by the names the switch file uses
BOOT_STATE_KEYS = ("CONF_RESTORE_MODE", "CONF_INITIAL_STATE", "CONF_RESTORE_STATE")
DEFAULT_RESTORE_MODE = "DISABLED"
RESTORE_WORD = re.compile(r"restore", re.IGNORECASE)


def entities(text: str) -> Iterator[tuple[str | None, int, list[str]]]:
    """Each list item of a top-level key: its domain, the number of its first line, and its lines."""
    domain, entity_line, lines = None, None, []
    for number, line in enumerate(text.splitlines(), start=1):
        top_level = TOP_LEVEL_KEY.match(line)
        entity_start = ENTITY_START.match(line)
        if top_level or entity_start:
            if entity_line is not None:
                yield domain, entity_line, lines
            entity_line, lines = None, []
        if top_level:
            domain = top_level.group(1)
        elif entity_start:
            entity_line = number
        lines.append(line)
    if entity_line is not None:
        yield domain, entity_line, lines


def last_value(pattern: re.Pattern, lines: list[str]) -> str | None:
    """The first group of the last line the pattern matches, or None."""
    values = [found.group(1) for found in map(pattern.match, lines) if found]
    return values[-1] if values else None


def is_component_entity(lines: list[str]) -> bool:
    return last_value(PLATFORM, lines) == COMPONENT_NAME


def restore_mode_problems(relative: Path, text: str) -> list[str]:
    """Each entity of another platform, of the domains in RESTORE_MODES, without the restore mode it must have."""
    return [f"{relative}:{entity_line}: a {domain} without restore_mode: {RESTORE_MODES[domain]}"
            for domain, entity_line, lines in entities(text)
            if domain in RESTORE_MODES and not is_component_entity(lines)
            and last_value(RESTORE_MODE, lines) != RESTORE_MODES[domain]]


def motor_run_category_problems(relative: Path, text: str) -> list[str]:
    """Each switch that sends D100 or D104 without `entity_category: config`."""
    return [f"{relative}:{entity_line}: a motor-run switch without entity_category: config"
            for domain, entity_line, lines in entities(text)
            if domain == "switch" and any(MOTOR_RUN_CODE.search(line) for line in lines)
            and last_value(ENTITY_CATEGORY, lines) != "config"]


def command_problems(relative: Path, text: str, comment: str) -> list[str]:
    """Each line that sends F000 = 1 or D012 other than through its own helper, writes past the stove's checks, or
    names a check of the board.

    A line that starts with `comment` counts for every rule but the last: in YAML, `#` inside a `|-` lambda is C++
    text, such as `#define`.
    """
    problems = []
    for number, line in enumerate(text.splitlines(), start=1):
        if PLAIN_START.search(line):
            problems.append(f"{relative}:{number}: F000 = 1 sent other than through send_start")
        if ALARM_COMMAND.search(line):
            problems.append(f"{relative}:{number}: D012 sent other than through send_clear_alarm")
        if BUS_WRITE.search(line) or STOVE_SEND.search(line):
            problems.append(f"{relative}:{number}: a write to the stove past its checks; only the send_ helpers may")
        if not line.lstrip().startswith(comment) and WRITE_CONTROL.search(line):
            problems.append(f"{relative}:{number}: names a check of the board; only setup_bus and setup_stove may")
    return problems


def setup_call_problems(relative: Path, text: str, called: set[str]) -> list[str]:
    """Each call of setup_bus or setup_stove other than the first one in SETUP_FILE; `called` gathers the calls."""
    problems = []
    for number, line in enumerate(text.splitlines(), start=1):
        for found in SETUP_CALL.finditer(line):
            name = found.group(1)
            if relative != SETUP_FILE or name in called:
                problems.append(f"{relative}:{number}: {name} called other than once in {SETUP_FILE}")
            called.add(name)
    return problems


def example_problems(relative: Path, text: str) -> list[str]:
    found = restore_mode_problems(relative, text)
    found += motor_run_category_problems(relative, text)
    found += command_problems(relative, text, "#")
    found += setup_call_problems(relative, text, set())
    for pattern, key, who in WAYS_IN:
        if pattern.search(text):
            found.append(f"{relative}: {key} lets {who} send commands")
    return found


def code_lines(text: str) -> str:
    """The C++ text without its `//` comment lines."""
    return "\n".join("" if line.lstrip().startswith("//") else line for line in text.splitlines())


def refresh_problems(relative: Path, text: str) -> list[str]:
    """Each class of the file with an update() that is not a RefreshedEntity, but NOT_REFRESHED_CLASSES."""
    problems = []
    starts = list(CLASS_START.finditer(text))
    for index, found in enumerate(starts):
        body_end = starts[index + 1].start() if index + 1 < len(starts) else len(text)
        name, bases = found.group(1), found.group(2)
        if (name not in NOT_REFRESHED_CLASSES and UPDATE_DECLARED.search(text, found.end(), body_end)
                and not REFRESHED_BASE.search(bases)):
            problems.append(f"{relative}: {name} has an update() but is not a RefreshedEntity: "
                            "a refresh would not update it")
    return problems


def component_code_problems(folder: Path) -> list[str]:
    found, called = [], set()
    paths = sorted({path for pattern in CODE_FILES for path in (folder / COMPONENT).glob(pattern)})
    for path in paths:
        relative = path.relative_to(folder)
        text = code_lines(path.read_text(encoding="utf-8-sig"))
        found += command_problems(relative, text, "//")
        found += setup_call_problems(relative, text, called)
        found += [f"{relative}:{number}: restores a state at boot: a reboot of the board could send a command"
                  for number, line in enumerate(text.splitlines(), start=1) if RESTORE_CALL.search(line)]
        found += refresh_problems(relative, text)
    for name in ("setup_bus", "setup_stove"):
        if name not in called:
            found.append(f"{SETUP_FILE}: {name} is not called: the master or the stove never starts")
    switch_class = folder / SWITCH_CLASS_FILE
    switch_text = code_lines(switch_class.read_text(encoding="utf-8-sig")) if switch_class.exists() else ""
    if not (STOVE_START.search(switch_text) and STOVE_POWER_NAME.search(switch_text)):
        found.append(f"{SWITCH_CLASS_FILE}: the stove switch's on is not sent through send_start")
    return found


def module_tables(tree: ast.Module) -> dict[str, object]:
    """Each module-level name assigned a plain literal, with its value."""
    tables = {}
    for node in tree.body:
        if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
            try:
                tables[node.targets[0].id] = ast.literal_eval(node.value)
            except ValueError:
                continue
    return tables


def name_tuples(tree: ast.Module) -> dict[str, set[str]]:
    """Each module-level name set to a tuple of names, with those names."""
    tuples = {}
    for node in tree.body:
        if (isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name)
                and isinstance(node.value, ast.Tuple)):
            tuples[node.targets[0].id] = {item.id for item in node.value.elts if isinstance(item, ast.Name)}
    return tuples


def refused_boot_state_keys(tree: ast.Module) -> set[str]:
    """The BOOT_STATE_KEYS that a raising function of CONFIG_SCHEMA names, itself or through a module tuple."""
    tuples = name_tuples(tree)
    schema_names = config_schema_names(tree)
    refused = set()
    for node in tree.body:
        if isinstance(node, ast.FunctionDef) and node.name in schema_names:
            if any(isinstance(child, ast.Raise) for child in ast.walk(node)):
                for child in ast.walk(node):
                    if isinstance(child, ast.Name):
                        refused |= tuples.get(child.id, {child.id})
    return refused & set(BOOT_STATE_KEYS)


def config_schema_names(tree: ast.Module) -> set[str]:
    """The names CONFIG_SCHEMA's value uses."""
    for node in tree.body:
        if (isinstance(node, ast.Assign) and any(isinstance(target, ast.Name) and target.id == "CONFIG_SCHEMA"
                                                 for target in node.targets)):
            return {child.id for child in ast.walk(node.value) if isinstance(child, ast.Name)}
    return set()


def blocks_inverted(tree: ast.Module) -> bool:
    """True when every call of switch_schema passes block_inverted=True."""
    calls = [node for node in ast.walk(tree) if isinstance(node, ast.Call)
             and getattr(node.func, "attr", getattr(node.func, "id", None)) == "switch_schema"]
    return bool(calls) and all(any(keyword.arg == "block_inverted" and isinstance(keyword.value, ast.Constant)
                                   and keyword.value.value is True for keyword in call.keywords) for call in calls)


def row_codes(row: dict) -> list[str]:
    """The codes a command row reads or sends."""
    return [row.get("code"), *row.get("write_codes", [])]


def python_problems(folder: Path) -> list[str]:
    found = []
    trees = {}
    for file_name in {*COMMAND_TABLES, CLIMATE_FILE}:
        path = folder / COMPONENT / file_name
        if not path.exists():
            sys.exit(f"no {COMPONENT / file_name} found: the check cannot run")
        trees[file_name] = ast.parse(path.read_text(encoding="utf-8-sig"))
    switch_tree = trees[SWITCH_FILE]
    switch_relative = COMPONENT / SWITCH_FILE
    not_refused = [key for key in BOOT_STATE_KEYS if key not in refused_boot_state_keys(switch_tree)]
    if not_refused:
        keys = ", ".join(key.removeprefix("CONF_").lower() for key in not_refused)
        found.append(f"{switch_relative}: not refused on a switch: {keys}")
    if module_tables(switch_tree).get("DEFAULT_RESTORE_MODE") != DEFAULT_RESTORE_MODE:
        found.append(f"{switch_relative}: the default restore mode is not {DEFAULT_RESTORE_MODE}")
    if not blocks_inverted(switch_tree):
        found.append(f"{switch_relative}: inverted is not refused on a switch: pass block_inverted=True")
    for file_name, table_name in COMMAND_TABLES.items():
        relative = COMPONENT / file_name
        table = module_tables(trees[file_name]).get(table_name)
        if not isinstance(table, dict):
            found.append(f"{relative}: no plain {table_name} table")
            continue
        for key, row in table.items():
            codes = row_codes(row)
            if STOVE_POWER_CODE in codes and (file_name, key) != STOVE_POWER_ROW:
                found.append(f"{relative}: {key} sends {STOVE_POWER_CODE}: only the stove switch may, "
                             "through send_start")
            if ALARM_CODE in codes:
                found.append(f"{relative}: {key} sends {ALARM_CODE}: only the clear alarm button may")
            if file_name == SWITCH_FILE and row.get("code") in MOTOR_RUN_CODES and \
                    row.get("entity_category") != "config":
                found.append(f"{relative}: {key} runs a motor without entity_category: config")
            if file_name == SELECT_FILE and row.get("code") == MODE_CODE and row.get("options") != MODE_OPTIONS:
                found.append(f"{relative}: {key} does not list {', '.join(MODE_OPTIONS)} in that order: its index 1 "
                             f"sends {MODE_CODE} = 1")
    climate_text = (folder / COMPONENT / CLIMATE_FILE).read_text(encoding="utf-8-sig")
    climate_code = "\n".join(line for line in climate_text.splitlines() if not line.lstrip().startswith("#"))
    if RESTORE_WORD.search(climate_code):
        found.append(f"{COMPONENT / CLIMATE_FILE}: the thermostat names a restore")
    header_prefix = HEADER_PRESET_PREFIX.search((folder / COMPONENT / CLIMATE_HEADER).read_text(encoding="utf-8-sig"))
    if header_prefix is None or module_tables(trees[CLIMATE_FILE]).get("POWER_PRESET_PREFIX") != header_prefix.group(1):
        found.append(f"{COMPONENT / CLIMATE_FILE}: POWER_PRESET_PREFIX is not the one of {CLIMATE_HEADER}")
    return found


def problems(folder: Path = FOLDER) -> list[str]:
    examples = sorted((folder / EXAMPLES).glob("*.yaml"))
    if not examples:
        sys.exit(f"no example found in {EXAMPLES}/: the check cannot run")
    if not (folder / COMPONENT).is_dir():
        sys.exit(f"no {COMPONENT}/ found: the check cannot run")
    found = []
    for path in examples:
        found += example_problems(path.relative_to(folder), path.read_text(encoding="utf-8-sig"))
    found += component_code_problems(folder)
    found += python_problems(folder)
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print(f"stove safety: {'every rule kept' if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)
