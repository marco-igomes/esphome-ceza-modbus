"""Fails when the component or an example breaks a safety rule the stove's own checks cannot keep.

Run with `python3 check-stove-safety.py`: the examples as written, the component's code and its Python tables.
Run with `python3 check-stove-safety.py --esphome-config <file>...` on the output of `esphome config` for each
example (`make examples` does): the example rules on what ESPHome loads, with its substitutions, aliases, merge
keys and flow forms applied. This read parses the output with PyYAML, which comes with ESPHome, and each rule
reads a whole value.

In the examples (examples/*.yaml but the secrets files), as written and as ESPHome loads them:
  - a switch or climate of another platform than ceza_modbus without `restore_mode: DISABLED` or
    `restore_mode: NO_RESTORE`: a reboot of the board would send a command
  - a lambda that starts the stove (F000 = 1) other than through send_start, or sends D012 other than through
    send_clear_alarm; the code as text or as codes::STOVE_POWER and codes::ALARM
  - a lambda that calls a write of the bus (write_registers, write_register_bits, clear_alarm, run_motor,
    write_chrono_program) or of a UART (write_array, write_byte, write_str), or stove().send: each skips every
    check of the stove
  - a lambda that names the master's write check, read only, transmit, allow_unknown_firmware, a wait or limit
    of the bus or the stove, or a hook of its log, or calls setup_bus or setup_stove: each would undo a check
  - a switch of another platform than ceza_modbus that sends D100 or D104 without `entity_category: config`
  - a top-level key not in EXAMPLE_KEYS, `actions:` (or the older `services:`) under `api:`, or an `ota:` item
    that does not read as `platform: esphome`: a way in that sends commands or installs firmware
  - a stove command, wherever it sits (a trigger, a script, a template entity): a key of an action or a condition
    of a switch, button, number, select, climate or uart; an `id:` on a switch, button, number, select or climate;
    a text that names ceza_modbus:: other than is_connected(), or ESPHome's App object. The check reads no list of
    triggers
  - no `api: encryption: key:`, or an `ota:` item of platform esphome without `encryption:`
  - `esphome: includes:` or `includes_c:`, `esphome: libraries:`, `lib_deps`, `extra_scripts`, `platform` or
    `platform_packages` under `esphome: platformio_options:`, or `esp32: framework: components:`: code from
    outside this repository
  - `!secret` other than on the Wi-Fi ssid and password and the API key: a part kept in a file the check does not
    read
  - `source:` or `platform_version:` under `esp32: framework:` that is not the address ESPHome itself sets: a
    framework or a PlatformIO platform from elsewhere
In the examples as written only:
  - `!include`, the `!include_dir_...` tags and `!env_var`: a part kept in a file the check does not read
  - under `external_components:` anything but this repository's release line
  - spaces before the first key: the rules that read the top-level keys would see none of them
In the examples as ESPHome loads them only:
  - under `external_components:` anything but the one local source `make examples` writes, with
    `components: [ceza_modbus]`
  - an output that is not YAML as `esphome config` prints it: the check stops
In the component's own code (components/ceza_modbus/ceza-modbus.* and <entity type>/stove-*):
  - the same rules for the start, the alarm, the writes and the members, outside `//` comments
  - setup_bus and setup_stove called other than once each, in ceza-modbus.cpp
  - a restore of a state at boot (get_initial_state, restore_state_, make_entity_preference, ESPPreferenceObject)
  - the switch class without its stove start through send_start
  - an entity class with an update() that is not a RefreshedEntity, but the counter sensor
  - a LimitsListener class that does not call register_limits_listener(this): it would never get the stove's limits.
    It finds a class by a one-line header at the start of a line, and the call by its text outside `//` comments. A
    class or a call written another way is not checked: the review must catch it
In the component's Python tables, read as text:
  - switch/__init__.py without its refusal of `restore_mode`, `initial_state` and `restore_state`, with a
    default restore mode other than DISABLED, or without `block_inverted=True` in its switch schema
  - a switch row of D100 or D104 without `entity_category: config`
  - climate/__init__.py that names a restore
  - the F001 select with its options in another order than manual, automatic: its index 1 sends F001 = 1
  - F000 in a command row other than the stove switch, or D012 in any command row
  - an entity folder of the component in neither COMMAND_DOMAINS nor READ_DOMAINS

The rules on lambdas and on the component's code find a call by its text. A call written another way (a space before
`(`, a macro, a variable that holds the code) is not checked.
"""

# Keeps the type hints as text: `str | None` runs on Python 3.9, and a `yaml.Node` hint loads with no PyYAML
from __future__ import annotations

import argparse
import ast
import importlib.util
import re
import sys
from collections.abc import Iterator
from dataclasses import dataclass
from pathlib import Path

# PyYAML comes with ESPHome: only the read of what ESPHome loads needs it
try:
    import yaml
except ImportError:
    yaml = None

