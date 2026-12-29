"""Fails when the component or an example breaks a safety rule the stove's own checks cannot keep.

Run with `python3 check-stove-safety.py`: the examples as written, the component's code and its Python tables.
Run with `python3 check-stove-safety.py --esphome-config <file>...` on the output of `esphome config` for each
example (`make examples` does): the example rules on what ESPHome loads, with its substitutions, aliases, merge
keys and flow forms applied. This read parses the output with PyYAML, which comes with ESPHome, and each rule
reads a whole value.
The read as written is a first, quick one: it finds a key by its line, so it can miss a key in another form or refuse
a valid one, and the read of what ESPHome loads decides.

In the examples (examples/*.yaml but the secrets files), as written and as ESPHome loads them:
  - a top-level key not in EXAMPLE_KEYS, or `actions:` (or the older `services:`) under `api:`: a way in that
    sends commands or installs firmware
  - under a key of EXAMPLE_PLATFORMS, an item that does not read as the key's one platform, or no item; a
    `platform:` under any other top-level key. `ota:` is one of the keys: another platform of it installs
    firmware with no API key
  - a key with a dot, below the top-level keys, that is not in EXAMPLE_ACTION_KEYS: ESPHome names each action and
    condition of a component so. A log tag with a dot fails too
  - a lambda whose whole text is not in EXAMPLE_LAMBDAS: the check does not read what a lambda does
  - a script with `parameters:`: ESPHome compiles the value given to one as C++
  - no `api: encryption: key:`, or an `ota:` item of platform esphome without `encryption:`
  - `esphome: includes:` or `includes_c:`, `libraries:`, `platformio_options:`, `build_flags:` or
    `environment_variables:`, or `esp32: framework: components:`: code from outside this repository, or a change
    to how the code is built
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
In the component's own code (components/ceza_modbus/ceza-modbus.* and <entity type>/stove-*), outside `//` comments:
  - a start of the stove (F000 = 1) other than through send_start, or D012 sent other than through
    send_clear_alarm; the code as text or as codes::STOVE_POWER and codes::ALARM
  - a call of a write of the bus (write_registers, write_register_bits, clear_alarm, run_motor,
    write_chrono_program) or of a UART (write_array..., write_byte, write_str), or of stove().send: each skips every
    check of the stove
  - the master's write check, read only, transmit, allow_unknown_firmware, allow_stove_to_stay_on_during_alarm, a wait
    or limit of the bus or the stove, or a hook of its log, by name: each would undo a check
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

The rules on the component's code find a call by its text. A call written another way (a space before `(`, a macro,
a variable that holds the code) is not checked.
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
EXAMPLE_SOURCE_SPEC = importlib.util.spec_from_file_location("example_source", FOLDER / "script" / "example-source.py")
EXAMPLE_SOURCE = importlib.util.module_from_spec(EXAMPLE_SOURCE_SPEC)
sys.modules[EXAMPLE_SOURCE_SPEC.name] = EXAMPLE_SOURCE
EXAMPLE_SOURCE_SPEC.loader.exec_module(EXAMPLE_SOURCE)
EXAMPLES = Path("examples")
# The files of the examples folder that hold only secrets, not a device
SECRETS_FILES = frozenset({"secrets.yaml", "secrets.example.yaml"})
COMPONENT = Path("components") / "ceza_modbus"
COMPONENT_NAME = "ceza_modbus"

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
    "input_block_max_age_ms", "connection_timeout_ms", "answer_gap_ms", "command_max_age_ms", "max_waiting_writes",
    "board_info_interval_ms", "allow_unknown_firmware", "allow_stove_to_stay_on_during_alarm",
    "confirmation_timeout_ms", "start_rate_limit_ms",
    "motor_run_after_stove_start_ms", "start_after_motor_run_start_ms", "start_after_answering_start_ms",
    "start_state_max_age_ms", "feeder_off_before_motor_run_end_ms", "on_command_taken", "on_command_result",
    "on_exchange", "on_clock_result", "on_stove_clock_read",
)
# One of those members, named in the component's code
WRITE_CONTROL = re.compile(rf"(?:\.|->)(?:{'|'.join(BOARD_CHECK_MEMBERS)})\b")
SETUP_CALL = re.compile(r"\b(setup_bus|setup_stove)\s*\(")
# The one file that may call each setup function, once
SETUP_FILE = COMPONENT / "ceza-modbus.cpp"
# The two motor-run codes
MOTOR_RUN_CODES = ("D100", "D104")
# The only top-level keys an example may hold. Before adding one, check that it opens no way in without the API key
EXAMPLE_KEYS = frozenset({
    "substitutions", "esphome", "external_components", "esp32", "logger", "api", "ota", "wifi", "time", "uart",
    "ceza_modbus", "sensor", "binary_sensor", "text_sensor", "switch", "number", "select", "button", "climate",
    "light", "script",
})
# A line's key up to its colon, or the whole line when it holds none
EXAMPLE_LINE_KEY = re.compile(r"^(.+?)[ \t]*:(?:\s|$)")
OTA_PLATFORM_NAME = "esphome"
# The one platform an example may hold under each top-level key that lists platforms. Before adding one, check that it
# opens no way in without the API key, takes no UART and no entity id, and restores no state at boot
EXAMPLE_PLATFORMS = {
    "sensor": COMPONENT_NAME, "binary_sensor": COMPONENT_NAME, "text_sensor": COMPONENT_NAME,
    "switch": COMPONENT_NAME, "number": COMPONENT_NAME, "select": COMPONENT_NAME, "button": COMPONENT_NAME,
    "climate": COMPONENT_NAME, "light": "esp32_rmt_led_strip", "time": "sntp", "ota": OTA_PLATFORM_NAME,
}
# The keys with a dot an example may hold: ESPHome names each action and condition of a component so. Before adding
# one, check that it cannot act on a stove entity, and takes no value ESPHome compiles as C++
EXAMPLE_ACTION_KEYS = frozenset({
    "script.execute", "script.wait", "script.stop", "script.is_running", "light.turn_on", "light.turn_off",
    "wifi.connected",
})
# The lambdas an example may hold, each as its whole text. Before adding one, read it whole: the check does not read
# what it does
EXAMPLE_LAMBDAS = frozenset({
    "return ceza_modbus::is_connected();",
    """\
