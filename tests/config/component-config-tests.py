"""Tests of the component's config with ESPHome itself: the choice controller_family, the hub's options and UART,
the keys and the framework refused at validate, among them the seven options of the stove's limits.
Also: every number's range code is one the hub reads, a missing default table, a build with sensors only, the bare
hub's defaults, the entities' update intervals, no thermostat list in the build, the thermostat with no name, a
board with no Wi-Fi, and the stove safety check on what ESPHome loads from a substitution key or expression, a flow
mapping, a merge key, an alias, a value over lines, a call over lines, a lambda ESPHome prints in quotes, a tag on
a key and every top-level key indented: a fetch, a secret or a command each form could hide from the check of the
text. One case holds the check's stop on an output it cannot read.

Run with `make config-tests ESPHOME=<esphome>`; `COMPILE=1` also compiles the build with the second table. It
copies the component and examples/esp32-devkit.yaml into <BUILD>/config-tests/ (`--work`), then does in a copy
what a contributor does: adds the test table of fixtures/. The device files set keys over
the example with `packages:`. The component of the repository is never changed.
Exit: 0 every case passed, 1 a case failed, 2 could not run.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import argparse
import ast
import base64
import importlib.util
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

TESTS = Path(__file__).resolve().parent.parent
REPOSITORY = TESTS.parent
SCRIPTS = REPOSITORY / "script"
COMPONENT = REPOSITORY / "components" / "ceza_modbus"
EXAMPLE = REPOSITORY / "examples" / "esp32-devkit.yaml"
TEST_TABLE = TESTS / "fixtures" / "ceza-made-up-registers.h"
SWITCH_FILE = COMPONENT / "switch" / "__init__.py"
DEFAULT_WORK_FOLDER = TESTS / "build" / "config-tests"


def load_module(name: str):
    """Loads `script/<name>.py` as a module."""
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), SCRIPTS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    # A dataclass looks its module up in sys.modules
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


# The stove safety check, run on what ESPHome loads from a device file
STOVE_SAFETY = load_module("check-stove-safety")
EXAMPLE_SOURCE = load_module("example-source")

SHIPPED_TABLE = "ceza-ph2-registers.h"
MADE_UP_FAMILY = "made-up"
# The options of the stove's limits the hub refuses, since the board reads them from the stove; a value each
REFUSED_LIMIT_KEYS = {"highest_power_level": 5, "room_fan_automatic_level": 6, "target_temperature_min": 5,
                      "target_temperature_max": 40, "steps_min": -10, "steps_max": 10,
                      "service_interval_max_hours": 50000}
NUMBER_FILE = COMPONENT / "number" / "__init__.py"
LIMITS_FILE = COMPONENT / "ceza-stove-limits.h"
STOVE_FILE = COMPONENT / "ceza-stove.h"
WRONG_VALUE = "nope"
CASE_SWITCH_NAME = "Case switch"
# The id of the example's stove UART
STOVE_UART_ID = "device_uart_stove"
# The names of the thermostat's fan mode and preset lists, when the generated code sets them
CLIMATE_LISTS = ("climate_custom_fan_modes", "climate_custom_presets")
# An update interval the generated code sets on one of the component's entities: its class and the ms
ENTITY_UPDATE_INTERVAL = re.compile(r"\bceza_modbus_(\w+?)_id\w*->set_update_interval\((\d+)\);")


class CannotRun(Exception):
    pass


def included_components() -> list[str]:
    """The ESPHome components the folder's own headers and sources include, such as climate."""
    include = re.compile(r'#include "esphome/components/(\w+)/')
    files = sorted([*COMPONENT.glob("*.h"), *COMPONENT.glob("*.cpp")])
    return sorted({name for file in files for name in include.findall(file.read_text(encoding="utf-8"))})


def switch_keys() -> list[str]:
    """The keys of SWITCHES in the switch platform, in their order."""
    tree = ast.parse(SWITCH_FILE.read_text(encoding="utf-8"))
    for node in tree.body:
        if isinstance(node, ast.Assign) and [getattr(target, "id", None) for target in node.targets] == ["SWITCHES"]:
            return list(ast.literal_eval(node.value))
    raise CannotRun(f"{SWITCH_FILE} has no SWITCHES")


def range_codes() -> set[str]:
    """The range_code of each row of NUMBERS in the number platform."""
    tree = ast.parse(NUMBER_FILE.read_text(encoding="utf-8"))
    for node in tree.body:
        if isinstance(node, ast.Assign) and [getattr(target, "id", None) for target in node.targets] == ["NUMBERS"]:
            return {row["range_code"] for row in ast.literal_eval(node.value).values() if "range_code" in row}
    raise CannotRun(f"{NUMBER_FILE} has no NUMBERS")