FOLDER = Path(__file__).resolve().parent.parent
EXAMPLE_SOURCE_SPEC = importlib.util.spec_from_file_location("example_source", FOLDER / "tests" / "example-source.py")
EXAMPLE_SOURCE = importlib.util.module_from_spec(EXAMPLE_SOURCE_SPEC)
sys.modules[EXAMPLE_SOURCE_SPEC.name] = EXAMPLE_SOURCE
EXAMPLE_SOURCE_SPEC.loader.exec_module(EXAMPLE_SOURCE)
EXAMPLES = Path("examples")
# The files of the examples folder that hold only secrets, not a device
SECRETS_FILES = frozenset({"secrets.yaml", "secrets.example.yaml"})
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
# A write of the bus, called on bus() or on a variable that holds it, or of a UART
BUS_WRITE = re.compile(r"\b(?:write_registers|write_register_bits|clear_alarm|run_motor|write_chrono_program"
                       r"|write_array\w*|write_byte|write_str)\s*\(")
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
# The only top-level keys an example may hold: any other may be a way in with no API key
EXAMPLE_KEYS = frozenset({
    "substitutions", "esphome", "external_components", "esp32", "logger", "api", "ota", "wifi", "time", "uart",
    "ceza_modbus", "sensor", "binary_sensor", "text_sensor", "switch", "number", "select", "button", "climate",
    "light", "script",
})
# A line's key up to its colon, or the whole line when it holds none
EXAMPLE_LINE_KEY = re.compile(r"^(.+?)[ \t]*:(?:\s|$)")
OTA_PLATFORM_NAME = "esphome"
# The keys under `api:` that let a client send commands
API_ACTION_KEYS = ("actions", "services")
# The entity domains of the component whose entities send to the stove
COMMAND_DOMAINS = ("switch", "button", "number", "select", "climate")
# The entity domains of the component whose entities only read
READ_DOMAINS = ("sensor", "binary_sensor", "text_sensor")
# A key of an action or a condition of those entities or of the stove's wire, such as switch.turn_on or uart.write
COMMAND_KEY = re.compile(rf"(?:{'|'.join((*COMMAND_DOMAINS, 'uart'))})\.[\w.]+")
# The same key in a line as written: plain, quoted or inside a flow form
WRITTEN_COMMAND_KEY = re.compile(rf"(?<![\w./-])({COMMAND_KEY.pattern})[\"']?[ \t]*:(?:\s|$)")
# The one name of the component's namespace a lambda of an example may hold
EXAMPLE_HELPER = "is_connected"
# The component's namespace in a text, followed by another name or opened whole
COMPONENT_NAMESPACE = re.compile(rf"\b{COMPONENT_NAME}\s*(?:;|::\s*(?!{EXAMPLE_HELPER}\b))")
NO_STOVE_COMMAND = "an example sends no stove command"
NOT_A_COMMAND_KEY = f"is not a key an example may hold: {NO_STOVE_COMMAND}"
NAMESPACE_NAMED = f"names {COMPONENT_NAME}:: other than {EXAMPLE_HELPER}(): {NO_STOVE_COMMAND}"
ID_ON_AN_ENTITY = "an example names no entity that sends to the stove"
# ESPHome's object that holds every entity of the board, named in a text
APPLICATION_OBJECT = re.compile(r"\bApp\b")
APPLICATION_NAMED = f"names ESPHome's App object: {NO_STOVE_COMMAND}"

# A key, the spaces before its colon, and its value; a key starts with none of the signs of a flow, tag or alias
BLOCK_KEY = re.compile(r"^(?P<key>\"[^\"]*\"|'[^']*'|<<|[^\s\"'{\[!&*#|>][^:#]*?)(?P<space>[ \t]*):"
                       r"(?:[ \t]+(?P<value>.*))?$")
PLAIN_KEY = re.compile(r"\w+")
COMMENT_AFTER = re.compile(r"[ \t]+#.*$")
# A value whose text goes on in the lines below, more indented: `|`, `|-`, `>`, also after a tag such as !lambda
BLOCK_SCALAR = re.compile(r"^(?:!\S+[ \t]+)?[|>][-+0-9]*$")
# Values that hold nothing
EMPTY_VALUES = frozenset({"", "[]", "{}", "''", '""', "null", "~"})
# The mark of a list item in a key path
ITEM = "-"

# The tags that bring a part from another file or the environment
FILE_TAG = re.compile(r"(?<![\w!])!(include_dir_merge_named|include_dir_merge_list|include_dir_named|include_dir_list"
                      r"|include|env_var)\b")
SECRET_TAG = re.compile(r"(?<![\w!])!secret\b")
# The key paths a `!secret` may hold: the API key, also printed as the OTA key, and the Wi-Fi ssid and password
SECRET_PATHS = frozenset({
    ("api", "encryption", "key"), ("ota", ITEM, "encryption", "key"), ("wifi", "ssid"), ("wifi", "password"),
    ("wifi", "networks", ITEM, "ssid"), ("wifi", "networks", ITEM, "password"),
})
INCLUDE_KEYS = ("includes", "includes_c")

EXTERNAL_COMPONENTS_LINE = re.compile(r"^external_components:[ \t]*(?:#.*)?$")
RELEASE_COMPONENTS_LINE = "    components: [ceza_modbus]"
# The keys of esphome: platformio_options: that fetch a library, a script, a platform or a package
PLATFORMIO_FETCH_KEYS = ("lib_deps", "extra_scripts", "platform", "platform_packages")
# Each key path that builds code from outside this repository into the board, with its problem
FETCH_RULES = (
    *((("esphome", key), f"{key}: is not allowed in an example") for key in INCLUDE_KEYS),
    (("esphome", "libraries"), "esphome: libraries: an example fetches no library"),
    *((("esphome", "platformio_options", key),
       f"esphome: platformio_options: {key}: an example fetches nothing through PlatformIO")
      for key in PLATFORMIO_FETCH_KEYS),
    (("esp32", "framework", "components"), "esp32: framework: components: an example fetches no ESP-IDF part"),
)
# The keys of esp32: framework: that fetch the framework or the PlatformIO platform, each with its problem
FRAMEWORK_FETCH_KEYS = {
    "source": "an example uses ESPHome's own ESP-IDF",
    "platform_version": "an example uses ESPHome's own PlatformIO platform",
}
# The name of a release in an address: one part of its path, never `.` or `..`
RELEASE_NAME = r"[0-9A-Za-z][0-9A-Za-z.-]*"
PIOARDUINO_ADDRESS = r"https://github\.com/pioarduino"
# The address ESPHome itself sets for each key of FRAMEWORK_FETCH_KEYS, whichever release it names
ESPHOME_FETCH_ADDRESSES = {
    "source": re.compile(rf"pioarduino/framework-espidf@{PIOARDUINO_ADDRESS}/esp-idf/releases/download/"
                         rf"v{RELEASE_NAME}/esp-idf-v{RELEASE_NAME}\.(?:tar\.xz|zip)"),
    "platform_version": re.compile(rf"{PIOARDUINO_ADDRESS}/platform-espressif32/releases/download/{RELEASE_NAME}"
                                   rf"/platform-espressif32\.zip"
                                   rf"|{PIOARDUINO_ADDRESS}/platform-espressif32\.git#develop"),
}
EXTERNAL_COMPONENTS = "external_components"
NOT_RELEASE = "under external_components:, only this repository's release"