const bool is_wifi_connected = wifi::global_wifi_component->is_connected();
const bool is_showing_wifi_connected = id(device_script_show_wifi_connected).is_running();
const bool is_stove_connected = ceza_modbus::is_connected();
if (!is_wifi_connected) {
  id(device_status_led).turn_on().set_effect("Blink blue").perform();
} else if (!is_showing_wifi_connected) {
  if (!is_stove_connected) {
    id(device_status_led).turn_on().set_effect("Blink yellow").perform();
  } else {
    id(device_status_led).turn_on().set_effect("none").perform();
    id(device_script_show_when_connected).execute();
  }
}""",
})
NOT_AN_EXAMPLE_KEY = "is not a key an example may hold"
NOT_AN_EXAMPLE_LAMBDA = "not a lambda an example may hold: its text is not in EXAMPLE_LAMBDAS"
NO_SCRIPT_PARAMETER = "script: parameters: an example's script takes no parameter"
# The problems of a platform: `key` is the top-level key, `name` the one platform an example may hold under it
ONLY_PLATFORM = "under {key}:, only platform: {name}, not"
WITHOUT_PLATFORM = "{key}: without platform: {name}"
HOLDS_NO_PLATFORM = "under {key}:, an example holds no platform"
# The keys under `api:` that let a client send commands
API_ACTION_KEYS = ("actions", "services")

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
# A key inside a flow form as written, plain or quoted
WRITTEN_FLOW_KEY = re.compile(r"[{,\[][ \t]*[\"']?([^\s\"'{}\[\],:]+)[\"']?[ \t]*:")
LAMBDA_KEY = "lambda"
LAMBDA_TAG = "!lambda"
# The key `lambda` or the tag !lambda, anywhere in a line as written
WRITTEN_LAMBDA = re.compile(r"(?<![\w!.-])(?:!lambda\b|[\"']?lambda[\"']?[ \t]*:)")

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
# Each key path that builds code from outside this repository into the board, or changes how the code is built, with
# its problem
FETCH_RULES = (
    *((("esphome", key), f"{key}: is not allowed in an example") for key in INCLUDE_KEYS),
    (("esphome", "libraries"), "esphome: libraries: an example fetches no library"),
    (("esphome", "platformio_options"), "esphome: platformio_options: an example sets no PlatformIO option"),
    (("esphome", "build_flags"), "esphome: build_flags: an example sets no compiler flag"),
    (("esphome", "environment_variables"),
     "esphome: environment_variables: an example sets no variable of the build"),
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
    "scalar": LOADED_KEY_TAGS | {LAMBDA_TAG, LITERAL_TAG},
    "sequence": frozenset({YAML_TAG + "seq", LITERAL_TAG}),
    "mapping": frozenset({YAML_TAG + "map", LITERAL_TAG}),
}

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
    # The column the content starts at
    column: int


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
            entries.append(Entry(number, parents, None, False, content, is_item, content, column))
        else:
            raw_key = found["key"].strip()
            value = (found["value"] or "").strip()
            is_plain = PLAIN_KEY.fullmatch(raw_key) is not None and not found["space"]
            entries.append(Entry(number, parents, unquoted(raw_key), is_plain, value, is_item, content, column))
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


def command_problems(relative: Path, text: str) -> list[str]:
    """Each line that sends F000 = 1 or D012 other than through its own helper, writes past the stove's checks, or
    names a check of the board."""
    problems = []
    for number, line in enumerate(text.splitlines(), start=1):
        if PLAIN_START.search(line):
            problems.append(f"{relative}:{number}: F000 = 1 sent other than through send_start")
        if ALARM_COMMAND.search(line):
            problems.append(f"{relative}:{number}: D012 sent other than through send_clear_alarm")
        if BUS_WRITE.search(line) or STOVE_SEND.search(line):
            problems.append(f"{relative}:{number}: a write to the stove past its checks; only the send_ helpers may")
        if WRITE_CONTROL.search(line):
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
    """Every rule for an example as written."""
    entries = block_entries(text)
    found = example_key_problems(relative, text)
    found += platform_problems(relative, entries)
    found += action_key_problems(relative, entries)
    found += lambda_problems(relative, text, entries)
    found += script_parameter_problems(relative, entries)
    found += ota_problems(relative, entries)
    found += api_problems(relative, entries)
    found += fetch_problems(relative, entries)
    found += framework_problems(relative, entries)
    found += secret_path_problems(relative, entries)
    found += file_tag_problems(relative, entries)
    found += external_component_problems(relative, text)
    return found


def loaded_example_problems(path: Path, text: str) -> list[str]:
    """Every rule for an example as `esphome config` prints it, each on whole values."""
    root = loaded_document(path, text)
    found = loaded_key_problems(path, root)
    found += loaded_platform_problems(path, root)
    found += loaded_action_key_problems(path, root)
    found += loaded_lambda_problems(path, root)
    found += loaded_script_parameter_problems(path, root)
    found += loaded_ota_problems(path, root)
    found += loaded_api_problems(path, root)
    found += loaded_fetch_problems(path, root)
    found += loaded_framework_problems(path, root)
    found += loaded_secret_path_problems(path, root)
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
            found.append(f"{relative}:{number}: {key} {NOT_AN_EXAMPLE_KEY}")
    return found


def platform_items(entries: list[Entry], index: int, key: str) -> list[list[Entry]]:
    """The own entries of each item of the top-level `key` at entries[index]; a mapping under it is one item."""
    items: list[list[Entry]] = []
    for entry in entries[index + 1:]:
        if entry.parents[:1] != (key,):
            break
        if entry.parents == (key, ITEM) and entry.is_item or not items:
            items.append([])
        if not items[-1] or entry.parents == items[-1][0].parents:
            items[-1].append(entry)
    return items


def platform_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each item of a key of EXAMPLE_PLATFORMS that does not read as the key's platform, such a key with no item, and
    a `platform` under any other top-level key."""
    found = []
    for key, name in EXAMPLE_PLATFORMS.items():
        only_platform = ONLY_PLATFORM.format(key=key, name=name)
        for index, key_entry in at(entries, key):
            if key_entry.value not in EMPTY_VALUES:
                found.append(f"{relative}:{key_entry.number}: {only_platform} {key_entry.value}")
                continue
            items = platform_items(entries, index, key)
            if not items:
                found.append(f"{relative}:{key_entry.number}: {WITHOUT_PLATFORM.format(key=key, name=name)}")
            for item in items:
                unread = [entry for entry in item if not entry.is_plain]
                found += [f"{relative}:{entry.number}: {only_platform} {entry.content}" for entry in unread]
                if unread:
                    continue
                platforms = [entry for entry in item if entry.key == "platform"]
                found += [f"{relative}:{entry.number}: {only_platform} {unquoted(entry.value) or 'none'}"
                          for entry in platforms if unquoted(entry.value) != name]
                if not platforms:
                    found.append(f"{relative}:{item[0].number}: {only_platform} none")
    found += [f"{relative}:{entry.number}: {HOLDS_NO_PLATFORM.format(key=entry.parents[0])}"
              for entry in entries if entry.key == "platform" and entry.parents
              and entry.parents[0] not in EXAMPLE_PLATFORMS and entry.parents[1:] in ((), (ITEM,))]
    return found


