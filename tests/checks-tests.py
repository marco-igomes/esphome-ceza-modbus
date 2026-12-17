"""Tests of the folder's check-*.py scripts: each finds every planted break once and passes the files near a rule.

Run with `python3 checks-tests.py`; `make checks` runs it after the checks.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import importlib.util
import tempfile
import unittest
from pathlib import Path

TESTS = Path(__file__).resolve().parent


def load_check(name: str):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), TESTS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def button_lambda(code: str) -> str:
    """A button whose press runs `code` as a one-line lambda."""
    return f"button:\n  - platform: template\n    on_press:\n      - lambda: '{code}'\n"


STOVE_SAFETY = load_check("check-stove-safety")

# Planted files of the private data check: each holds one private value
PLANTED_PRIVATE_VALUES = {
    "device.yaml": "api:\n  encryption:\n    api_encryption_key: 'planted-not-a-secret='\n",
    "secrets.example.yaml": "wifi_ssid: your Wi-Fi name\nota_encryption_key: 'planted-not-a-secret='\n",
    "flow_mapping.yaml": "wifi: {ssid: Planted, password: planted}\n",
    "quoted_key.yaml": '"password": "planted"\n',
    "client_secret.yaml": "client_secret: planted\n",
    "byte_order_mark.yaml": "﻿password: planted\n",
    # Built from parts: the check also reads this file
    "ipv6_address.yaml": "use_address: " + ":".join(["fd12", "3456", "789a", "", "23"]) + "\n",
}
# A file the private data check must pass: forms near a rule that break none
PRIVATE_DATA_NEAR_MISS = (
    "use_address: 2001:db8::23\nlambda: 'return ceza_modbus::codes::STOVE_POWER;'\nat: 12:30:00\n"
    "password: !secret wifi_password\n"
)

# Planted files of the stove safety check: each breaks one rule once
PLANTED_BREAKS = {
    "switch_with_id_first": "switch:\n  - id: device_switch_x\n    platform: template\n",
    "switch_before_a_good_one": "switch:\n  - platform: template\n  - platform: template\n    restore_mode: DISABLED\n",
    "switch_after_a_good_one": "switch:\n  - platform: template\n    restore_mode: DISABLED\n  - platform: template\n",
    "switch_after_a_byte_order_mark": "﻿switch:\n  - platform: template\n",
    "climate_in_an_example":"climate:\n  - platform: thermostat\n    restore_mode: RESTORE_DEFAULT_OFF\n",
    "plain_start": button_lambda('ceza_modbus::send_on("F000", "x");'),
    "plain_start_as_a_number": button_lambda('ceza_modbus::send_command("F000", 1.0f, "x");'),
    "plain_start_as_a_variable": "number:\n  - platform: template\n    set_action:\n"
                                 "      - lambda: 'ceza_modbus::send_command(\"F000\", x, \"x\");'\n",
    "alarm_command": button_lambda('ceza_modbus::send_command("D012", 0, "x");'),
    "write_control": button_lambda("ceza_modbus::stove().allow_unknown_firmware = true;"),
    "motor_run_without_category": "switch:\n  - platform: template\n    restore_mode: DISABLED\n    turn_on_action:\n"
                                  "      - lambda: 'ceza_modbus::send_on(\"D100\", \"x\");'\n",
    "motor_run_as_a_code_name": "switch:\n  - platform: template\n    restore_mode: DISABLED\n    turn_on_action:\n"
                                "      - lambda: 'ceza_modbus::send_on(ceza_modbus::codes::PELLET_LOADING, \"x\");'\n",
    "api_actions": "api:\n  encryption:\n    key: !secret api_key\n  actions:\n    - action: start\n",
    "api_actions_at_another_indent": "api:\n    encryption:\n      key: !secret api_key\n    actions:\n      - action: start\n",
    "api_services": "api:\n  services:\n    - service: start\n",
    "mqtt": "mqtt:\n  broker: !secret mqtt_broker\n",
    "web_server": "web_server:\n  port: 80\n",
    "plain_start_as_a_code_name": button_lambda('ceza_modbus::send_on(ceza_modbus::codes::STOVE_POWER, "x");'),
    "plain_start_as_a_fraction": button_lambda('ceza_modbus::send_command("F000", 0.5f, "x");'),
    "alarm_command_as_a_code_name": button_lambda('ceza_modbus::send_command(ceza_modbus::codes::ALARM, 0, "x");'),
    "motor_run_as_text_d104": "switch:\n  - platform: template\n    restore_mode: DISABLED\n    turn_on_action:\n"
                              "      - lambda: 'ceza_modbus::send_on(\"D104\", \"x\");'\n",
    "burner_cleaning_as_a_code_name": "switch:\n  - platform: template\n    restore_mode: DISABLED\n"
                                      "    turn_on_action:\n"
                                      "      - lambda: 'ceza_modbus::send_on(codes::BURNER_CLEANING, \"x\");'\n",
    "api_actions_after_a_comment": "api: # the native API\n  actions:\n    - action: start\n",
    "bus_write_register_bits": button_lambda("ceza_modbus::bus().write_register_bits(0x0007, 1, 1, millis(), "
                                             "nullptr);"),
    "bus_write_registers": button_lambda("ceza_modbus::bus().write_registers(0x0008, {21}, millis(), nullptr);"),
    "bus_clear_alarm": button_lambda("ceza_modbus::bus().clear_alarm(millis(), nullptr);"),
    "bus_run_motor": button_lambda("ceza_modbus::bus().run_motor(5, true, millis(), nullptr);"),
    "bus_write_chrono_program": button_lambda("ceza_modbus::bus().write_chrono_program({}, millis(), nullptr);"),
    "bus_write_through_a_variable": button_lambda("auto &stove_bus = ceza_modbus::bus(); "
                                                  "stove_bus.clear_alarm(millis(), nullptr);"),
    "stove_send": button_lambda("ceza_modbus::stove().send({});"),
    "member_through_a_pointer": button_lambda("(&ceza_modbus::bus())->read_only = false;"),
    **{f"member_{member}": button_lambda(f"stove_or_bus.{member} = 0;")
       for member in STOVE_SAFETY.BOARD_CHECK_MEMBERS},
    "setup_bus_in_another_file": button_lambda("ceza_modbus::setup_bus(id(device_uart_stove), false, true);"),
    "setup_stove_in_another_file": button_lambda("ceza_modbus::setup_stove(true, nullptr);"),
}
# The planted files with two switches, and the line of the switch that breaks the rule
PLANTED_LINES = {"switch_before_a_good_one": 2, "switch_after_a_good_one": 4}
# Planted files the check must pass: forms near a rule that break none
PLANTED_PASSES = {
    "member_in_a_comment": "# bus().read_only is set by setup_bus only\nsensor:\n  - platform: template\n"
                           "    lambda: 'return ceza_modbus::bus().request_count;'\n",
    "clear_alarm_button": "button:\n  - id: device_button_clear_alarm\n    platform: template\n    on_press:\n"
                          "      - lambda: 'ceza_modbus::send_clear_alarm(\"x\");'\n",
    "thermostat_change": button_lambda('ceza_modbus::send_climate_change(ceza_modbus::stove(), change, 5, "x");'),
}
SETUP_BUS_CALL = "      - lambda: 'ceza_modbus::setup_bus(id(device_uart_stove), ${stove_read_only}, false);'\n"
CLEAN_STOVE_FILE = (
    "switch:\n  - id: device_switch_stove\n    platform: template\n    restore_mode: DISABLED\n"
    "    turn_off_action:\n      - lambda: 'ceza_modbus::send_command(\"F000\", 0, \"x\");'\n"
    "  - id: device_switch_burner_cleaning\n    platform: template\n    restore_mode: DISABLED\n"
    "    entity_category: config\n"
    "    turn_on_action:\n      - lambda: 'ceza_modbus::send_on(codes::BURNER_CLEANING, \"x\");'\n"
    "climate:\n  - platform: template\n    restore_mode: NO_RESTORE\n"
)

CLIMATE_STOVE_FILE = (
    'substitutions:\n  stove_room_fan_automatic_level: "3"\n  stove_highest_power_level: "2"\n'
    'climate:\n  - platform: template\n    custom_fan_modes:\n      - "1"\n      - "2"\n'
    "    custom_presets:\n      - PL1\n      - PL2\n"
)
# One planted file per rule of the climate lists check: each breaks the rule once
PLANTED_CLIMATE_BREAKS = {
    "presets_not_matching": CLIMATE_STOVE_FILE.replace("      - PL2\n", "      - PL3\n"),
    "fan_modes_not_matching": CLIMATE_STOVE_FILE.replace('      - "2"\n', ""),
    "substitution_missing": CLIMATE_STOVE_FILE.replace('  stove_highest_power_level: "2"\n', ""),
    "power_level_over_one_digit": CLIMATE_STOVE_FILE.replace(
        'stove_highest_power_level: "2"', 'stove_highest_power_level: "10"').replace(
        "      - PL2\n", "".join(f"      - PL{level}\n" for level in range(2, 11))),
    "fan_level_over_ten": CLIMATE_STOVE_FILE.replace(
        'stove_room_fan_automatic_level: "3"', 'stove_room_fan_automatic_level: "11"').replace(
        '      - "2"\n', "".join(f'      - "{level}"\n' for level in range(2, 11))),
}
# Planted files the check must pass: the substitutions bare or in single quotes
PLANTED_CLIMATE_PASSES = {
    "bare_numbers": CLIMATE_STOVE_FILE.replace('level: "3"', "level: 3").replace('level: "2"', "level: 2"),
    "single_quotes": CLIMATE_STOVE_FILE.replace('level: "3"', "level: '3'").replace('level: "2"', "level: '2'"),
}

REFRESH_STOVE_FILE = (
    "sensor:\n  - platform: template\n    id: device_sensor_a\n    update_interval: 15s\n"
    "interval:\n  - interval: 1s\n    then:\n      - lambda: 'id(device_sensor_a).update();'\n"
)
# One planted file per rule of the refresh list check: each breaks the rule once
PLANTED_REFRESH_BREAKS = {
    "polled_not_refreshed": REFRESH_STOVE_FILE.replace(
        "interval:\n", "  - platform: template\n    id: device_sensor_b\n    update_interval: 15s\ninterval:\n"),
    "refreshed_not_polled": REFRESH_STOVE_FILE.replace(".update();'", ".update(); id(device_sensor_b).update();'"),
    "nothing_polled": "sensor:\n  - platform: template\n    id: device_sensor_a\n    update_interval: never\n",
}


def planted_folder(folder: Path, extra_file: str | None, extra_path: str = "examples/device.yaml") -> Path:
    """A folder with a clean stove file, and `extra_file` at `extra_path` when given."""
    (folder / "stoves").mkdir(parents=True)
    (folder / "stoves" / "stove.yaml").write_text(CLEAN_STOVE_FILE)
    if extra_file is not None:
        (folder / extra_path).parent.mkdir(parents=True, exist_ok=True)
        (folder / extra_path).write_text(extra_file)
    return folder


def stove_file_problems(check_name: str, folder: Path, stove_file: str) -> list[str]:
    """The problems a check that reads only stoves/ finds in one planted stove file."""
    (folder / "stoves").mkdir()
    (folder / "stoves" / "stove.yaml").write_text(stove_file)
    check = load_check(check_name)
    check.STOVES = folder / "stoves"
    return check.problems()


class CheckTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)

    def folder(self, name: str) -> Path:
        """A new empty folder for one planted case."""
        path = Path(self.temporary.name) / name
        path.mkdir()
        return path


class PrivateDataCheckTest(CheckTest):
    def test_finds_each_planted_value(self):
        for file_name, text in PLANTED_PRIVATE_VALUES.items():
            with self.subTest(file_name):
                folder = self.folder(file_name.replace(".", "_"))
                planted = folder / file_name
                planted.write_text(text, encoding="utf-8")
                self.assertEqual(len(load_check("check-private-data").text_problems(planted, folder)), 1)

    def test_passes_the_near_miss(self):
        folder = self.folder("near_miss")
        planted = folder / "device.yaml"
        planted.write_text(PRIVATE_DATA_NEAR_MISS, encoding="utf-8")
        self.assertEqual(load_check("check-private-data").text_problems(planted, folder), [])


class StoveSafetyCheckTest(CheckTest):
    def test_passes_a_clean_folder(self):
        self.assertEqual(STOVE_SAFETY.problems(planted_folder(self.folder("clean"), None)), [])

    def test_finds_each_planted_break(self):
        for name, planted in PLANTED_BREAKS.items():
            with self.subTest(name):
                self.assertEqual(len(STOVE_SAFETY.problems(planted_folder(self.folder(name), planted))), 1)

    def test_passes_each_planted_near_miss(self):
        for name, planted in PLANTED_PASSES.items():
            with self.subTest(name):
                self.assertEqual(STOVE_SAFETY.problems(planted_folder(self.folder(name), planted)), [])

    def test_names_the_switch_that_breaks_the_rule(self):
        for name, line in PLANTED_LINES.items():
            with self.subTest(name):
                folder = planted_folder(self.folder(name), PLANTED_BREAKS[name])
                self.assertEqual(STOVE_SAFETY.problems(folder),
                                 [f"examples/device.yaml:{line}: a switch without restore_mode: DISABLED"])

    def test_takes_setup_bus_once_in_its_own_package(self):
        for name, calls, problem_count in [("once", 1, 0), ("twice", 2, 1)]:
            with self.subTest(name):
                package = "esphome:\n  on_boot:\n    then:\n" + SETUP_BUS_CALL * calls
                folder = planted_folder(self.folder(name), package, "core/bus/ceza-bus.yaml")
                self.assertEqual(len(STOVE_SAFETY.problems(folder)), problem_count)

    def test_stops_without_a_stove_file(self):
        with self.assertRaises(SystemExit):
            STOVE_SAFETY.problems(self.folder("empty"))


class ClimateListCheckTest(CheckTest):
    def test_passes_a_clean_stove_file(self):
        self.assertEqual(stove_file_problems("check-climate-lists", self.folder("clean"), CLIMATE_STOVE_FILE), [])

    def test_finds_each_planted_break(self):
        for name, planted in PLANTED_CLIMATE_BREAKS.items():
            with self.subTest(name):
                self.assertEqual(len(stove_file_problems("check-climate-lists", self.folder(name), planted)), 1)

    def test_passes_each_planted_near_miss(self):
        for name, planted in PLANTED_CLIMATE_PASSES.items():
            with self.subTest(name):
                self.assertEqual(stove_file_problems("check-climate-lists", self.folder(name), planted), [])


class RefreshListCheckTest(CheckTest):
    def test_passes_a_clean_stove_file(self):
        self.assertEqual(stove_file_problems("check-refresh-list", self.folder("clean"), REFRESH_STOVE_FILE), [])

    def test_finds_each_planted_break(self):
        for name, planted in PLANTED_REFRESH_BREAKS.items():
            with self.subTest(name):
                self.assertEqual(len(stove_file_problems("check-refresh-list", self.folder(name), planted)), 1)


if __name__ == "__main__":
    unittest.main()
