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

# Planted files of the private data check: each holds one private value,
# or the count PLANTED_PRIVATE_VALUE_COUNTS gives
PLANTED_PRIVATE_VALUES = {
    "device.yaml": "api:\n  encryption:\n    api_encryption_key: 'planted-not-a-secret='\n",
    "secrets.example.yaml": "wifi_ssid: your Wi-Fi name\nota_encryption_key: 'planted-not-a-secret='\n",
    "flow_mapping.yaml": "wifi: {ssid: Planted, password: planted}\n",
    "second_key_of_a_flow_mapping.yaml": "wifi: {ssid: !secret wifi_ssid, password: planted}\n",
    "quoted_key.yaml": '"password": "planted"\n',
    "client_secret.yaml": "client_secret: planted\n",
    "byte_order_mark.yaml": "\N{BYTE ORDER MARK}password: planted\n",
    # Built from parts: the check also reads this file
    "ipv6_address.yaml": "use_address: " + ":".join(["fd12", "3456", "789a", "", "23"]) + "\n",
}
# The planted files of the private data check that hold more than one private value, and how many
PLANTED_PRIVATE_VALUE_COUNTS = {"flow_mapping.yaml": 2}
# Planted files the private data check must pass: forms near a rule that break none
PLANTED_PRIVATE_DATA_PASSES = {
    "device.yaml": "use_address: 2001:db8::23\nlambda: 'return ceza_modbus::codes::STOVE_POWER;'\nat: 12:30:00\n"
                   "password: !secret wifi_password\n",
}

# Planted files of the stove safety check: each breaks one rule once
PLANTED_BREAKS = {
    "switch_with_id_first": "switch:\n  - id: device_switch_x\n    platform: template\n",
    "switch_before_a_good_one": "switch:\n  - platform: template\n  - platform: template\n    restore_mode: DISABLED\n",
    "switch_after_a_good_one": "switch:\n  - platform: template\n    restore_mode: DISABLED\n  - platform: template\n",
    "switch_after_a_byte_order_mark": "\N{BYTE ORDER MARK}switch:\n  - platform: template\n",
    "climate_in_an_example": "climate:\n  - platform: thermostat\n    restore_mode: RESTORE_DEFAULT_OFF\n",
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


# The files of a clean folder for the time id check, by path
TIME_ID_FILES = {
    "core/bus/ceza-bus.yaml": "substitutions:\n  time_id: device_time\n",
    "stoves/stove.yaml": "sensor:\n  - platform: template\n    lambda: 'return id(${time_id}).now().timestamp;'\n",
    "examples/device.yaml": "packages:\n  stove: !include ../stoves/stove.yaml\ntime:\n  - platform: sntp\n"
                            "    id: device_time\n  # - platform: homeassistant\n  #   id: device_time\n",
}
OWN_TIME_ID = "substitutions:\n  time_id: device_time_homeassistant\npackages:"
# One planted file per rule of the time id check, by path: each breaks the rule once
PLANTED_TIME_ID_BREAKS = {
    "no_default": {"core/bus/ceza-bus.yaml": "substitutions:\n  ceza_modbus_path: ceza-modbus\n"},
    "lambda_reads_another_time": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(
        "${time_id}", "device_time")},
    "example_time_with_another_id": {"examples/device.yaml": TIME_ID_FILES["examples/device.yaml"].replace(
        "    id: device_time\n", "    id: device_time_sntp\n")},
    "example_time_id_naming_no_time": {"examples/device.yaml": TIME_ID_FILES["examples/device.yaml"].replace(
        "packages:", OWN_TIME_ID)},
    "example_without_time": {"examples/device.yaml": TIME_ID_FILES["examples/device.yaml"].split("time:")[0]},
    "lambda_reads_utcnow_of_another_time": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(
        "${time_id}).now()", "device_time).utcnow()")},
    "lambda_reads_timestamp_now_of_another_time": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(
        "${time_id}).now().timestamp", "device_time).timestamp_now()")},
    "lambda_reads_a_time_through_a_pointer": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(
        "id(${time_id}).now()", "time_pointer->now()")},
    "lambda_reads_a_time_by_reference": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(
        "return id(${time_id}).now()", "auto &time = *id(device_time); return time.now()")},
    "space_before_now": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(
        "${time_id}).now()", "device_time) .now()")},
    "space_before_the_parentheses": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(
        "${time_id}).now()", "device_time).now ()")},
    "space_inside_the_parentheses": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(
        "${time_id}).now()", "device_time).now( )")},
    "yaml_time_id_of_another_time": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"]
                                     + "text_sensor:\n  - platform: template\n    time_id: device_time\n"},
}
# Planted files the time id check must pass, by path: forms near a rule that break none
PLANTED_TIME_ID_PASSES = {
    "example_with_its_own_time_id": {"examples/device.yaml": TIME_ID_FILES["examples/device.yaml"].replace(
        "packages:", OWN_TIME_ID).replace("    id: device_time\n", "    id: device_time_homeassistant\n")},
    "time_read_in_a_comment": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"]
                               + "# id(device_time).now() names no time of its own\n"},
    "secrets_file_in_examples": {"examples/secrets.example.yaml": "wifi_ssid: your Wi-Fi name\n"},
    "utcnow_through_time_id": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"].replace(".now()", ".utcnow()")},
    "yaml_time_id_through_time_id": {"stoves/stove.yaml": TIME_ID_FILES["stoves/stove.yaml"]
                                     + "text_sensor:\n  - platform: template\n    time_id: ${time_id}\n"},
}