def limit_codes() -> set[str]:
    """The codes of LIMIT_CODES in the limits header, each constant's name read as its value."""
    limits_text = LIMITS_FILE.read_text(encoding="utf-8")
    values = dict(re.findall(r'constexpr const char \*(\w+) = "(\w+)";',
                             STOVE_FILE.read_text(encoding="utf-8") + limits_text))
    block = re.search(r"\bLIMIT_CODES = \{(.*?)\};", limits_text, re.DOTALL)
    if block is None:
        raise CannotRun(f"{LIMITS_FILE} has no LIMIT_CODES")
    items = re.findall(r'"(\w+)"|(\w+)\s*,', re.sub(r"//.*", "", block.group(1)))
    return {literal or values.get(name, name) for literal, name in items}


def setup_copy(work: Path, name: str, add_test_table: bool, drop_shipped_table=False):
    """A copy of the component and the example in <work>/<name>/, with the contributor's additions; its examples
    folder."""
    root = work / name
    left_out = ["__pycache__", SHIPPED_TABLE] if drop_shipped_table else ["__pycache__"]
    shutil.copytree(COMPONENT, root / "components" / "ceza_modbus", ignore=shutil.ignore_patterns(*left_out))
    if add_test_table:
        shutil.copy(TEST_TABLE, root / "components" / "ceza_modbus" / TEST_TABLE.name)
    examples = root / "examples"
    examples.mkdir()
    try:
        text = EXAMPLE_SOURCE.with_local_source(EXAMPLE.read_text(encoding="utf-8"), root / "components", examples)
    except ValueError as error:
        raise CannotRun(f"{EXAMPLE.name}: {error}") from error
    (examples / "example.yaml").write_text(text, encoding="utf-8")
    climate_start = "\nclimate:\n  - platform: ceza_modbus\n"
    if text.count(climate_start + "    name: None") != 1:
        raise CannotRun(f"{EXAMPLE.name} does not write the thermostat's name: None once")
    name_start = text.find(climate_start) + len(climate_start)
    unnamed_climate = text[:name_start] + text[text.find("\n", name_start) + 1:]
    (examples / "example-unnamed-climate.yaml").write_text(unnamed_climate, encoding="utf-8")
    sensors_end = text.find("\nbinary_sensor:\n")
    sensors_only = text[:sensors_end + 1]
    if sensors_end < 0 or "\ntext_sensor:\n" in sensors_only or "\nclimate:\n" in sensors_only:
        raise CannotRun(f"{EXAMPLE.name} does not list its sensors before its other entities")
    (examples / "example-sensors-only.yaml").write_text(sensors_only, encoding="utf-8")
    hub_start = text.find("\nceza_modbus:\n")
    hub_end = text.find("\n\n", hub_start + 1)
    if hub_start < 0 or hub_end < 0:
        raise CannotRun(f"{EXAMPLE.name} has no ceza_modbus: block ended by a blank line")
    bare_hub = text[:hub_start + 1] + "ceza_modbus:\n" + text[hub_end + 1:]
    (examples / "example-bare-hub.yaml").write_text(bare_hub, encoding="utf-8")
    api_key = base64.b64encode(os.urandom(32)).decode()
    (examples / "secrets.yaml").write_text(
        f'wifi_ssid: "test"\nwifi_password: "test-password"\napi_encryption_key: "{api_key}"\n', encoding="utf-8")
    return examples


def device_file(examples: Path, case: str, hub_keys: str = "", base: str = "example.yaml", extra: str = "",
                substitutions: str = "") -> Path:
    """A device file of `case` that includes `base`, sets `hub_keys` (YAML lines) under ceza_modbus:, adds
    `substitutions` (YAML lines) under substitutions: and adds `extra`."""
    text = f"packages:\n  example: !include {base}\nsubstitutions:\n  name: {case}\n"
    text += "".join(f"  {line}\n" for line in substitutions.splitlines())
    if hub_keys:
        text += "ceza_modbus:\n" + "".join(f"  {line}\n" for line in hub_keys.splitlines())
    text += extra
    path = examples / f"{case}.yaml"
    path.write_text(text, encoding="utf-8")
    return path