# A key of LOCAL_SOURCE that may hold any value, or be absent
LEFT_OUT = None
# What `esphome config` prints under `external_components:` for an example's copy
LOCAL_SOURCE = [{"source": {"type": "local", "path": LEFT_OUT}, "components": [COMPONENT_NAME], "refresh": LEFT_OUT}]

YAML_TAG = "tag:yaml.org,2002:"
STRING_TAG = YAML_TAG + "str"
NULL_TAG = YAML_TAG + "null"
LOADED_SECRET_TAG = "!secret"
LITERAL_TAG = "!literal"
# The tags `esphome config` prints on a key
LOADED_KEY_TAGS = frozenset({STRING_TAG, NULL_TAG, YAML_TAG + "int", YAML_TAG + "float", YAML_TAG + "bool",
                             YAML_TAG + "timestamp", LOADED_SECRET_TAG})
# The tags it prints on a value, by PyYAML's name of the kind of node
LOADED_TAGS = {
    "scalar": LOADED_KEY_TAGS | {"!lambda", LITERAL_TAG},
    "sequence": frozenset({YAML_TAG + "seq", LITERAL_TAG}),
    "mapping": frozenset({YAML_TAG + "map", LITERAL_TAG}),
}
# PyYAML's style of a text printed as a `|` block: one line of the output per line of the text
BLOCK_STYLE = "|"

# The restore mode each entity domain of another platform must have
RESTORE_MODES = {"switch": "DISABLED", "climate": "NO_RESTORE"}

# The component's C++ files the rules read: the hub and the entity classes, one folder per entity type
CODE_FILES = ("ceza-modbus.*", "*/stove-*")
RESTORE_CALL = re.compile(r"\b(?:get_initial_state\w*|restore_state_|make_entity_preference)\b|\bESPPreferenceObject\b")
CLASS_START = re.compile(r"^(?:class|struct) (\w+)(?:\s+final)?\s*:([^{]*)\{", re.MULTILINE)
# The `};` at the start of a line that closes a class
CLASS_END = re.compile(r"^};", re.MULTILINE)
UPDATE_DECLARED = re.compile(r"\bvoid update\(\) override\b")
REFRESHED_BASE = re.compile(r"\bpublic RefreshedEntity\b")
# The polled class that updates at its interval only
NOT_REFRESHED_CLASSES = {"StoveCounterSensor"}
LIMITS_LISTENER_BASE = re.compile(r"\bLimitsListener\b")
LIMITS_REGISTRATION = re.compile(r"\bregister_limits_listener\(\s*this\s*\)")
LINE_END_COMMENT = re.compile(r"//.*$", re.MULTILINE)
# A member function defined outside its class: the class's name, then the body up to the brace that starts a line
MEMBER_DEFINITION = re.compile(r"^(?=[^\s#/])[^\n]*?\b(\w+)::~?\w+\([^;{]*\{(.*?)^\}", re.MULTILINE | re.DOTALL)
SWITCH_CLASS_FILE = COMPONENT / "switch" / "stove-switch.cpp"
STOVE_START = re.compile(r"\bsend_start\s*\(")
STOVE_POWER_NAME = re.compile(r"\bcodes::STOVE_POWER\b")

NUMBER_FILE = "number/__init__.py"
SELECT_FILE = "select/__init__.py"
SWITCH_FILE = "switch/__init__.py"
CLIMATE_FILE = "climate/__init__.py"
# The Python tables of the component's command entities, by file
COMMAND_TABLES = {NUMBER_FILE: "NUMBERS", SELECT_FILE: "SELECTS", SWITCH_FILE: "SWITCHES"}
STOVE_POWER_CODE = "F000"
ALARM_CODE = "D012"
# The mode's select: its options by the code's values 0 and 1, as the select class sends them
MODE_CODE = "F001"
MODE_OPTIONS = ["manual", "automatic"]
# The one command row that may send F000: the stove switch, whose "on" is a stove start
STOVE_POWER_ROW = (SWITCH_FILE, "stove")
# The keys of ESPHome's switch schema that set a state at boot, by the names the switch file uses
BOOT_STATE_KEYS = ("CONF_RESTORE_MODE", "CONF_INITIAL_STATE", "CONF_RESTORE_STATE")
DEFAULT_RESTORE_MODE = "DISABLED"
RESTORE_WORD = re.compile(r"restore", re.IGNORECASE)