def written_keys(entry: Entry) -> list[str]:
    """The keys of a line as written, but a top-level key: the line's own key and each key of a flow form."""
    own = [entry.key] if entry.key is not None and entry.parents else []
    return own + WRITTEN_FLOW_KEY.findall(entry.value)


def action_key_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each key with a dot, below the top-level keys, that is not in EXAMPLE_ACTION_KEYS."""
    return [f"{relative}:{entry.number}: {key} {NOT_AN_EXAMPLE_KEY}"
            for entry in entries for key in written_keys(entry) if "." in key and key not in EXAMPLE_ACTION_KEYS]


def lines_under(lines: list[str], number: int, column: int) -> list[str]:
    """The lines below line `number` up to the first one that is not blank and starts at `column` or left of it."""
    under = []
    for line in lines[number:]:
        if line.strip() and len(line) - len(line.lstrip(" ")) <= column:
            break
        under.append(line)
    while under and not under[-1].strip():
        under.pop()
    return under


def block_text(under: list[str]) -> str:
    """The text of a `|` block: its lines without the indent of the first one."""
    first = next((line for line in under if line.strip()), "")
    indent = len(first) - len(first.lstrip(" "))
    return "\n".join(line[indent:] if not line[:indent].strip() else line.lstrip() for line in under)


def lambda_problems(relative: Path, text: str, entries: list[Entry]) -> list[str]:
    """Each lambda whose whole text is not in EXAMPLE_LAMBDAS: the value of a key `lambda` or after the tag !lambda,
    as a `|` block or on its line. A lambda in a flow form, or one that goes on below its line, fails."""
    lines = text.splitlines()
    found = []
    for entry in entries:
        value = entry.value
        is_tagged = value == LAMBDA_TAG or value.startswith(LAMBDA_TAG + " ")
        if entry.key != LAMBDA_KEY and not is_tagged:
            if WRITTEN_LAMBDA.search(entry.content):
                found.append(f"{relative}:{entry.number}: {NOT_AN_EXAMPLE_LAMBDA}")
            continue
        if is_tagged:
            value = value[len(LAMBDA_TAG):].strip()
        under = lines_under(lines, entry.number, entry.column)
        if BLOCK_SCALAR.match(value):
            lambda_text = block_text(under)
        else:
            lambda_text = None if under else unquoted(value)
        if lambda_text is None or lambda_text.strip() not in EXAMPLE_LAMBDAS:
            found.append(f"{relative}:{entry.number}: {NOT_AN_EXAMPLE_LAMBDA}")
    return found


def script_parameter_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each `parameters:` of a script that holds something."""
    return [f"{relative}:{entry.number}: {NO_SCRIPT_PARAMETER}"
            for key_path in (("script", ITEM, "parameters"), ("script", "parameters"))
            for index, entry in at(entries, *key_path) if holds_something(entries, index)]