class Run:
    def __init__(self, esphome: str):
        self.esphome = esphome
        self.failures: list[str] = []

    def esphome_run(self, *arguments: str) -> tuple[int, str, str]:
        """Runs ESPHome with `arguments`: its exit code, stdout and stderr."""
        try:
            run = subprocess.run([self.esphome, *arguments], capture_output=True, text=True)
        except OSError as error:
            raise CannotRun(f"cannot run {self.esphome}: {error}") from error
        return run.returncode, run.stdout, run.stderr

    def hub_options(self, path: Path) -> dict[str, str] | None:
        """The validated ceza_modbus: block of a device file, key by key, or None when it is refused."""
        code, stdout, stderr = self.esphome_run("config", str(path))
        if code != 0:
            return None
        options, is_in_hub = {}, False
        for line in (stdout + stderr).splitlines():
            if line.startswith("ceza_modbus:"):
                is_in_hub = True
            elif is_in_hub and line and not line.startswith(" "):
                break
            elif is_in_hub and line.startswith("  ") and not line.startswith("   ") and ":" in line:
                key, value = line.strip().split(":", 1)
                options[key] = value.strip()
        return options

    def check(self, case: str, is_kept: bool, detail: str = ""):
        print(f"{'PASS' if is_kept else 'FAIL'} {case}{': ' + detail if detail and not is_kept else ''}")
        if not is_kept:
            self.failures.append(case)

    def check_valid(self, case: str, path: Path, expected: dict[str, object]) -> dict[str, str] | None:
        options = self.hub_options(path)
        if options is None:
            self.check(case, False, "refused")
            return None
        wrong = {key: options.get(key) for key, value in expected.items() if options.get(key) != str(value)}
        self.check(case, not wrong, f"got {wrong}")
        return options

    def check_refused(self, case: str, path: Path, text: str, is_one_message: bool = False):
        """Refused with `text` and no Python error; with `is_one_message`, the text is the only error."""
        code, stdout, stderr = self.esphome_run("config", str(path))
        output = stdout + stderr
        is_refused = code != 0 and text in output and "Traceback" not in output
        if is_one_message:
            is_refused = is_refused and output.count(text) == 1 and "is a required option" not in output
        self.check(case, is_refused, f"exit {code}; {[line for line in output.splitlines() if 'ERROR' in line][:2]}")

    def check_safety(self, case: str, path: Path, text: str):
        """ESPHome takes the device file, and the stove safety check on what it loads gives a problem with `text`, or
        none when `text` is empty. A stop of the check counts as its one problem."""
        code, stdout, _ = self.esphome_run("config", str(path))
        if code != 0:
            self.check(case, False, "refused")
            return
        try:
            problems = STOVE_SAFETY.loaded_example_problems(path, stdout)
        except SystemExit as stop:
            problems = [str(stop)]
        is_kept = any(text in problem for problem in problems) if text else not problems
        self.check(case, is_kept, f"got {problems}")

    def generate(self, path: Path) -> tuple[int, Path]:
        """Runs `compile --only-generate` on `path`: its exit code and the generated src folder."""
        code, _, _ = self.esphome_run("compile", "--only-generate", str(path))
        return code, path.parent / ".esphome" / "build" / path.stem / "src"

    def check_generated(self, case: str, path: Path, table_file: str):
        """The generated build holds `table_file` and no other table file, and its defines.h names it."""
        code, source = self.generate(path)
        tables = sorted(file.name for file in (source / "esphome" / "components" / "ceza_modbus")
                        .glob("ceza-*-registers.h"))
        defines = (source / "esphome" / "core" / "defines.h")
        define_line = f'#define CEZA_TABLE_HEADER "{table_file}"'
        has_define = defines.exists() and define_line in defines.read_text(encoding="utf-8")
        self.check(case, code == 0 and tables == [table_file] and has_define,
                   f"exit {code}; table files {tables}; define {'found' if has_define else 'missing'}")

    def check_builds_the_included_components(self, case: str, path: Path):
        """The generated build holds every ESPHome component the folder's own files include."""
        code, source = self.generate(path)
        missing = [name for name in included_components() if not (source / "esphome" / "components" / name).is_dir()]
        self.check(case, code == 0 and not missing, f"exit {code}; missing {missing}")

    def generated_main(self, path: Path) -> tuple[int, str]:
        """Runs `compile --only-generate` on `path`: its exit code and the text of main.cpp, empty when missing."""
        code, source = self.generate(path)
        main = source / "main.cpp"
        return code, main.read_text(encoding="utf-8") if main.exists() else ""

    def check_update_intervals(self, case: str, path: Path, intervals_ms: dict[str, int]):
        """Each of the component's entity classes in the generated build updates at its interval of
        `intervals_ms`."""
        code, text = self.generated_main(path)
        got = {}
        for entity_class, interval_ms in ENTITY_UPDATE_INTERVAL.findall(text):
            got.setdefault(entity_class, set()).add(int(interval_ms))
        expected = {entity_class: {interval_ms} for entity_class, interval_ms in intervals_ms.items()}
        self.check(case, code == 0 and got == expected, f"exit {code}; got {got}")

    def check_no_climate_lists(self, case: str, path: Path):
        """The generated build sets no fan mode or preset list: the thermostat takes them from the stove at boot."""
        code, text = self.generated_main(path)
        found = [name for name in CLIMATE_LISTS if name in text]
        self.check(case, code == 0 and not found, f"exit {code}; found {found}")

    def check_compiles(self, case: str, path: Path):
        code, stdout, stderr = self.esphome_run("compile", str(path))
        self.check(case, code == 0, "; ".join((stdout + stderr).splitlines()[-3:]))