# The board file with the status LED, and the bus package whose sensor it extends
STATUS_LED_BOARD = TESTS.parent / "boards" / "m5stack-atom-lite.yaml"
BUS_PACKAGE_FILE = TESTS.parent / load_check("check-status-led").BUS_PACKAGE
# The one action of the board file's default script for the connected state
DEFAULT_SCRIPT_LINE = "      - light.turn_off: device_status_led\n"
# The LED's id line, with the end of the line before it: the id is written deeper in the board's actions too
LED_ID_LINE = "\n    id: device_status_led\n"


def led_effect_action(effect: str, light_id: str = "device_status_led") -> str:
    """A script action that turns the light `light_id` on with `effect`."""
    return f"      - light.turn_on:\n          id: {light_id}\n          effect: {effect}\n"


def extra_led_script(effect: str) -> str:
    """A script added at the end of the board file that turns another light on with `effect`."""
    return "  - id: device_script_test\n    then:\n" + led_effect_action(effect, "device_light_test")


def led_off_action(item_indent: int) -> str:
    """An action at `item_indent` that turns the LED off, in two lines so it is not DEFAULT_SCRIPT_LINE."""
    return f"{' ' * item_indent}- light.turn_off:\n{' ' * (item_indent + 4)}id: device_status_led\n"


def added_interval(action: str) -> tuple[str, str]:
    """A change that adds, after the board file's last line, an interval that runs `action` every second."""
    return DEFAULT_SCRIPT_LINE, DEFAULT_SCRIPT_LINE + "interval:\n  - interval: 1s\n    then:\n" + action


# The end of "Blink blue", and of "Blink yellow" with the light
BLINK_BLUE_END = "            - state: false\n              duration: 250ms\n      - strobe:"
LIGHT_END = "              duration: 250ms\n\nbinary_sensor:"
# The end of device_script_show_status's lambda
SHOW_STATUS_END = "              id(device_script_show_when_connected).execute();\n            }\n          }\n"