def ota_problems(relative: Path, entries: list[Entry]) -> list[str]:
    """Each `ota:` item that reads as `platform: esphome`, without `encryption:`."""
    found = []
    for index, _ in at(entries, "ota"):
        for item in platform_items(entries, index, "ota"):
            platforms = {unquoted(entry.value) for entry in item if entry.key == "platform"}
            is_esphome = all(entry.is_plain for entry in item) and platforms == {OTA_PLATFORM_NAME}
            if is_esphome and not any(entry.key == "encryption" for entry in item):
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


def secret_path_problems(relative: Path, entries: list[Entry]) -> list[str]:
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


def loaded_key_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each top-level key that is not in EXAMPLE_KEYS."""
    return [f"{path}:{line_of(key)}: {key.value} {NOT_AN_EXAMPLE_KEY}"
            for key, _ in root.value if not (is_text(key) and key.value in EXAMPLE_KEYS)]


def platform_name(node: yaml.Node) -> str:
    """The text of a scalar that holds a value, else `none`: what a problem of a platform names."""
    return node.value if isinstance(node, yaml.ScalarNode) and holds_a_value(node) else "none"


def loaded_platform_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each item of a key of EXAMPLE_PLATFORMS that is not of the key's platform, such a key with no item, and a
    `platform` under any other top-level key."""
    found = []
    for key, name in EXAMPLE_PLATFORMS.items():
        only_platform = ONLY_PLATFORM.format(key=key, name=name)
        for top_key, value in found_at(root, key):
            items = items_of(value)
            if not items:
                found.append(f"{path}:{line_of(top_key)}: {WITHOUT_PLATFORM.format(key=key, name=name)}")
            for item in items:
                platforms = found_at(item, "platform")
                if not platforms:
                    found.append(f"{path}:{line_of(item)}: {only_platform} {platform_name(item)}")
                found += [f"{path}:{line_of(platform_key)}: {only_platform} {platform_name(platform)}"
                          for platform_key, platform in platforms if not is_text(platform, name)]
    for top_key, value in root.value:
        if is_text(top_key) and top_key.value in EXAMPLE_PLATFORMS:
            continue
        parts = value.value if isinstance(value, yaml.SequenceNode) else [value]
        found += [f"{path}:{line_of(platform_key)}: {HOLDS_NO_PLATFORM.format(key=top_key.value)}"
                  for part in parts for platform_key, _ in found_at(part, "platform")]
    return found