@dataclass
class Entry:
    """One line of block YAML outside a block scalar and a comment."""
    number: int
    # The keys above it, ITEM for a list item
    parents: tuple[str, ...]
    # Its key without quotes; None when the line holds none, such as a flow mapping or a tag alone
    key: str | None
    # True for a word with its colon right after it
    is_plain: bool
    # After the colon; the whole content when the line holds no key
    value: str
    is_item: bool
    # The line after its indent and its `- `, without a comment at its end
    content: str


def unquoted(text: str) -> str:
    """The text without the pair of quotes around it, if it has one."""
    return text[1:-1] if len(text) >= 2 and text[0] == text[-1] and text[0] in "\"'" else text


def block_entries(text: str) -> list[Entry]:
    """Each line of the text read as block YAML, with the path of keys above it by indent. A list item at the
    indent of a key with no value is that key's."""
    entries = []
    # Each open key or list item: its column, its key or ITEM, and whether it is a key with no value
    open_parts: list[tuple[int, str, bool]] = []
    scalar_column = None
    for number, line in enumerate(text.splitlines(), start=1):
        stripped = line.strip()
        indent = len(line) - len(line.lstrip(" "))
        if scalar_column is not None:
            if not stripped or indent > scalar_column:
                continue
            scalar_column = None
        if not stripped or stripped.startswith("#"):
            continue
        content, column, is_item = stripped, indent, False
        if content == ITEM or content.startswith(ITEM + " "):
            is_item = True
            while open_parts and (open_parts[-1][0] > indent or (open_parts[-1][0] == indent
                                                                  and not open_parts[-1][2])):
                open_parts.pop()
            open_parts.append((indent, ITEM, False))
            rest = content[1:].lstrip(" ")
            column = indent + len(content) - len(rest)
            content = rest
        else:
            while open_parts and open_parts[-1][0] >= indent:
                open_parts.pop()
        content = COMMENT_AFTER.sub("", content)
        parents = tuple(part for _, part, _ in open_parts)
        found = BLOCK_KEY.match(content)
        if found is None:
            entries.append(Entry(number, parents, None, False, content, is_item, content))
        else:
            raw_key = found["key"].strip()
            value = (found["value"] or "").strip()
            is_plain = PLAIN_KEY.fullmatch(raw_key) is not None and not found["space"]
            entries.append(Entry(number, parents, unquoted(raw_key), is_plain, value, is_item, content))
            open_parts.append((column, unquoted(raw_key), value == ""))
        if BLOCK_SCALAR.match(entries[-1].value):
            scalar_column = column
    return entries


def holds_something(entries: list[Entry], index: int) -> bool:
    """True when the key of entries[index] holds a value: on its line, other than an empty one, or below it."""
    entry = entries[index]
    if entry.value:
        return entry.value not in EMPTY_VALUES
    key_path = (*entry.parents, entry.key)
    return index + 1 < len(entries) and entries[index + 1].parents[:len(key_path)] == key_path


def at(entries: list[Entry], *key_path: str) -> Iterator[tuple[int, Entry]]:
    """Each entry whose key path is `key_path`, with its index."""
    return ((index, entry) for index, entry in enumerate(entries) if (*entry.parents, entry.key) == key_path)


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


def stove_command_problems(relative: Path, text: str, entries: list[Entry]) -> list[str]:
    """Each key of COMMAND_KEY, each `id:` of an entity of COMMAND_DOMAINS, and each line that names the component's
    namespace other than for EXAMPLE_HELPER, or APPLICATION_OBJECT."""
    found = [f"{relative}:{entry.number}: {key} {NOT_A_COMMAND_KEY}"
             for entry in entries for key in WRITTEN_COMMAND_KEY.findall(entry.content)]
    for entry in entries:
        key_path = [part for part in entry.parents if part != ITEM]
        if entry.key == "id" and key_path and key_path[0] in COMMAND_DOMAINS and len(key_path) <= 2:
            found.append(f"{relative}:{entry.number}: an id on a {key_path[0]}: {ID_ON_AN_ENTITY}")
    found += [f"{relative}:{number}: {NAMESPACE_NAMED}"
              for number, line in enumerate(text.splitlines(), start=1) if COMPONENT_NAMESPACE.search(line)]
    found += [f"{relative}:{number}: {APPLICATION_NAMED}"
              for number, line in enumerate(text.splitlines(), start=1) if APPLICATION_OBJECT.search(line)]
    return found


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
    """Every rule for an example as written."""
    entries = block_entries(text)
    found = restore_mode_problems(relative, text)
    found += motor_run_category_problems(relative, text)
    found += command_problems(relative, text, "#")
    found += setup_call_problems(relative, text, set())
    found += stove_command_problems(relative, text, entries)
    found += example_key_problems(relative, text)
    found += ota_problems(relative, entries)
    found += api_problems(relative, entries)
    found += fetch_problems(relative, entries)
    found += framework_problems(relative, entries)
    found += secret_problems(relative, entries)
    found += file_tag_problems(relative, entries)
    found += external_component_problems(relative, text)
    return found


def loaded_example_problems(path: Path, text: str) -> list[str]:
    """Every rule for an example as `esphome config` prints it, each on whole values."""
    root = loaded_document(path, text)
    found = loaded_restore_mode_problems(path, root)
    found += loaded_motor_run_category_problems(path, root)
    found += loaded_command_problems(path, root)
    found += loaded_setup_call_problems(path, root)
    found += loaded_stove_command_problems(path, root)
    found += loaded_key_problems(path, root)
    found += loaded_ota_problems(path, root)
    found += loaded_api_problems(path, root)
    found += loaded_fetch_problems(path, root)
    found += loaded_framework_problems(path, root)
    found += loaded_secret_problems(path, root)
    found += loaded_local_source_problems(path, root)
    return found