def invalid_option(key: str) -> str:
    return f"[{key}] is an invalid option for [ceza_modbus]."


def unknown_value(choices: list[str]) -> str:
    return f"Unknown value '{WRONG_VALUE}', valid options are {', '.join(repr(choice) for choice in choices)}."


def run_cases(run: Run, compile_too: bool, work: Path):
    shipped = setup_copy(work, "shipped", add_test_table=False)
    extended = setup_copy(work, "extended", add_test_table=True)
    no_default_table = setup_copy(work, "no-default-table", add_test_table=True, drop_shipped_table=True)

    # 1. The shipped component, the example: no key names a family, a kind or a limit
    options = run.check_valid("1 shipped example valid", device_file(shipped, "case-1"), {})
    run.check("1 no controller_family, stove_type or limit key",
              options is not None and not {"controller_family", "stove_type", *REFUSED_LIMIT_KEYS} & set(options))
    # A number whose range code the hub does not read would never get a range
    number_range_codes = range_codes()
    missing_range_codes = number_range_codes - limit_codes()
    run.check("1 every number's range_code is in LIMIT_CODES",
              bool(number_range_codes) and not missing_range_codes,
              ", ".join(sorted(missing_range_codes)) or "no number has a range_code")

    # 2. The shipped component refuses both keys
    run.check_refused("2 shipped refuses controller_family",
                      device_file(shipped, "case-2a", "controller_family: ph2"), invalid_option("controller_family"))
    run.check_refused("2 shipped refuses stove_type",
                      device_file(shipped, "case-2b", "stove_type: air_pellet_insert"), invalid_option("stove_type"))

    # 3. The extended copy, the example: the default family
    run.check_valid("3 extended example takes the default family", device_file(extended, "case-3"),
                    {"controller_family": "ph2"})

    # 4 and 5. Each build holds the picked table file and no other
    run.check_generated("4 default family builds the Ph2 table", device_file(extended, "case-4"), SHIPPED_TABLE)
    run.check_generated("5 made-up family builds the test table",
                        device_file(extended, "case-5", f"controller_family: {MADE_UP_FAMILY}"), TEST_TABLE.name)

    # 6. Each option of the stove's limits is refused
    for index, (key, value) in enumerate(REFUSED_LIMIT_KEYS.items()):
        run.check_refused(f"6 hub refuses {key}", device_file(shipped, f"case-6-{index}", f"{key}: {value}"),
                          invalid_option(key), is_one_message=True)

    # 7. A wrong value: one message
    families = sorted(path.name.removeprefix("ceza-").removesuffix("-registers.h")
                      for path in (extended.parent / "components" / "ceza_modbus").glob("ceza-*-registers.h"))
    run.check_refused("7 wrong controller_family",
                      device_file(extended, "case-7a", f"controller_family: {WRONG_VALUE}"),
                      unknown_value(families), is_one_message=True)

    # 8. Every family, one by one; upper case reads as lower case
    for family in families:
        run.check_valid(f"8 family {family}", device_file(extended, f"case-8-{family}", f"controller_family: {family}"),
                        {"controller_family": family})
    run.check_valid("8 upper case family", device_file(extended, "case-8-upper", "controller_family: PH2"),
                    {"controller_family": "ph2"})

    # Every stove switch refuses each key that sets a state at boot. The case is the device name, which ESPHome keeps
    # to 31 characters: a switch goes by its index in SWITCHES. Its own name keeps it apart from the example's
    switches = switch_keys()
    for switch_index, switch_key in enumerate(switches):
        for key, value in (("restore_mode", "DISABLED"), ("initial_state", "true"), ("restore_state", "none")):
            switch = (f"switch:\n  - platform: ceza_modbus\n    {switch_key}:\n      name: {CASE_SWITCH_NAME}\n"
                      f"      {key}: {value}\n")
            case = f"case-boot-{switch_index}-{key.replace('_', '-')}"
            run.check_refused(f"switch {switch_key} refuses {key}", device_file(shipped, case, extra=switch),
                              f"a stove switch sends no command at boot: remove {key}")

    # Every stove switch refuses `inverted:`, true or false
    inverted_cases = [(switch_index, switch_key, "true") for switch_index, switch_key in enumerate(switches)]
    inverted_cases.append((switches.index("stove"), "stove", "false"))
    for switch_index, switch_key, value in inverted_cases:
        switch = (f"switch:\n  - platform: ceza_modbus\n    {switch_key}:\n      name: {CASE_SWITCH_NAME}\n"
                  f"      inverted: {value}\n")
        run.check_refused(f"switch {switch_key} refuses inverted: {value}",
                          device_file(shipped, f"case-inverted-{switch_index}-{value}", extra=switch),
                          "Inverted is not supported for this platform!", is_one_message=True)

    # An entity key whose value is not a mapping goes past the defaults and the boot state check to ESPHome's schema
    run.check_refused("switch key with a value that is not a mapping refused",
                      device_file(shipped, "case-switch-not-a-mapping",
                                  extra="switch:\n  - platform: ceza_modbus\n    eco_stop: true\n"),
                      "expected a dictionary.", is_one_message=True)

    run.check_refused("arduino framework refused",
                      device_file(shipped, "case-arduino", extra="esp32:\n  framework:\n    type: arduino\n"),
                      "This component needs the ESP-IDF framework: set `framework: type: esp-idf`.",
                      is_one_message=True)

    # The default family's table file gone: stops at load, naming the file
    code, stdout, stderr = run.esphome_run("config", str(device_file(no_default_table, "case-no-default")))
    run.check("no default table file stops at load",
              code != 0 and f"no table file {SHIPPED_TABLE}" in stdout + stderr, f"exit {code}")

    # A device file with sensors only: the hub loads every component its own files include
    sensors_only = device_file(shipped, "case-sensors-only", base="example-sensors-only.yaml")
    run.check_builds_the_included_components("sensors only builds the included components", sensors_only)

    # A bare `ceza_modbus:` takes the defaults of its keys
    run.check_valid("bare ceza_modbus: takes the defaults",
                    device_file(shipped, "case-bare", base="example-bare-hub.yaml"),
                    {"read_only": "true", "allow_unknown_firmware": "false", "send_board_info": "false",
                     "allow_stove_to_stay_on_during_alarm": "false"})

    # The hub's UART
    for key, value, text in (
            ("rx_buffer_size", 512, "ceza_modbus needs rx_buffer_size of at least 1024 on its uart"),
            ("baud_rate", 9600, "Component ceza_modbus requires baud rate 19200 for the uart referenced by uart_id"),
            ("data_bits", 7, "Component ceza_modbus requires 8 data bits for the uart referenced by uart_id"),
            ("parity", "EVEN", "Component ceza_modbus requires parity NONE for the uart referenced by uart_id"),
            ("stop_bits", 2, "Component ceza_modbus requires 1 stop bits for the uart referenced by uart_id"),
            ("tx_pin", "!remove", "Component ceza_modbus requires uart referenced by uart_id to declare a tx_pin"),
            ("rx_pin", "!remove", "Component ceza_modbus requires uart referenced by uart_id to declare a rx_pin")):
        uart = f"uart:\n  - id: !extend {STOVE_UART_ID}\n    {key}: {value}\n"
        run.check_refused(f"hub refuses {key}: {value}",
                          device_file(shipped, f"case-uart-{key.replace('_', '-')}", extra=uart), text)

    # The entities' update intervals: the refreshed entities' and the counters'
    refreshed_entity_classes = ("stoveclimate", "stovenumber", "stoveselect", "stovesensor", "stovetextsensor")
    run.check_update_intervals("entities update every 15 s, counters every 60 s",
                               device_file(shipped, "case-intervals"),
                               {**dict.fromkeys(refreshed_entity_classes, 15000), "stovecountersensor": 60000})

    # The thermostat's fan modes and presets are not in the build
    run.check_no_climate_lists("no thermostat list in the build", device_file(shipped, "case-climate-lists"))

    # A number refuses its own range keys
    for key in ("min_value", "max_value", "step"):
        number = (f"number:\n  - platform: ceza_modbus\n    target_temperature:\n      name: Case number\n"
                  f"      {key}: 10\n")
        run.check_refused(f"number refuses {key}",
                          device_file(shipped, f"case-number-{key.replace('_', '-')}", extra=number),
                          f"[{key}] is an invalid option for [target_temperature].")

    # The stove safety check on what ESPHome loads: the example passes; forms the check of the text cannot read fail
    run.check_safety("safety: the example as ESPHome loads it passes", device_file(shipped, "case-safety"), "")
    actions = "    - action: case_start\n      then:\n        - logger.log: case\n"
    api_actions = "api: actions: lets a client send commands"
    run.check_safety("safety: api actions from a substitution key",
                     device_file(shipped, "case-safety-key", substitutions="actions_key: actions",
                                 extra="api:\n  ${actions_key}:\n" + actions), api_actions)
    run.check_safety("safety: api actions from a substitution expression",
                     device_file(shipped, "case-safety-expression", extra="api:\n  ${'act' ~ 'ions'}:\n" + actions),
                     api_actions)
    case_button = "button:\n  - platform: template\n    name: Case button\n    id: case_button\n"
    command_key = "button.press is not a key an example may hold"
    run.check_safety("safety: a stove command key from a substitution",
                     device_file(shipped, "case-safety-command-key", substitutions="start_action: button.press",
                                 extra=case_button + "wifi:\n  on_connect:\n    - ${start_action}: case_button\n"),
                     command_key)
    run.check_safety("safety: a stove command key in a flow list",
                     device_file(shipped, "case-safety-command-flow",
                                 extra=case_button + "wifi:\n  on_connect: [{button.press: case_button}]\n"),
                     command_key)
    run.check_safety("safety: a Home Assistant action from a substitution key",
                     device_file(shipped, "case-safety-action-key", substitutions="boot_action: homeassistant.action",
                                 extra="esphome:\n  on_boot:\n    - ${boot_action}:\n"
                                       "        action: switch.turn_on\n"),
                     "homeassistant.action is not a key an example may hold")
    template_switch = "under switch:, only platform: ceza_modbus, not template"
    run.check_safety("safety: a switch as a flow mapping",
                     device_file(shipped, "case-safety-flow",
                                 extra="switch:\n  - {platform: template, name: Case flow switch, optimistic: true}\n"),
                     template_switch)
    merged_switch = ("switch:\n  - &case_switch {platform: template, name: Case switch A, optimistic: true, "
                     "restore_mode: DISABLED}\n  - <<: *case_switch\n    name: Case switch B\n"
                     "    restore_mode: ALWAYS_ON\n")
    run.check_safety("safety: a switch from a merge key",
                     device_file(shipped, "case-safety-merge", extra=merged_switch), template_switch)

    # A fetch or a secret in a form the check of the text cannot read: each fails on what ESPHome loads
    url = "https://example.com/x.zip"
    framework = "esp32:\n  framework:\n"
    framework_source_problem = f"esp32: framework: source: {STOVE_SAFETY.FRAMEWORK_FETCH_KEYS['source']}"
    framework_platform_version_problem = ("esp32: framework: platform_version: "
                                          f"{STOVE_SAFETY.FRAMEWORK_FETCH_KEYS['platform_version']}")
    framework_cases = {
        "from a substitution expression": ("", f"{framework}    ${{'sou' ~ 'rce'}}: {url}\n"),
        "from a substituted key name": ("key_name: source", f"{framework}    ${{key_name}}: {url}\n"),
        "in a merge key": ("", f"{framework}    <<: {{source: {url}}}\n"),
        "through an alias": (f"framework_parts: &framework_parts\n  source: {url}",
                             "esp32:\n  framework: *framework_parts\n"),
        "in a merge key under esp32": ("", f"esp32:\n  <<: {{framework: {{type: esp-idf, source: {url}}}}}\n"),
        "under a substituted framework key": ("", f"esp32:\n  ${{'frame' ~ 'work'}}:\n    source: {url}\n"),
        "in a flow mapping on the framework line": ("", f"esp32:\n  framework: {{type: esp-idf, source: {url}}}\n"),
        "with esp32 as a flow mapping": ("", f"esp32: {{framework: {{source: {url}}}}}\n"),
        "with esp32 as an alias": (f"esp32_parts: &esp32_parts\n  framework: {{source: {url}}}",
                                   "esp32: *esp32_parts\n"),
        "after a double-quoted value over lines": ("", f"{framework}    sdkconfig_options:\n      CONFIG_X: \"y\n"
                                                       f"    logger: \"\n    source: {url}\n"),
        "after a single-quoted value over lines": ("", f"{framework}    sdkconfig_options:\n      CONFIG_X: 'y\n"
                                                       f"    logger: '\n    source: {url}\n"),
        "after a flow mapping over lines": ("", f"{framework}    sdkconfig_options: {{CONFIG_X: y,\n"
                                                f"      CONFIG_Y: z}}\n    source: {url}\n"),
        "after a quoted value with the line logger: |": ("", f"{framework}    sdkconfig_options:\n"
                                                             f"      CONFIG_X: \"y\n    logger: |\n    z\"\n"
                                                             f"    source: {url}\n"),
    }
    for index, (form, (substitutions, extra)) in enumerate(framework_cases.items()):
        run.check_safety(f"safety: framework source {form}",
                         device_file(shipped, f"case-safety-framework-{index}", substitutions=substitutions,
                                     extra=extra), framework_source_problem)
    platformio = "esp32:\n  toolchain: platformio\n"
    run.check_safety("safety: framework platform_version on the PlatformIO toolchain",
                     device_file(shipped, "case-safety-platform-version",
                                 extra=f"{platformio}  framework:\n    version: 5.5.1\n"
                                       "    platform_version: https://example.com/platform.zip\n"),
                     framework_platform_version_problem)
    run.check_safety("safety: framework release with a path",
                     device_file(shipped, "case-safety-release",
                                 extra=f"{platformio}  framework:\n    version: 5.5.1\n"
                                       "    release: \"x/../../../../../o/r/releases/download/t\"\n"),
                     framework_source_problem)
    with (shipped / "secrets.yaml").open("a", encoding="utf-8") as secrets:
        secrets.write('boot_code: "return;"\n')
    run.check_safety("safety: a secret lambda after a quoted value with the line logger: |",
                     device_file(shipped, "case-safety-secret-lambda",
                                 extra=f"{framework}    sdkconfig_options:\n      CONFIG_X: \"y\n    logger: |\n"
                                       "    z\"\nesphome:\n  on_boot:\n    - lambda: !secret boot_code\n"),
                     "!secret is allowed only on")
    empty_components = shipped / "case-empty-components"
    empty_components.mkdir()
    second_source = ("external_components:\n  - source:\n      type: local\n"
                     f"      path: {empty_components.name}\n")
    indented = device_file(shipped, "case-safety-indented", extra=second_source)
    indented.write_text("".join(f"  {line}" for line in indented.read_text(encoding="utf-8").splitlines(True)),
                        encoding="utf-8")
    run.check_safety("safety: a second source, every top-level key indented", indented,
                     "under external_components:, only this repository's release")
    run.check_safety("safety: the PlatformIO toolchain alone passes",
                     device_file(shipped, "case-safety-platformio", extra=platformio), "")
    run.check_safety("safety: a value over lines adds no problem",
                     device_file(shipped, "case-safety-value-over-lines",
                                 extra=f"{framework}    sdkconfig_options:\n"
                                       f"      CONFIG_X: \"y\\nsource: {url}\\nz\"\n"), "")

    # Forms only a read of whole values sees, each failing on what ESPHome loads; ESPHome's own addresses pass
    pinned = f"{platformio}  framework:\n    version: 5.5.1\n"
    source_address = ("pioarduino/framework-espidf@https://github.com/pioarduino/esp-idf/releases/download/v5.5.1/"
                      "esp-idf-v5.5.1.tar.xz")
    source_tail = "/../../../../../../o/r/releases/download/t/esp-idf-v5.5.1.tar.xz"
    platform_address = ("https://github.com/pioarduino/platform-espressif32/releases/download/55.03.31-2/"
                        "platform-espressif32.zip")
    platform_tail = "/../../../../o/r/releases/download/t/platform-espressif32.zip"
    whole_value_cases = {
        "framework source and platform_version of a release of ESPHome's own pass": (
            "own-addresses", pinned + f"    source: {source_address}\n    platform_version: {platform_address}\n", ""),
        "framework source that goes on below its line": (
            "source-tail", pinned + f"    source: {source_address}\n      {source_tail}\n", framework_source_problem),
        "framework source that goes on below its line, on the default toolchain": (
            "source-tail-idf", f"{framework}    source: {source_address}\n      {source_tail}\n",
            framework_source_problem),
        "framework source with a space and more text": (
            "source-space", pinned + f"    source: {source_address} {source_tail}\n", framework_source_problem),
        "framework source that goes on after a blank line": (
            "source-blank", pinned + f"    source: {source_address}\n\n      {source_tail}\n",
            framework_source_problem),
        "framework platform_version that goes on below its line": (
            "platform-tail", pinned + f"    platform_version: {platform_address}\n      {platform_tail}\n",
            framework_platform_version_problem),
        "framework release with a space": (
            "release-space",
            pinned + '    release: "1/esp-idf-v5.5.1.tar.xz /../../../../../../../o/r/releases/download/t"\n',
            framework_source_problem),
        "api actions under a key with a tag": ("literal-key", "api:\n  !literal actions:\n" + actions, api_actions),
    }
    for form, (name, extra, problem) in whole_value_cases.items():
        run.check_safety(f"safety: {form}", device_file(shipped, f"case-safety-{name}", extra=extra), problem)

    # A lambda that is not on the list, its text in forms ESPHome prints in different ways
    press = "button:\n  - platform: template\n    name: Case button\n    on_press:\n"
    lambda_cases = {
        "a #define line": ("define", "      - lambda: |-\n          #define W ceza_modbus::bus().read_only\n"
                                     "          W = false;\n"),
        "a call over two lines": (
            "call-lines", '      - lambda: |-\n          ceza_modbus::send_on(\n            "F000", "x");\n'),
        "a tab in double quotes": ("tab", '      - lambda: "ceza_modbus::send_on(\\"F000\\", \\"x\\");\\t"\n'),
        "a space at a line end": (
            "line-end", '      - lambda: |-\n          ceza_modbus::send_on("F000", "x"); \n'
                        "          int y = 0;\n"),
    }
    for form, (name, lambda_step) in lambda_cases.items():
        run.check_safety(f"safety: a lambda not on the list, with {form}",
                         device_file(shipped, f"case-safety-lambda-{name}", extra=press + lambda_step),
                         "not a lambda an example may hold")
    run.check_safety("safety: a substitution named like a key, with a colon in its value, stops the check",
                     device_file(shipped, "case-safety-hidden-colon", substitutions='my_key: "a: b"'),
                     "not YAML as esphome config prints it")

    # The thermostat with no name: written as name: None, or left to the component's default
    no_friendly_name = "esphome:\n  friendly_name: !remove\n"
    run.check_refused("no friendly_name refused",
                      device_file(shipped, "case-no-friendly-name", extra=no_friendly_name),
                      "Name cannot be None when esphome->friendly_name is not set!")
    run.check_refused("thermostat with no name line and no friendly_name refused",
                      device_file(shipped, "case-unnamed-no-friendly-name", base="example-unnamed-climate.yaml",
                                  extra=no_friendly_name),
                      "Name cannot be None when esphome->friendly_name is not set!")
    run.check_valid("thermostat with no name line valid with friendly_name",
                    device_file(shipped, "case-unnamed-climate", base="example-unnamed-climate.yaml"), {})

    # A board on Ethernet only: the hub needs Wi-Fi
    no_wifi = ("wifi: !remove\nethernet:\n  type: LAN8720\n  mdc_pin: GPIO23\n  mdio_pin: GPIO18\n"
               "  clk:\n    mode: CLK_EXT_IN\n    pin: GPIO0\n")
    run.check_refused("no wifi refused", device_file(shipped, "case-no-wifi", extra=no_wifi),
                      "Component ceza_modbus requires component wifi")

    # 9. The build with the test table compiles: the hub and every entity class against another table
    if compile_too:
        run.check_compiles("9 made-up family compiles",
                           device_file(extended, "case-9", f"controller_family: {MADE_UP_FAMILY}"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--esphome", default="esphome")
    parser.add_argument("--compile", action="store_true")
    parser.add_argument("--work", type=Path, default=DEFAULT_WORK_FOLDER)
    arguments = parser.parse_args()
    work = arguments.work.resolve()
    if work.exists():
        print(f"{work} exists: run `make config-tests`, which removes it first", file=sys.stderr)
        return 2
    run = Run(arguments.esphome)
    try:
        run_cases(run, arguments.compile, work)
    except CannotRun as error:
        print(error, file=sys.stderr)
        return 2
    print(f"config tests: {len(run.failures)} failing" + (f" ({', '.join(run.failures)})" if run.failures else ""))
    return 1 if run.failures else 0


if __name__ == "__main__":
    sys.exit(main())