def loaded_action_key_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each key with a dot, below the top-level keys, that is not in EXAMPLE_ACTION_KEYS."""
    return [f"{path}:{line_of(key)}: {key.value} {NOT_AN_EXAMPLE_KEY}"
            for _, value in root.value for key in mapping_keys(value)
            if "." in key.value and not (is_text(key) and key.value in EXAMPLE_ACTION_KEYS)]


def loaded_lambda_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each value with the tag !lambda whose whole text is not in EXAMPLE_LAMBDAS."""
    return [f"{path}:{line_of(scalar)}: {NOT_AN_EXAMPLE_LAMBDA}"
            for scalar, _ in scalars(root)
            if scalar.tag == LAMBDA_TAG and scalar.value.strip() not in EXAMPLE_LAMBDAS]


def loaded_script_parameter_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each `parameters` of a script that holds a value."""
    return [f"{path}:{line_of(key)}: {NO_SCRIPT_PARAMETER}"
            for _, scripts in found_at(root, "script") for script in items_of(scripts)
            for key, value in found_at(script, "parameters") if holds_a_value(value)]


def loaded_ota_problems(path: Path, root: yaml.MappingNode) -> list[str]:
    """Each `ota:` item of `platform: esphome` without `encryption:`."""
    return [f"{path}:{line_of(item)}: ota: platform {OTA_PLATFORM_NAME} without encryption:"
            for _, ota in found_at(root, "ota") for item in items_of(ota)
            if any(is_text(platform, OTA_PLATFORM_NAME) for _, platform in found_at(item, "platform"))
            and not found_at(item, "encryption")]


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


def loaded_secret_path_problems(path: Path, root: yaml.MappingNode) -> list[str]:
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
        found += command_problems(relative, text)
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