# One change of the board file per rule of the status LED check, as (old text, new text): each breaks it once
PLANTED_STATUS_LED_BREAKS = {
    "boot_priority": ("    - priority: 600", "    - priority: -100"),
    "boot_runs_another_script": ("        - script.execute: device_script_show_status",
                                 "        - script.execute: device_script_show_wifi_connected"),
    "connect_without_wait": ("script.wait:", "script.execute:"),
    "disconnect_without_stop": ("    - script.stop: device_script_show_wifi_connected\n", ""),
    "link_change_shows_nothing": ("    on_state:\n      - script.execute: device_script_show_status\n",
                                  "    on_state: []\n"),
    "blinks_swapped": ('set_effect("Blink blue")', 'set_effect("Blink yellow")'),
    "blink_stopped_without_turn_on": ('turn_on().set_effect("none")', 'make_call().set_effect("none")'),
    "blue_not_steady": ("          blue: 100%\n          effect: none", "          blue: 50%\n          effect: none"),
    "thirty_seconds_queued": ("    mode: restart", "    mode: queued"),
    "turn_on_after_the_thirty_seconds": ("      - delay: 30s\n",
                                         "      - delay: 30s\n      - light.turn_on: device_status_led\n"),
    "default_script_missing": ("  status_led_when_connected_script: device_script_turn_off_status_led",
                               "  status_led_when_connected_script: device_script_missing"),
    "default_script_turns_the_led_on": (DEFAULT_SCRIPT_LINE, "      - light.turn_on: device_status_led\n"),
    "default_script_starts_a_blink": (DEFAULT_SCRIPT_LINE, led_effect_action('"Blink yellow"')),
    "effect_not_of_the_led": (DEFAULT_SCRIPT_LINE, DEFAULT_SCRIPT_LINE + extra_led_script('"Blink grey"')),
    "led_not_internal": ("    internal: true", "    internal: false"),
    "led_internal_commented_out": ("    internal: true", "    # internal: true"),
    "blink_blue_is_red": ("              red: 0%\n", "              red: 100%\n"),
    "blink_yellow_is_blue": ("              red: 100%\n              green: 100%\n              blue: 0%\n",
                             "              red: 0%\n              green: 0%\n              blue: 100%\n"),
    "blink_blue_never_off": ("            - state: false\n              duration: 250ms\n      - strobe:",
                             "            - state: true\n              duration: 250ms\n      - strobe:"),
    "blink_yellow_never_dark": ("            - state: false\n              duration: 250ms\n\nbinary_sensor:",
                                "            - state: true\n              duration: 250ms\n\nbinary_sensor:"),
    "when_connected_without_wifi": ("              - wifi.connected:\n", ""),
    "when_connected_during_the_thirty_seconds": (
        "              - not:\n                  script.is_running: device_script_show_wifi_connected\n", ""),
    "when_connected_without_the_stove": ("              - lambda: 'return ceza_modbus::is_connected();'\n", ""),
    "connected_script_run_elsewhere": (DEFAULT_SCRIPT_LINE, DEFAULT_SCRIPT_LINE + "  - id: device_script_test\n"
                                       "    then:\n      - script.execute: ${status_led_when_connected_script}\n"),
    "show_status_then_off": (SHOW_STATUS_END, SHOW_STATUS_END + led_off_action(6)),
    "when_connected_else_off": ("            - script.execute: ${status_led_when_connected_script}\n",
                                "            - script.execute: ${status_led_when_connected_script}\n"
                                "          else:\n" + led_off_action(12)),
    "link_release_off": ("    on_state:\n      - script.execute: device_script_show_status\n",
                         "    on_state:\n      - script.execute: device_script_show_status\n"
                         "    on_release:\n" + led_off_action(6)),
    "second_boot_item_off": ("        - script.execute: device_script_show_status\n",
                             "        - script.execute: device_script_show_status\n"
                             "    - priority: -100\n      then:\n" + led_off_action(8)),
    "blink_blue_red_step": (BLINK_BLUE_END, BLINK_BLUE_END.replace(
        "      - strobe:", "            - state: true\n              red: 100%\n              duration: 250ms\n"
                           "      - strobe:")),
    "blink_yellow_dark_step": (LIGHT_END, LIGHT_END.replace(
        "\n\n", "\n            - state: false\n              duration: 1000ms\n\n")),
    "interval_turns_off": added_interval(led_off_action(6)),
    "interval_runs_the_turn_off_script": added_interval("      - script.execute: device_script_turn_off_status_led\n"),
    "interval_shows_wifi_connected": added_interval("      - script.execute: device_script_show_wifi_connected\n"),
    "light_turn_on_runs_the_turn_off_script": ("    channel_colors: GRB\n", "    channel_colors: GRB\n    on_turn_on:\n"
                                               "      - script.execute: device_script_turn_off_status_led\n"),
    "partition_light_on_the_led": (LIGHT_END, LIGHT_END.replace(
        "\n\n", "\n  - platform: partition\n    name: \"LED\"\n    segments:\n      - id: device_status_led\n"
                "        from: 0\n        to: 0\n\n")),
}
# Changes of the board file the status LED check must pass: forms near a rule that break none
PLANTED_STATUS_LED_PASSES = {
    "comment_changed": ("  # Wi-Fi first, then the stove link", "  # Another comment"),
    "effect_name_in_another_case": (DEFAULT_SCRIPT_LINE, DEFAULT_SCRIPT_LINE + extra_led_script('"blink yellow"')),
    "comment_after_the_led_id": (LED_ID_LINE, LED_ID_LINE.replace("led\n", "led # the RGB LED\n")),
}


def files_folder(folder: Path, files: dict[str, str]) -> Path:
    """A folder with each file of `files` at its path."""
    for relative, text in files.items():
        (folder / relative).parent.mkdir(parents=True, exist_ok=True)
        (folder / relative).write_text(text, encoding="utf-8")
    return folder


def status_led_folder(folder: Path, change: tuple[str, str] | None, bus_package: str | None = None) -> Path:
    """A folder with the board file, changed once when `change` is given, and the bus package."""
    board = STATUS_LED_BOARD.read_text(encoding="utf-8")
    if change is not None:
        old, new = change
        if board.count(old) != 1:
            raise AssertionError(f"the board file holds {old!r} {board.count(old)} times, not once")
        board = board.replace(old, new)
    bus = BUS_PACKAGE_FILE.read_text(encoding="utf-8") if bus_package is None else bus_package
    return files_folder(folder, {"boards/m5stack-atom-lite.yaml": board, "core/bus/ceza-bus.yaml": bus})


