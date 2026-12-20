"""Tests of the component's config with ESPHome itself: the two choices controller_family and stove_type, the
hub's options and UART, the thermostat's lists, and the keys and the framework refused at validate.
Also: a kind with a limit missing, a missing default table, a build with sensors only, the bare hub's defaults,
the entities' update intervals, the thermostat with no name, and a board with no Wi-Fi.

Run with `make config-tests ESPHOME=<esphome>`; `COMPILE=1` also compiles the build with the second table. It
copies the component and examples/esp32-devkit.yaml into <BUILD>/config-tests/ (`--work`), then does in a copy
what a contributor does: adds the test table of fixtures/ and one more kind of stove. The device files set keys over
the example with `packages:`. The component of the repository is never changed.
Exit: 0 every case passed, 1 a case failed, 2 could not run.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import argparse
import ast
import base64
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from example_source import with_local_source

TESTS = Path(__file__).resolve().parent
REPOSITORY = TESTS.parent
COMPONENT = REPOSITORY / "components" / "ceza_modbus"
EXAMPLE = REPOSITORY / "examples" / "esp32-devkit.yaml"
TEST_TABLE = TESTS / "fixtures" / "ceza-made-up-registers.h"
SWITCH_FILE = COMPONENT / "switch" / "__init__.py"
DEFAULT_WORK_FOLDER = TESTS / "build" / "config-tests"

SHIPPED_TABLE = "ceza-ph2-registers.h"
MADE_UP_FAMILY = "made-up"
MADE_UP_STOVE_TYPE = "made_up_stove"
LIMITS = ("highest_power_level", "room_fan_automatic_level", "target_temperature_min", "target_temperature_max",
          "steps_min", "steps_max", "service_interval_max_hours")
# The made-up kind's limits: inside every range, and none equal to the air pellet insert's
MADE_UP_LIMITS = {"highest_power_level": 3, "room_fan_automatic_level": 4, "target_temperature_min": 10,
                  "target_temperature_max": 30, "steps_min": -5, "steps_max": 5, "service_interval_max_hours": 20000}
WRONG_VALUE = "nope"
CASE_SWITCH_NAME = "Case switch"
# The id of the example's stove UART
STOVE_UART_ID = "device_uart_stove"
# The names of the thermostat's fan mode and preset lists in the generated code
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


def setup_copy(work: Path, name: str, add_test_table: bool, stove_types: dict[str, dict[str, int]],
               drop_shipped_table=False):
    """A copy of the component and the example in <work>/<name>/, with the contributor's additions; its examples
    folder."""
    root = work / name
    left_out = ["__pycache__", SHIPPED_TABLE] if drop_shipped_table else ["__pycache__"]
    shutil.copytree(COMPONENT, root / "components" / "ceza_modbus", ignore=shutil.ignore_patterns(*left_out))
    if add_test_table:
        shutil.copy(TEST_TABLE, root / "components" / "ceza_modbus" / TEST_TABLE.name)
    with (root / "components" / "ceza_modbus" / "stove_types.py").open("a", encoding="utf-8") as handle:
        for stove_type, limits in stove_types.items():
            handle.write(f"STOVE_TYPES[{stove_type!r}] = {limits!r}\n")
    examples = root / "examples"
    examples.mkdir()
    text = with_local_source(EXAMPLE.read_text(encoding="utf-8"), root / "components", examples)
    (examples / "example.yaml").write_text(text, encoding="utf-8")
    without_limits = "".join(line for line in text.splitlines(keepends=True)
                             if not any(line.startswith(f"  {limit}:") for limit in LIMITS))
    if without_limits.count("\n") != text.count("\n") - len(LIMITS):
        raise CannotRun(f"{EXAMPLE.name} does not write each of the seven limits once")
    (examples / "example-without-limits.yaml").write_text(without_limits, encoding="utf-8")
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


def device_file(examples: Path, case: str, hub_keys: str = "", base: str = "example.yaml", extra: str = "") -> Path:
    """A device file of `case` that includes `base`, sets `hub_keys` (YAML lines) under ceza_modbus: and adds
    `extra`."""
    text = f"packages:\n  example: !include {base}\nsubstitutions:\n  name: {case}\n"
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

    def esphome_run(self, *arguments: str) -> tuple[int, str]:
        try:
            run = subprocess.run([self.esphome, *arguments], capture_output=True, text=True)
        except OSError as error:
            raise CannotRun(f"cannot run {self.esphome}: {error}") from error
        return run.returncode, run.stdout + run.stderr

    def hub_options(self, path: Path) -> dict[str, str] | None:
        """The validated ceza_modbus: block of a device file, key by key, or None when it is refused."""
        code, output = self.esphome_run("config", str(path))
        if code != 0:
            return None
        options, is_in_hub = {}, False
        for line in output.splitlines():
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
        code, output = self.esphome_run("config", str(path))
        is_refused = code != 0 and text in output and "Traceback" not in output
        if is_one_message:
            is_refused = is_refused and output.count(text) == 1 and "is a required option" not in output
        self.check(case, is_refused, f"exit {code}; {[line for line in output.splitlines() if 'ERROR' in line][:2]}")

    def generate(self, path: Path) -> tuple[int, Path]:
        """Runs `compile --only-generate` on `path`: its exit code and the generated src folder."""
        code, _ = self.esphome_run("compile", "--only-generate", str(path))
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

    def check_climate_lists(self, case: str, path: Path, fan_modes: list[str], presets: list[str]):
        """The generated thermostat offers exactly `fan_modes` and `presets`, in that order."""
        code, text = self.generated_main(path)
        lists = {name: re.search(rf"\b{name}\[\] PROGMEM = \{{([^}}]*)\}};", text) for name in CLIMATE_LISTS}
        got = {name: re.findall(r'"([^"]*)"', found.group(1)) if found else None for name, found in lists.items()}
        expected = dict(zip(CLIMATE_LISTS, (fan_modes, presets)))
        self.check(case, code == 0 and got == expected, f"exit {code}; got {got}")

    def check_compiles(self, case: str, path: Path):
        code, output = self.esphome_run("compile", str(path))
        self.check(case, code == 0, "; ".join(output.splitlines()[-3:]))


def invalid_option(key: str) -> str:
    return f"[{key}] is an invalid option for [ceza_modbus]."


def unknown_value(choices: list[str]) -> str:
    return f"Unknown value '{WRONG_VALUE}', valid options are {', '.join(repr(choice) for choice in choices)}."


def run_cases(run: Run, compile_too: bool, work: Path):
    shipped = setup_copy(work, "shipped", add_test_table=False, stove_types={})
    extended = setup_copy(work, "extended", add_test_table=True, stove_types={MADE_UP_STOVE_TYPE: MADE_UP_LIMITS})
    missing_limit = {key: value for key, value in MADE_UP_LIMITS.items() if key != "steps_max"}
    broken_kind = setup_copy(work, "missing-limit", add_test_table=False,
                             stove_types={MADE_UP_STOVE_TYPE: missing_limit})
    no_default_table = setup_copy(work, "no-default-table", add_test_table=True, stove_types={},
                                  drop_shipped_table=True)
    shipped_limits = dict(zip(LIMITS, (5, 6, 5, 40, -10, 10, 50000)))

    # 1. The shipped component, the example: no key names a family or a kind
    options = run.check_valid("1 shipped example valid", device_file(shipped, "case-1"), shipped_limits)
    run.check("1 no controller_family or stove_type key",
              options is not None and "controller_family" not in options and "stove_type" not in options)

    # 2. The shipped component refuses both keys
    run.check_refused("2 shipped refuses controller_family",
                      device_file(shipped, "case-2a", "controller_family: ph2"), invalid_option("controller_family"))
    run.check_refused("2 shipped refuses stove_type",
                      device_file(shipped, "case-2b", "stove_type: air_pellet_insert"), invalid_option("stove_type"))

    # 3. The extended copy, the example: the defaults, and the same limits as case 1
    run.check_valid("3 extended example takes the defaults", device_file(extended, "case-3"),
                    {"controller_family": "ph2", "stove_type": "air_pellet_insert", **shipped_limits})

    # 4 and 5. Each build holds the picked table file and no other
    run.check_generated("4 default family builds the Ph2 table", device_file(extended, "case-4"), SHIPPED_TABLE)
    run.check_generated("5 made-up family builds the test table",
                        device_file(extended, "case-5", f"controller_family: {MADE_UP_FAMILY}"), TEST_TABLE.name)

    # 6. A kind gives the limits the device file leaves out; a written limit wins
    run.check_valid("6 made-up kind gives its limits",
                    device_file(extended, "case-6a", f"stove_type: {MADE_UP_STOVE_TYPE}", "example-without-limits.yaml"),
                    MADE_UP_LIMITS)
    run.check_valid("6 a written limit wins",
                    device_file(extended, "case-6b", f"stove_type: {MADE_UP_STOVE_TYPE}\nhighest_power_level: 7",
                                "example-without-limits.yaml"),
                    {**MADE_UP_LIMITS, "highest_power_level": 7})

    # 7. A wrong value: one message
    families = sorted(path.name.removeprefix("ceza-").removesuffix("-registers.h")
                      for path in (extended.parent / "components" / "ceza_modbus").glob("ceza-*-registers.h"))
    run.check_refused("7 wrong controller_family", device_file(extended, "case-7a", f"controller_family: {WRONG_VALUE}"),
                      unknown_value(families), is_one_message=True)
    run.check_refused("7 wrong stove_type", device_file(extended, "case-7b", f"stove_type: {WRONG_VALUE}"),
                      unknown_value(["air_pellet_insert", MADE_UP_STOVE_TYPE]), is_one_message=True)

    # 8. Every family and kind of the two lists, one by one; upper case reads as lower case
    for family in families:
        run.check_valid(f"8 family {family}", device_file(extended, f"case-8-{family}", f"controller_family: {family}"),
                        {"controller_family": family})
    for stove_type in ("air_pellet_insert", MADE_UP_STOVE_TYPE):
        run.check_valid(f"8 kind {stove_type}",
                        device_file(extended, f"case-8-{stove_type.replace('_', '-')}", f"stove_type: {stove_type}"),
                        {"stove_type": stove_type})
    run.check_valid("8 upper case family", device_file(extended, "case-8-upper", "controller_family: PH2"),
                    {"controller_family": "ph2"})

    # A kind with a limit missing in STOVE_TYPES: ESPHome's own text, no Python error
    run.check_refused("kind with a limit missing",
                      device_file(broken_kind, "case-limit", f"stove_type: {MADE_UP_STOVE_TYPE}",
                                  "example-without-limits.yaml"),
                      "'steps_max' is a required option")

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

    run.check_refused("arduino framework refused",
                      device_file(shipped, "case-arduino", extra="esp32:\n  framework:\n    type: arduino\n"),
                      "This component needs the ESP-IDF framework: set `framework: type: esp-idf`.",
                      is_one_message=True)

    # The default family's table file gone: stops at load, naming the file
    code, output = run.esphome_run("config", str(device_file(no_default_table, "case-no-default")))
    run.check("no default table file stops at load", code != 0 and f"no table file {SHIPPED_TABLE}" in output,
              f"exit {code}")

    # A device file with sensors only: the hub loads every component its own files include
    sensors_only = device_file(shipped, "case-sensors-only", base="example-sensors-only.yaml")
    run.check_builds_the_included_components("sensors only builds the included components", sensors_only)

    # A bare `ceza_modbus:` takes the kind's limits and the defaults of the other keys
    run.check_valid("bare ceza_modbus: takes the defaults",
                    device_file(shipped, "case-bare", base="example-bare-hub.yaml"),
                    {**shipped_limits, "read_only": "true", "allow_unknown_firmware": "false",
                     "send_board_info": "false"})

    # An option outside its range, or a min not below its max
    for index, (hub_keys, text) in enumerate((
            ("highest_power_level: 0", "value must be at least 1"),
            ("highest_power_level: 10", "value must be at most 9"),
            ("highest_power_level: 2.5", "This option only accepts integers with no fractional part."),
            ("room_fan_automatic_level: 1", "value must be at least 2"),
            ("room_fan_automatic_level: 11", "value must be at most 10"),
            ("service_interval_max_hours: -1", "value must be at least 0"),
            ("target_temperature_min: 40", "target_temperature_min must be below target_temperature_max"),
            ("target_temperature_min: 41", "target_temperature_min must be below target_temperature_max"),
            ("steps_min: 10", "steps_min must be below steps_max"),
            ("steps_min: 11", "steps_min must be below steps_max"))):
        run.check_refused(f"hub refuses {hub_keys}", device_file(shipped, f"case-range-{index}", hub_keys), text)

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

    # The thermostat's fan modes and presets follow the two levels
    run.check_climate_lists("thermostat lists for the example's levels", device_file(shipped, "case-climate-lists-0"),
                            ["1", "2", "3", "4", "5"], ["PL1", "PL2", "PL3", "PL4", "PL5"])
    run.check_climate_lists("thermostat lists for other levels",
                            device_file(shipped, "case-climate-lists-1",
                                        "highest_power_level: 3\nroom_fan_automatic_level: 3"),
                            ["1", "2"], ["PL1", "PL2", "PL3"])

    # A number refuses its own range keys
    for key in ("min_value", "max_value", "step"):
        number = (f"number:\n  - platform: ceza_modbus\n    target_temperature:\n      name: Case number\n"
                  f"      {key}: 10\n")
        run.check_refused(f"number refuses {key}",
                          device_file(shipped, f"case-number-{key.replace('_', '-')}", extra=number),
                          f"[{key}] is an invalid option for [target_temperature].")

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
                    device_file(shipped, "case-unnamed-climate", base="example-unnamed-climate.yaml"), shipped_limits)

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