def example_key_problems(relative: Path, text: str) -> list[str]:
    """Spaces before the first key, and each top-level line whose key is not in EXAMPLE_KEYS; blank and comment
    lines are left out."""
    found = []
    is_first_key = True
    for number, line in enumerate(text.splitlines(), start=1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        if is_first_key and line[0].isspace():
            found.append(f"{relative}:{number}: spaces before the first key: a top-level key starts its line")
        is_first_key = False
        if line[0].isspace():
            continue
        line_key = EXAMPLE_LINE_KEY.match(line)
        key = line_key.group(1) if line_key else line
        if key not in EXAMPLE_KEYS:
            found.append(f"{relative}:{number}: {key} is not a key an example may hold")
    return found


def ota_items(entries: list[Entry], index: int) -> list[list[Entry]]:
    """The items of the `ota:` at entries[index], each as its entries; a mapping under it is one item."""
    items: list[list[Entry]] = []
    for entry in entries[index + 1:]:
        if entry.parents[:1] != ("ota",):
            break
        if entry.parents == ("ota", ITEM) and entry.is_item or not items:
            items.append([])
        items[-1].append(entry)
    return items


def ota_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each `ota:` item that does not read as `platform: esphome`, an esphome item without `encryption:`, and an
    `ota:` with no item."""
    found = []
    for index, ota_entry in at(entries, "ota"):
        not_esphome = f"under ota:, only platform: {OTA_PLATFORM_NAME}, not"
        if ota_entry.value not in EMPTY_VALUES:
            found.append(f"{relative}:{ota_entry.number}: {not_esphome} {ota_entry.value}")
            continue
        items = ota_items(entries, index)
        if not items:
            found.append(f"{relative}:{ota_entry.number}: ota: without platform: {OTA_PLATFORM_NAME}")
        for item in items:
            item_parents = item[0].parents
            own = [entry for entry in item if entry.parents == item_parents]
            unread = [entry for entry in own if not entry.is_plain]
            found += [f"{relative}:{entry.number}: {not_esphome} {entry.content}" for entry in unread]
            if unread:
                continue
            platforms = [entry for entry in own if entry.key == "platform"]
            found += [f"{relative}:{entry.number}: {not_esphome} {unquoted(entry.value) or 'none'}"
                      for entry in platforms if unquoted(entry.value) != OTA_PLATFORM_NAME]
            if not platforms:
                found.append(f"{relative}:{item[0].number}: {not_esphome} none")
            elif all(unquoted(entry.value) == OTA_PLATFORM_NAME for entry in platforms) and \
                    not any(entry.key == "encryption" for entry in own):
                found.append(f"{relative}:{item[0].number}: ota: platform {OTA_PLATFORM_NAME} without encryption:")
    return found


def api_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """`actions:` or `services:` under `api:`, and no `api: encryption: key:` with a value."""
    found = []
    if any(entry.parents[:1] == ("api",) and entry.key in API_ACTION_KEYS for entry in entries):
        found.append(f"{relative}: api: actions: lets a client send commands")
    if not any(entry.value not in EMPTY_VALUES for _, entry in at(entries, "api", "encryption", "key")):
        found.append(f"{relative}: api: without encryption: key")
    return found


def fetch_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each key of FETCH_RULES that holds something."""
    return [f"{relative}:{entry.number}: {message}"
            for key_path, message in FETCH_RULES for index, entry in at(entries, *key_path)
            if holds_something(entries, index)]


def file_tag_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each tag that reads another file or the environment."""
    return [f"{relative}:{entry.number}: !{tag} is not allowed in an example"
            for entry in entries for tag in FILE_TAG.findall(entry.content)]


def secret_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each `!secret` outside SECRET_PATHS."""
    return [f"{relative}:{entry.number}: !secret is allowed only on the Wi-Fi ssid and password and the API key"
            for entry in entries if SECRET_TAG.search(entry.content)
            and not (entry.is_plain and (*entry.parents, entry.key) in SECRET_PATHS
                     and SECRET_TAG.match(entry.value))]


def external_component_problems(relative: Path, text: str) -> list[str]:
    """`external_components:` that is not a bare line holding only this repository's release line and its
    `components: [ceza_modbus]`."""
    lines = text.splitlines()
    found = []
    for number, line in enumerate(lines, start=1):
        line_key = EXAMPLE_LINE_KEY.match(line)
        if line[:1].isspace() or not line_key or unquoted(line_key.group(1)) != EXTERNAL_COMPONENTS:
            continue
        if not EXTERNAL_COMPONENTS_LINE.match(line):
            found.append(f"{relative}:{number}: {NOT_RELEASE}")
            continue
        release_count, other_line = 0, None
        for block_line_number, block_line in enumerate(lines[number:], start=number + 1):
            if not block_line.strip() or block_line.lstrip().startswith("#"):
                continue
            if not block_line[0].isspace():
                break
            if EXAMPLE_SOURCE.RELEASE_SOURCE.fullmatch(block_line + "\n"):
                release_count += 1
            elif block_line.rstrip() != RELEASE_COMPONENTS_LINE:
                other_line = block_line_number
                break
        if other_line is not None or release_count != 1:
            found.append(f"{relative}:{other_line or number}: {NOT_RELEASE}")
    return found


def framework_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each key of FRAMEWORK_FETCH_KEYS under `esp32: framework:` that holds another value than ESPHome's own
    address."""
    return [f"{relative}:{entry.number}: esp32: framework: {key}: {message}"
            for key, message in FRAMEWORK_FETCH_KEYS.items() for _, entry in at(entries, "esp32", "framework", key)
            if not ESPHOME_FETCH_ADDRESSES[key].fullmatch(unquoted(entry.value))]


def line_of(node: yaml.Node) -> int:
    return node.start_mark.line + 1


def is_text(node: yaml.Node, text: str | None = None) -> bool:
    """True for a plain string, not a tag, a list or a mapping; with `text`, only for that string."""
    return isinstance(node, yaml.ScalarNode) and node.tag == STRING_TAG and (text is None or node.value == text)


def holds_a_value(node: yaml.Node) -> bool:
    """False for null, an empty string, an empty list and an empty mapping."""
    if isinstance(node, yaml.ScalarNode):
        return not (node.tag == NULL_TAG or is_text(node, ""))
    return bool(node.value)


def found_at(node: yaml.Node, *key_path: str) -> list[tuple[yaml.Node | None, yaml.Node]]:
    """Each key and its value at `key_path` under `node`."""
    found = [(None, node)]
    for part in key_path:
        found = [(key, value) for _, parent in found if isinstance(parent, yaml.MappingNode)
                 for key, value in parent.value if is_text(key, part)]
    return found


def items_of(node: yaml.Node) -> list[yaml.Node]:
    """The items of a list; a value that is no list is its one item, when it holds a value."""
    if isinstance(node, yaml.SequenceNode):
        return node.value
    return [node] if holds_a_value(node) else []


def scalars(node: yaml.Node, key_path: tuple = ()) -> Iterator[tuple[yaml.ScalarNode, tuple | None]]:
    """Each scalar under `node`, whatever its tag, with its key path; a key comes with None."""
    if isinstance(node, yaml.ScalarNode):
        yield node, key_path
    elif isinstance(node, yaml.SequenceNode):
        for item in node.value:
            yield from scalars(item, (*key_path, ITEM))
    else:
        for key, value in node.value:
            yield key, None
            yield from scalars(value, (*key_path, key.value))


def mapping_keys(node: yaml.Node) -> Iterator[yaml.Node]:
    """Each key of each mapping under `node`."""
    if isinstance(node, yaml.SequenceNode):
        for item in node.value:
            yield from mapping_keys(item)
    elif isinstance(node, yaml.MappingNode):
        for key, value in node.value:
            yield key
            yield from mapping_keys(value)


def text_matches(node: yaml.ScalarNode, pattern: re.Pattern) -> list[tuple[int, re.Match]]:
    """Each match of the pattern in the whole text, with its line: in a `|` block the match's own line, else the
    line the text starts on."""
    is_block = node.style == BLOCK_STYLE
    return [(line_of(node) + (1 + node.value.count("\n", 0, found.start()) if is_block else 0), found)
            for found in pattern.finditer(node.value)]


def unprinted_line(node: yaml.Node, open_nodes: tuple = ()) -> int | None:
    """The line of the first part under `node` that `esphome config` does not print: a tag outside LOADED_TAGS, a
    key that is a list, a mapping or of a tag outside LOADED_KEY_TAGS, a key twice in one mapping, or a value
    inside itself."""
    if node.tag not in LOADED_TAGS[node.id] or any(node is open_node for open_node in open_nodes):
        return line_of(node)
    if isinstance(node, yaml.ScalarNode):
        return None
    parts = node.value
    if isinstance(node, yaml.MappingNode):
        keys = set()
        for key, _ in node.value:
            is_printed = isinstance(key, yaml.ScalarNode) and key.tag in LOADED_KEY_TAGS
            if not is_printed or (key.tag, key.value) in keys:
                return line_of(key)
            keys.add((key.tag, key.value))
        parts = [part for pair in node.value for part in pair]
    lines = (unprinted_line(part, (*open_nodes, node)) for part in parts)
    return next((line for line in lines if line is not None), None)


def loaded_document(path: Path, text: str) -> yaml.MappingNode:
    """The output of `esphome config` as PyYAML's nodes, each value whole. Stops without PyYAML, and on a text that
    is not one mapping of the forms `esphome config` prints."""
    if yaml is None:
        sys.exit("PyYAML is missing: run the check with the Python that has ESPHome (make examples PYTHON=<python>): "
                 "the check cannot run")
    not_printed = "not YAML as esphome config prints it: the check cannot run"
    try:
        root = yaml.compose(text, Loader=yaml.SafeLoader)
    except yaml.reader.ReaderError as error:
        # A character YAML refuses has no mark, only its place in the text
        character_line = text.count("\n", 0, error.position) + 1
        sys.exit(f"{path}:{character_line}: {not_printed}")
    except yaml.YAMLError as error:
        mark = getattr(error, "problem_mark", None)
        sys.exit(f"{path}:{mark.line + 1 if mark else 1}: {not_printed}")
    line = unprinted_line(root) if isinstance(root, yaml.MappingNode) else 1
    if line is not None:
        sys.exit(f"{path}:{line}: {not_printed}")
    return root


def loaded_restore_mode_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each entity of another platform, of the domains in RESTORE_MODES, without the restore mode it must have."""
    return [f"{path}:{line_of(entity)}: a {domain} without restore_mode: {mode}"
            for domain, mode in RESTORE_MODES.items()
            for _, entities in found_at(root, domain) for entity in items_of(entities)
            if not any(is_text(value, COMPONENT_NAME) for _, value in found_at(entity, "platform"))
            and not any(is_text(value, mode) for _, value in found_at(entity, "restore_mode"))]


def loaded_motor_run_category_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each switch that sends D100 or D104 without `entity_category: config`."""
    return [f"{path}:{line_of(entity)}: a motor-run switch without entity_category: config"
            for _, entities in found_at(root, "switch") for entity in items_of(entities)
            if any(MOTOR_RUN_CODE.search(scalar.value) for scalar, _ in scalars(entity))
            and not any(is_text(value, "config") for _, value in found_at(entity, "entity_category"))]


def loaded_command_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each line of a text that sends F000 = 1 or D012 other than through its own helper, writes past the stove's
    checks, or names a check of the board. No line is left out: the output holds no YAML comment."""
    rules = (
        ((PLAIN_START,), "F000 = 1 sent other than through send_start"),
        ((ALARM_COMMAND,), "D012 sent other than through send_clear_alarm"),
        ((BUS_WRITE, STOVE_SEND), "a write to the stove past its checks; only the send_ helpers may"),
        ((WRITE_CONTROL,), "names a check of the board; only setup_bus and setup_stove may"),
    )
    found = {(line, order, message) for scalar, _ in scalars(root) for order, (patterns, message) in enumerate(rules)
             for pattern in patterns for line, _ in text_matches(scalar, pattern)}
    return [f"{path}:{line}: {message}" for line, _, message in sorted(found)]


def entity_id_keys(entity: yaml.Node) -> list[tuple[yaml.Node | None, yaml.Node]]:
    """The `id` key of an entity and of each mapping one key under it, each with its value."""
    own = found_at(entity, "id")
    if not isinstance(entity, yaml.MappingNode):
        return own
    return own + [pair for _, value in entity.value for pair in found_at(value, "id")]


def loaded_stove_command_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each key of COMMAND_KEY, each `id` of an entity of COMMAND_DOMAINS, and each line of a text that names the
    component's namespace other than for EXAMPLE_HELPER, or APPLICATION_OBJECT."""
    found = {(line_of(key), 0, f"{key.value} {NOT_A_COMMAND_KEY}")
             for key in mapping_keys(root) if is_text(key) and COMMAND_KEY.fullmatch(key.value)}
    found |= {(line_of(key), 1, f"an id on a {domain}: {ID_ON_AN_ENTITY}")
              for domain in COMMAND_DOMAINS for _, entities in found_at(root, domain)
              for entity in items_of(entities) for key, _ in entity_id_keys(entity)}
    found |= {(line, 2, NAMESPACE_NAMED) for scalar, _ in scalars(root)
              for line, _ in text_matches(scalar, COMPONENT_NAMESPACE)}
    found |= {(line, 3, APPLICATION_NAMED) for scalar, _ in scalars(root)
              for line, _ in text_matches(scalar, APPLICATION_OBJECT)}
    return [f"{path}:{line}: {message}" for line, _, message in sorted(found)]


def loaded_setup_call_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each line that calls setup_bus or setup_stove, once for each name."""
    found = {(line, call.group(1)) for scalar, _ in scalars(root) for line, call in text_matches(scalar, SETUP_CALL)}
    return [f"{path}:{line}: {name} called other than once in {SETUP_FILE}" for line, name in sorted(found)]


def loaded_key_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each top-level key that is not in EXAMPLE_KEYS."""
    return [f"{path}:{line_of(key)}: {key.value} is not a key an example may hold"
            for key, _ in root.value if not (is_text(key) and key.value in EXAMPLE_KEYS)]


def platform_name(node: yaml.Node) -> str:
    """The text of a scalar that holds a value, else `none`: what a problem of `ota:` names."""
    return node.value if isinstance(node, yaml.ScalarNode) and holds_a_value(node) else "none"


def loaded_ota_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each `ota:` item that is not `platform: esphome`, an esphome item without `encryption:`, and an `ota:` with
    no item."""
    found = []
    not_esphome = f"under ota:, only platform: {OTA_PLATFORM_NAME}, not"
    for ota_key, ota in found_at(root, "ota"):
        items = items_of(ota)
        if not items:
            found.append(f"{path}:{line_of(ota_key)}: ota: without platform: {OTA_PLATFORM_NAME}")
        for item in items:
            platforms = found_at(item, "platform")
            if not platforms:
                found.append(f"{path}:{line_of(item)}: {not_esphome} {platform_name(item)}")
            for key, value in platforms:
                if not is_text(value, OTA_PLATFORM_NAME):
                    found.append(f"{path}:{line_of(key)}: {not_esphome} {platform_name(value)}")
                elif not found_at(item, "encryption"):
                    found.append(f"{path}:{line_of(item)}: ota: platform {OTA_PLATFORM_NAME} without encryption:")
    return found


def loaded_api_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """`actions:` or `services:` under `api:`, and no `api: encryption: key:` with a value."""
    found = []
    api_keys = [key for _, api in found_at(root, "api") for key in mapping_keys(api)]
    if any(is_text(key) and key.value in API_ACTION_KEYS for key in api_keys):
        found.append(f"{path}: api: actions: lets a client send commands")
    if not any(holds_a_value(value) for _, value in found_at(root, "api", "encryption", "key")):
        found.append(f"{path}: api: without encryption: key")
    return found


def loaded_fetch_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each key of FETCH_RULES that holds a value."""
    return [f"{path}:{line_of(key)}: {message}"
            for key_path, message in FETCH_RULES for key, value in found_at(root, *key_path) if holds_a_value(value)]


def loaded_framework_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each key of FRAMEWORK_FETCH_KEYS under `esp32: framework:` whose whole value is not ESPHome's own address."""
    return [f"{path}:{line_of(key)}: esp32: framework: {name}: {message}"
            for name, message in FRAMEWORK_FETCH_KEYS.items()
            for key, value in found_at(root, "esp32", "framework", name)
            if not (is_text(value) and ESPHOME_FETCH_ADDRESSES[name].fullmatch(value.value))]


def loaded_secret_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each `!secret` that is not the value at a path of SECRET_PATHS."""
    return [f"{path}:{line_of(scalar)}: !secret is allowed only on the Wi-Fi ssid and password and the API key"
            for scalar, key_path in scalars(root) if scalar.tag == LOADED_SECRET_TAG and key_path not in SECRET_PATHS]


def other_part(node: yaml.Node, expected: str | list | dict) -> yaml.Node | None:
    """The first part of `node` that `expected` does not hold, or None: a string for a string, a list item by item,
    a dict key by key; a key set to LEFT_OUT may hold any value, or be absent."""
    if isinstance(expected, str):
        return None if is_text(node, expected) else node
    if isinstance(expected, list):
        if not isinstance(node, yaml.SequenceNode) or len(node.value) < len(expected):
            return node
        others = (item if index >= len(expected) else other_part(item, expected[index])
                  for index, item in enumerate(node.value))
        return next((other for other in others if other is not None), None)
    if not isinstance(node, yaml.MappingNode):
        return node
    for key, value in node.value:
        if not is_text(key) or key.value not in expected:
            return key
        other = None if expected[key.value] is LEFT_OUT else other_part(value, expected[key.value])
        if other is not None:
            return other
    held = {key.value for key, _ in node.value}
    return node if any(name not in held for name, value in expected.items() if value is not LEFT_OUT) else None


def loaded_local_source_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """`external_components:` that holds anything but LOCAL_SOURCE."""
    others = [other_part(value, LOCAL_SOURCE) for _, value in found_at(root, EXTERNAL_COMPONENTS)
              if holds_a_value(value)]
    return [f"{path}:{line_of(other)}: {NOT_RELEASE}" for other in others if other is not None]


def code_lines(text: str) -> str:
    """The C++ text without its `//` comment lines."""
    return "\n".join("" if line.lstrip().startswith("//") else line for line in text.splitlines())


def classes(text: str) -> Iterator[tuple[str, str, str]]:
    """Each class of the C++ text that has a base: its name, its bases, and its text up to its own `};` at the start
    of a line, or up to the next such class."""
    starts = list(CLASS_START.finditer(text))
    for index, found in enumerate(starts):
        next_start = starts[index + 1].start() if index + 1 < len(starts) else len(text)
        own_end = CLASS_END.search(text, found.end(), next_start)
        yield found.group(1), found.group(2), text[found.end():own_end.start() if own_end else next_start]


def refresh_problems(relative: Path, text: str) -> list[str]:
    """Each class of the file with an update() that is not a RefreshedEntity, but NOT_REFRESHED_CLASSES."""
    return [f"{relative}: {name} has an update() but is not a RefreshedEntity: a refresh would not update it"
            for name, bases, body in classes(text)
            if name not in NOT_REFRESHED_CLASSES and UPDATE_DECLARED.search(body) and not REFRESHED_BASE.search(bases)]


def limits_listener_problems(texts: dict[Path, str]) -> list[str]:
    """Each LimitsListener class whose own text and member functions never call register_limits_listener(this)."""
    member_bodies: dict[str, list[str]] = {}
    for text in texts.values():
        for found in MEMBER_DEFINITION.finditer(text):
            member_bodies.setdefault(found.group(1), []).append(found.group(2))
    return [f"{relative}: {name} is a LimitsListener that does not call register_limits_listener(this): it would "
            "never get the stove's limits"
            for relative, text in texts.items() for name, bases, body in classes(text)
            if LIMITS_LISTENER_BASE.search(bases)
            and not any(LIMITS_REGISTRATION.search(LINE_END_COMMENT.sub("", part))
                        for part in (body, *member_bodies.get(name, [])))]


def component_code_problems(folder: Path) -> list[str]:
    found, called, texts = [], set(), {}
    paths = sorted({path for pattern in CODE_FILES for path in (folder / COMPONENT).glob(pattern)})
    for path in paths:
        relative = path.relative_to(folder)
        text = texts[relative] = code_lines(path.read_text(encoding="utf-8-sig"))
        found += command_problems(relative, text, "//")
        found += setup_call_problems(relative, text, called)
        found += [f"{relative}:{number}: restores a state at boot: a reboot of the board could send a command"
                  for number, line in enumerate(text.splitlines(), start=1) if RESTORE_CALL.search(line)]
        found += refresh_problems(relative, text)
    found += limits_listener_problems(texts)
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
    for path in sorted((folder / COMPONENT).iterdir()):
        if (path / "__init__.py").is_file() and path.name not in (*COMMAND_DOMAINS, *READ_DOMAINS):
            found.append(f"{COMPONENT / path.name}: an entity folder in neither COMMAND_DOMAINS nor READ_DOMAINS")
    return found


def problems(folder: Path = FOLDER) -> list[str]:
    examples = sorted(path for path in (folder / EXAMPLES).glob("*.yaml") if path.name not in SECRETS_FILES)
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


def esphome_config_problems(paths: list[Path]) -> list[str]:
    """The rules of loaded_example_problems on each output of `esphome config`."""
    found = []
    for path in paths:
        text = path.read_text(encoding="utf-8-sig") if path.is_file() else ""
        if not text.strip():
            sys.exit(f"{path} is missing or empty: the check cannot run")
        found += loaded_example_problems(path, text)
    return found


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--esphome-config", nargs="+", type=Path, metavar="FILE",
                        help="outputs of esphome config, one per example")
    configs = parser.parse_args().esphome_config
    found = esphome_config_problems(configs) if configs else problems()
    for problem in found:
        print(problem)
    print(f"stove safety: {'every rule kept' if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)