def planted_folder(folder: Path, extra_file: str | None, extra_path: str = "examples/device.yaml") -> Path:
    """A folder with a clean stove file, and `extra_file` at `extra_path` when given."""
    (folder / "stoves").mkdir(parents=True)
    (folder / "stoves" / "stove.yaml").write_text(CLEAN_STOVE_FILE, encoding="utf-8")
    if extra_file is not None:
        (folder / extra_path).parent.mkdir(parents=True, exist_ok=True)
        (folder / extra_path).write_text(extra_file, encoding="utf-8")
    return folder


def stove_file_problems(check_name: str, folder: Path, stove_file: str) -> list[str]:
    """The problems a check that reads only stoves/ finds in one planted stove file."""
    (folder / "stoves").mkdir()
    (folder / "stoves" / "stove.yaml").write_text(stove_file, encoding="utf-8")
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
                self.assertEqual(len(load_check("check-private-data").text_problems(planted, folder)),
                                 PLANTED_PRIVATE_VALUE_COUNTS.get(file_name, 1))

    def test_passes_each_planted_near_miss(self):
        for file_name, text in PLANTED_PRIVATE_DATA_PASSES.items():
            with self.subTest(file_name):
                folder = self.folder(file_name.replace(".", "_"))
                planted = folder / file_name
                planted.write_text(text, encoding="utf-8")
                self.assertEqual(load_check("check-private-data").text_problems(planted, folder), [])

    def test_reads_a_fixture_saved_with_a_byte_order_mark(self):
        folder = self.folder("fixture")
        fixture = folder / "poll-round.txt"
        fixture.write_text("\N{BYTE ORDER MARK}# A planted fixture with no exchange\n", encoding="utf-8")
        check = load_check("check-private-data")
        check.FOLDER = folder
        self.assertEqual(check.fixture_problems(fixture), [])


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


class TimeIdCheckTest(CheckTest):
    def test_passes_a_clean_folder(self):
        self.assertEqual(load_check("check-time-id").problems(files_folder(self.folder("clean"), TIME_ID_FILES)), [])

    def test_finds_each_planted_break(self):
        for name, planted in PLANTED_TIME_ID_BREAKS.items():
            with self.subTest(name):
                folder = files_folder(self.folder(name), {**TIME_ID_FILES, **planted})
                self.assertEqual(len(load_check("check-time-id").problems(folder)), 1)

    def test_passes_each_planted_near_miss(self):
        for name, planted in PLANTED_TIME_ID_PASSES.items():
            with self.subTest(name):
                folder = files_folder(self.folder(name), {**TIME_ID_FILES, **planted})
                self.assertEqual(load_check("check-time-id").problems(folder), [])

    def test_stops_without_the_bus_package(self):
        with self.assertRaises(SystemExit):
            load_check("check-time-id").problems(self.folder("empty"))


class StatusLedCheckTest(CheckTest):
    def test_passes_the_board_file(self):
        self.assertEqual(load_check("check-status-led").problems(status_led_folder(self.folder("clean"), None)), [])

    def test_finds_each_planted_break(self):
        for name, change in PLANTED_STATUS_LED_BREAKS.items():
            with self.subTest(name):
                folder = status_led_folder(self.folder(name), change)
                self.assertEqual(len(load_check("check-status-led").problems(folder)), 1)

    def test_passes_each_planted_near_miss(self):
        for name, change in PLANTED_STATUS_LED_PASSES.items():
            with self.subTest(name):
                folder = status_led_folder(self.folder(name), change)
                self.assertEqual(load_check("check-status-led").problems(folder), [])

    def test_finds_a_link_sensor_the_bus_package_does_not_have(self):
        folder = status_led_folder(self.folder("no_sensor"), None, bus_package="binary_sensor:\n")
        self.assertEqual(len(load_check("check-status-led").problems(folder)), 1)

    def test_skips_another_board_file(self):
        folder = status_led_folder(self.folder("another"), None)
        files_folder(folder, {"boards/another.yaml": "light:\n  - platform: binary\n    id: device_status_led\n"})
        self.assertEqual(load_check("check-status-led").problems(folder), [])

    def test_stops_without_the_board_file(self):
        bus_package = BUS_PACKAGE_FILE.read_text(encoding="utf-8")
        folder = files_folder(self.folder("no_board"), {"core/bus/ceza-bus.yaml": bus_package})
        with self.assertRaises(SystemExit):
            load_check("check-status-led").problems(folder)

    def test_stops_when_the_board_file_has_no_status_led(self):
        folder = status_led_folder(self.folder("no_led"), (LED_ID_LINE, LED_ID_LINE.replace("status_led", "led")))
        with self.assertRaises(SystemExit):
            load_check("check-status-led").problems(folder)


if __name__ == "__main__":
    unittest.main()
