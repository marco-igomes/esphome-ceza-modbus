"""Tests of the folder's check-*.py scripts: each finds every planted break once and passes the files near a rule.
Also the two refusals of example-source.py.

Run with `python3 checks-tests.py`; `make checks` runs it after the checks.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import importlib.util
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

TESTS = Path(__file__).resolve().parent


def load_module(name: str):
    """Loads `tests/<name>.py` as a module."""
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), TESTS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    # A dataclass looks its module up in sys.modules
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def button_lambda(code: str) -> str:
    """A button whose press runs `code` as a one-line lambda."""
    return f"button:\n  - platform: template\n    on_press:\n      - lambda: '{code}'\n"


STOVE_SAFETY = load_module("check-stove-safety")
WORKFLOWS = load_module("check-workflows")
PRIVATE_DATA = load_module("check-private-data")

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
# The planted repositories of the private data check: the folder's own ignore rules, and the files they keep out of git
PLANTED_GITIGNORE = "secrets.yaml\n.DS_Store\n"
PLANTED_SECRETS = "wifi_password: planted-not-a-secret\n"
FINDER_FILE = b"\x00\x00\x00\x01Bud1\x00\xff"
# Built from parts: the check also reads this file
PLANTED_MAC_ADDRESS = "board_mac: " + ":".join(["02"] * 6) + "\n"
CHECK_STAND_IN = PRIVATE_DATA.THIS_CHECK.as_posix()
# The sets of variables that make git work on another repository than the folder it runs in
GIT_VARIABLE_SETS = (("GIT_DIR",), ("GIT_DIR", "GIT_WORK_TREE"), ("GIT_INDEX_FILE",), ("GIT_COMMON_DIR",))
# A fixture line the private data check cannot read as a request and an answer
PLANTED_FIXTURE_NOT_HEX = "request answer\n"
# The address of the planted stove in the frames of the planted fixtures
PLANTED_STOVE_ADDRESS = 1
# The planted table file of the private data check, then the registers the check must read from it
PLANTED_TABLE_FILE = ("constexpr BusProfile BUS_PROFILE = {\n    .board_info = {\n"
                      "        .ip_address_register = 0x1A04,\n        .ssid_register = 0x1B20,\n"
                      "        .ssid_register_count = 10,\n    },\n"
                      "    .password_registers = {RegisterKind::INPUT_REGISTER, 0x0C3E, 3},\n};\n")
PLANTED_BOARD_INFO_REGISTERS = (0x1A04, 0x1B20, 10)
PLANTED_PASSWORD_REGISTERS = [(0x04, 0x0C3E), (0x04, 0x0C3F), (0x04, 0x0C40)]
# Changes of the planted table file: each leaves a table file the private data check must stop at
PLANTED_TABLE_FILE_STOPS = {
    "ssid_register_count_in_hex": ("= 10,", "= 0x0A,"),
    "ssid_register_count_in_binary": ("= 10,", "= 0b1010,"),
    "ssid_register_count_as_a_sum": ("= 10,", "= 9 + 1,"),
    "ssid_register_as_a_sum": ("= 0x1B20,", "= 0x1B20 + 1,"),
    "ip_address_register_as_a_sum": ("= 0x1A04,", "= 0x1A04 + 1,"),
    "no_ssid_register": ("        .ssid_register = 0x1B20,\n", ""),
    "no_password_registers": ("    .password_registers = {RegisterKind::INPUT_REGISTER, 0x0C3E, 3},\n", ""),
}

# The API key and OTA lines every example needs; added after a planted example that has no such top-level key
API_LINES = "api:\n  encryption:\n    key: !secret api_encryption_key\n"
OTA_LINES = "ota:\n  - platform: esphome\n    encryption:\n"
# The release line of the examples, as the check lets it stand
RELEASE_LINES = ("external_components:\n  - source: github://marco-igomes/esphome-ceza-modbus@v0.2.0\n"
                 "    components: [ceza_modbus]\n")
# The tags that bring a part from another file
FILE_TAGS = ("include", "include_dir_list", "include_dir_merge_list", "include_dir_named", "include_dir_merge_named")
# The addresses ESPHome itself sets for `esp32: framework: source:` and `platform_version:` on the PlatformIO toolchain
ESPHOME_SOURCE_ADDRESS = ("pioarduino/framework-espidf@https://github.com/pioarduino/esp-idf/releases/download/v6.1.1/"
                          "esp-idf-v6.1.1.tar.xz")
ESPHOME_PLATFORM_ADDRESS = ("https://github.com/pioarduino/platform-espressif32/releases/download/61.04.00/"
                            "platform-espressif32.zip")


def with_api_and_ota(text: str) -> str:
    """`text` with API_LINES and OTA_LINES after it, each when the text has no such top-level key."""
    for key, lines in (("api", API_LINES), ("ota", OTA_LINES)):
        if not re.search(rf"^\ufeff?{key}\b", text, re.MULTILINE):
            text += lines
    return text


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
    "api_actions_at_another_indent": ("api:\n    encryption:\n      key: !secret api_key\n    actions:\n"
                                      "      - action: start\n"),
    "api_services": API_LINES + "  services:\n    - service: start\n",
    "api_actions_as_a_quoted_key": API_LINES + "  \"actions\":\n    - action: start\n",
    "api_actions_with_a_space_before_its_colon": API_LINES + "  actions :\n    - action: start\n",
    "api_actions_list_at_the_indent_of_its_key": API_LINES + "  actions:\n  - action: start\n",
    "api_without_a_key": "api:\n  port: 6053\n",
    "api_with_an_empty_key": "api:\n  encryption:\n    key: ''\n",
    "mqtt": "mqtt:\n  broker: broker.example\n",
    "web_server": "web_server:\n  port: 80\n",
    "zigbee": "zigbee:\n  router: true\n",
    "plain_start_as_a_code_name": button_lambda('ceza_modbus::send_on(ceza_modbus::codes::STOVE_POWER, "x");'),
    "plain_start_as_a_fraction": button_lambda('ceza_modbus::send_command("F000", 0.5f, "x");'),
    "alarm_command_as_a_code_name": button_lambda('ceza_modbus::send_command(ceza_modbus::codes::ALARM, 0, "x");'),
    "motor_run_as_text_d104": "switch:\n  - platform: template\n    restore_mode: DISABLED\n    turn_on_action:\n"
                              "      - lambda: 'ceza_modbus::send_on(\"D104\", \"x\");'\n",
    "burner_cleaning_as_a_code_name": "switch:\n  - platform: template\n    restore_mode: DISABLED\n"
                                      "    turn_on_action:\n"
                                      "      - lambda: 'ceza_modbus::send_on(codes::BURNER_CLEANING, \"x\");'\n",
    "api_actions_after_a_comment": "api: # the native API\n  encryption:\n    key: !secret api_encryption_key\n"
                                   "  actions:\n    - action: start\n",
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
    "setup_bus_in_an_example": button_lambda("ceza_modbus::setup_bus(id(device_uart_stove), false, true);"),
    "setup_stove_in_an_example": button_lambda("ceza_modbus::setup_stove(true, nullptr);"),
    "captive_portal": "captive_portal:\n",
    "captive_portal_after_a_listed_key": "logger:\ncaptive_portal:\n",
    "espnow": "espnow:\n",
    "packages": "packages:\n  base:\n    url: https://example.com/base\n",
    "merge_key": "<<: {web_server: {port: 80}}\n",
    "quoted_key": "\"web_server\":\n  port: 80\n",
    "flow_mapping": "{web_server: {port: 80}}\n",
    "line_without_a_colon": "web_server\n",
    "ota_web_server": "ota:\n  - platform: web_server\n",
    "ota_web_server_beside_esphome": OTA_LINES + "  - platform: web_server\n",
    "ota_http_request_as_a_mapping": "ota:\n  platform: http_request\n",
    "ota_without_a_platform": "ota: []\n",
    "ota_as_a_flow_list": "ota: [{platform: web_server}]\n",
    "ota_item_as_a_flow_mapping": "ota:\n  - {platform: web_server}\n",
    "ota_platform_as_a_quoted_key": "ota:\n  - \"platform\": web_server\n",
    "ota_platform_with_a_space_before_its_colon": "ota:\n  - platform : web_server\n",
    "ota_merge_key_in_the_esphome_item": OTA_LINES + "    <<: {platform: web_server}\n",
    "ota_item_without_a_platform": "ota:\n  - port: 3232\n",
    "ota_esphome_without_encryption": "ota:\n  - platform: esphome\n",
    "ota_esphome_as_a_mapping_without_encryption": "ota:\n  platform: esphome\n",
    **{f"tag_{tag}": f"logger: !{tag} logger.yaml\n" for tag in FILE_TAGS},
    "tag_env_var": "logger:\n  level: !env_var LOG_LEVEL\n",
    "secret_on_another_key": "logger:\n  level: !secret log_level\n",
    "secret_on_the_access_point": ("wifi:\n  ssid: !secret wifi_ssid\n  password: !secret wifi_password\n  ap:\n"
                                   "    password: !secret wifi_password\n"),
    "secret_on_a_quoted_wifi_key": "wifi:\n  \"ssid\": !secret wifi_ssid\n",
    "secret_after_text": "wifi:\n  ssid: x !secret wifi_ssid\n",
    "first_key_after_spaces": "  logger:\n",
    "includes": "esphome:\n  name: x\n  includes:\n    - extra.h\n",
    "includes_as_a_flow_list": "esphome:\n  includes: [extra.h]\n",
    "includes_c": "esphome:\n  includes_c:\n    - extra.c\n",
    "second_external_source": RELEASE_LINES + "  - source: github://someone/other@main\n",
    "external_source_as_a_mapping": "external_components:\n  - source:\n      type: git\n"
                                    "      url: https://example.com/other\n",
    "external_components_as_a_flow_list": "external_components: [{source: github://someone/other@main}]\n",
    "release_line_twice": RELEASE_LINES + RELEASE_LINES.removeprefix("external_components:\n"),
    "libraries": "esphome:\n  libraries:\n    - someone/somelib\n",
    **{f"platformio_options_{key}": f"esphome:\n  platformio_options:\n    {key}: someone/something\n"
       for key in STOVE_SAFETY.PLATFORMIO_FETCH_KEYS},
    "framework_components": "esp32:\n  framework:\n    components: [someone/somecomp^1.0.0]\n",
    "framework_source": "esp32:\n  framework:\n    source: https://example.com/x.zip\n",
    "framework_source_as_a_quoted_key": "esp32:\n  framework:\n    \"source\": https://example.com/x.zip\n",
    "framework_source_with_a_space_before_its_colon": "esp32:\n  framework:\n    source : https://example.com/x.zip\n",
    "framework_platform_version": "esp32:\n  framework:\n    platform_version: https://example.com/x.zip\n",
    "framework_platform_version_as_a_quoted_key": ("esp32:\n  framework:\n"
                                                   "    \"platform_version\": https://example.com/x.zip\n"),
    "framework_platform_version_with_a_space_before_its_colon": ("esp32:\n  framework:\n"
                                                                 "    platform_version : https://example.com/x.zip\n"),
}
# The planted files with two switches, and the line of the switch that breaks the rule
PLANTED_LINES = {"switch_before_a_good_one": 2, "switch_after_a_good_one": 4}
# Planted files and the problem each gives, with the line of the key or platform
PLANTED_MESSAGES = {
    "captive_portal_after_a_listed_key": "examples/device.yaml:2: captive_portal is not a key an example may hold",
    "ota_web_server_beside_esphome": "examples/device.yaml:4: under ota:, only platform: esphome, not web_server",
    "ota_without_a_platform": "examples/device.yaml:1: ota: without platform: esphome",
    "ota_item_as_a_flow_mapping": "examples/device.yaml:2: under ota:, only platform: esphome, not "
                                  "{platform: web_server}",
    "ota_item_without_a_platform": "examples/device.yaml:2: under ota:, only platform: esphome, not none",
    "ota_esphome_without_encryption": "examples/device.yaml:2: ota: platform esphome without encryption:",
    "api_without_a_key": "examples/device.yaml: api: without encryption: key",
    "tag_include": "examples/device.yaml:1: !include is not allowed in an example",
    "tag_env_var": "examples/device.yaml:2: !env_var is not allowed in an example",
    "secret_on_another_key": "examples/device.yaml:2: !secret is allowed only on the Wi-Fi ssid and password and "
                             "the API key",
    "includes": "examples/device.yaml:3: includes: is not allowed in an example",
    "second_external_source": "examples/device.yaml:4: under external_components:, only this repository's release",
    "release_line_twice": "examples/device.yaml:1: under external_components:, only this repository's release",
    "libraries": "examples/device.yaml:2: esphome: libraries: an example fetches no library",
    "platformio_options_lib_deps": "examples/device.yaml:3: esphome: platformio_options: lib_deps: an example "
                                   "fetches nothing through PlatformIO",
    "framework_components": "examples/device.yaml:3: esp32: framework: components: an example fetches no ESP-IDF "
                            "part",
    "framework_source": "examples/device.yaml:3: esp32: framework: source: an example uses ESPHome's own ESP-IDF",
    "framework_platform_version": "examples/device.yaml:3: esp32: framework: platform_version: an example uses "
                                  "ESPHome's own PlatformIO platform",
    "first_key_after_spaces": "examples/device.yaml:1: spaces before the first key: a top-level key starts its line",
}
# Planted files the check must pass: forms near a rule that break none
PLANTED_PASSES = {
    "member_in_a_comment": "# bus().read_only is set by setup_bus only\nsensor:\n  - platform: template\n"
                           "    lambda: 'return ceza_modbus::bus().request_count;'\n",
    "clear_alarm_button": "button:\n  - id: device_button_clear_alarm\n    platform: template\n    on_press:\n"
                          "      - lambda: 'ceza_modbus::send_clear_alarm(\"x\");'\n",
    "thermostat_change": button_lambda('ceza_modbus::send_climate_change(ceza_modbus::stove(), change, 5, "x");'),
    "component_switches_without_restore_mode": "switch:\n  - platform: ceza_modbus\n    stove:\n"
                                               "    pellet_loading:\n      name: Pellet loading\n",
    "component_climate_without_restore_mode": "climate:\n  - platform: ceza_modbus\n    name: None\n",
    "ota_esphome": OTA_LINES,
    "ota_esphome_as_a_mapping": "ota:\n  platform: esphome\n  encryption:\n",
    "ota_esphome_quoted_after_comments": "ota:  # firmware upload\n# the only one\n  - platform: \"esphome\"\n"
                                         "    encryption:\n",
    "wifi_secrets": "wifi:\n  ssid: !secret wifi_ssid\n  password: !secret wifi_password\n",
    "tag_words_in_a_lambda": "button:\n  - platform: template\n    on_press:\n      - lambda: |-\n"
                             "          // neither !secret nor !include x is YAML here\n",
    "release_line_with_comments": "external_components:\n  # this repository\n"
                                  + RELEASE_LINES.removeprefix("external_components:\n") + "\n",
    "fetch_keys_holding_nothing": "esphome:\n  name: x\n  includes: []\n  libraries: []\n  platformio_options:\n"
                                  "    board_build.flash_mode: dio\nesp32:\n  framework:\n    type: esp-idf\n"
                                  "    components: []\n",
    "script": "script:\n  - id: device_script_x\n    then:\n      - logger.log: x\n",
    "esp32_with_comments_and_deeper_keys": "esp32:  # the board\n  board: esp32dev\n  framework:  # ESP-IDF\n"
                                           "    type: esp-idf\n    sdkconfig_options:\n"
                                           "      CONFIG_FREERTOS_HZ: \"1000\"\n",
    "key_in_a_comment": "# captive_portal:\nlogger:\n",
    "secret_on_the_ota_key": OTA_LINES + "      key: !secret api_encryption_key\n",
    "wifi_networks_secrets": ("wifi:\n  networks:\n    - ssid: !secret wifi_ssid\n"
                              "      password: !secret wifi_password\n"),
    "framework_addresses_esphome_sets": (f"esp32:\n  framework:\n    source: \"{ESPHOME_SOURCE_ADDRESS}\"\n"
                                         f"    platform_version: {ESPHOME_PLATFORM_ADDRESS}\n"),
    "esp32_as_a_flow_mapping": "esp32: {board: esp32dev, framework: {type: esp-idf}}\n",
    "comment_before_the_first_key": "  # a comment\n\nlogger:\n",
}
CLEAN_EXAMPLE = (
    "switch:\n  - id: device_switch_stove\n    platform: template\n    restore_mode: DISABLED\n"
    "    turn_off_action:\n      - lambda: 'ceza_modbus::send_command(\"F000\", 0, \"x\");'\n"
    "  - id: device_switch_burner_cleaning\n    platform: template\n    restore_mode: DISABLED\n"
    "    entity_category: config\n"
    "    turn_on_action:\n      - lambda: 'ceza_modbus::send_on(codes::BURNER_CLEANING, \"x\");'\n"
    "  - platform: ceza_modbus\n    stove:\n"
    "climate:\n  - platform: template\n    restore_mode: NO_RESTORE\n" + API_LINES + OTA_LINES
)

# The API key and OTA lines as `esphome config` prints them
LOADED_API_AND_OTA = ("api:\n  encryption:\n    key: !secret 'api_encryption_key'\n  port: 6053\n"
                      "ota:\n  - platform: esphome\n    encryption:\n      key: !secret 'api_encryption_key'\n"
                      "    version: 2\n")
LOADED_FRAMEWORK = LOADED_API_AND_OTA + "esp32:\n  framework:\n    type: esp-idf\n"
# The one item `esphome config` prints under `external_components:` for an example's copy
LOADED_LOCAL_SOURCE = ("external_components:\n  - source:\n      path: ../components\n      type: local\n"
                       "    components:\n      - ceza_modbus\n    refresh: 1d\n")
LOADED_COMPONENTS = "    components:\n      - ceza_modbus\n"
LOADED_WIFI_NETWORKS = "wifi:\n  networks:\n    - ssid: !secret 'wifi_ssid'\n      password: !secret 'wifi_password'\n"
# Outputs of `esphome config` planted for the stove safety check: each breaks one rule once
PLANTED_LOADED_BREAKS = {
    "api_actions": LOADED_API_AND_OTA.replace("  port: 6053\n", "  actions:\n    - action: start\n"),
    "api_without_a_key": LOADED_API_AND_OTA.replace("  encryption:\n    key: !secret 'api_encryption_key'\n", ""),
    "ota_web_server": LOADED_API_AND_OTA + "  - platform: web_server\n",
    "ota_esphome_without_encryption": LOADED_API_AND_OTA.replace(
        "    encryption:\n      key: !secret 'api_encryption_key'\n", ""),
    "switch_restored": LOADED_API_AND_OTA + ("switch:\n  - platform: template\n    name: X\n"
                                             "    restore_mode: ALWAYS_ON\n"),
    "includes": LOADED_API_AND_OTA + "esphome:\n  name: x\n  includes:\n    - extra.h\n",
    "libraries": LOADED_API_AND_OTA + "esphome:\n  name: x\n  libraries:\n    - someone/somelib\n",
    "lib_deps": LOADED_API_AND_OTA + "esphome:\n  platformio_options:\n    lib_deps:\n      - someone/somelib\n",
    "framework_components": LOADED_API_AND_OTA + "esp32:\n  framework:\n    components:\n      - someone/somecomp\n",
    "framework_source": LOADED_FRAMEWORK + "    source: https://example.com/x.zip\n",
    "framework_source_with_a_release_path": (
        LOADED_FRAMEWORK + "    source: pioarduino/framework-espidf@https://github.com/pioarduino/esp-idf/releases/"
        "download/v5.5.1.x/../../../../../o/r/releases/download/t/esp-idf-v5.5.1.tar.xz\n"),
    "framework_source_with_the_package_name_only": (LOADED_FRAMEWORK + "    source: pioarduino/framework-espidf@"
                                                    "https://example.com/esp-idf.zip\n"),
    "framework_source_with_text_after_the_address": (LOADED_FRAMEWORK
                                                     + f"    source: {ESPHOME_SOURCE_ADDRESS}/../x.zip\n"),
    "framework_source_of_another_owner": LOADED_FRAMEWORK + "    source: " + ESPHOME_SOURCE_ADDRESS.replace(
        "github.com/pioarduino/esp-idf", "github.com/someone/esp-idf") + "\n",
    "framework_platform_version": LOADED_FRAMEWORK + "    platform_version: https://example.com/platform.zip\n",
    "framework_platform_version_of_another_owner": LOADED_FRAMEWORK + "    platform_version: " + (
        ESPHOME_PLATFORM_ADDRESS.replace("pioarduino/platform-espressif32", "someone/platform-espressif32")) + "\n",
    "framework_platform_version_holding_the_source_address": (LOADED_FRAMEWORK
                                                              + f"    platform_version: {ESPHOME_SOURCE_ADDRESS}\n"),
    "framework_platform_version_with_a_parent_folder": (
        LOADED_FRAMEWORK + "    platform_version: https://github.com/pioarduino/platform-espressif32/releases/"
        "download/../platform-espressif32.zip\n"),
    "secret_on_a_lambda": LOADED_API_AND_OTA + ("esphome:\n  name: x\n  on_boot:\n    - then:\n"
                                                "        - lambda: !secret 'boot_code'\n      priority: 600.0\n"),
    "secret_on_the_access_point": (LOADED_API_AND_OTA + LOADED_WIFI_NETWORKS
                                   + "  ap:\n    ssid: fallback\n    password: !secret 'wifi_password'\n"),
    "secret_as_a_key": LOADED_API_AND_OTA + "logger:\n  level: INFO\n  logs:\n    !secret 'wifi_ssid': ERROR\n",
    "secret_on_a_name": LOADED_API_AND_OTA + "esphome:\n  name: x\n  friendly_name: !secret 'wifi_ssid'\n",
    "second_external_source": (LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE + "  - source:\n      path: ../other\n"
                               "      type: local\n    components: all\n    refresh: 1d\n"),
    "external_source_from_git": LOADED_API_AND_OTA + ("external_components:\n  - source:\n"
                                                      "      url: https://github.com/someone/other\n      ref: main\n"
                                                      "      type: git\n" + LOADED_COMPONENTS + "    refresh: 1d\n"),
    "external_components_all": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE.replace(LOADED_COMPONENTS,
                                                                                "    components: all\n"),
    "external_component_of_another_name": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE.replace("- ceza_modbus", "- other"),
    "external_component_beside_another": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE.replace(
        LOADED_COMPONENTS, LOADED_COMPONENTS + "      - other\n"),
    "external_source_twice": (LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE
                              + LOADED_LOCAL_SOURCE.removeprefix("external_components:\n")),
}
# Planted outputs of `esphome config` and the line and problem each gives, after the output's path
PLANTED_LOADED_MESSAGES = {
    "framework_source": "13: esp32: framework: source: an example uses ESPHome's own ESP-IDF",
    "framework_platform_version": "13: esp32: framework: platform_version: an example uses ESPHome's own PlatformIO "
                                  "platform",
    "secret_on_a_lambda": "14: !secret is allowed only on the Wi-Fi ssid and password and the API key",
    "second_external_source": "20: under external_components:, only this repository's release",
    "external_source_twice": "11: under external_components:, only this repository's release",
}
# Outputs of `esphome config` the check must pass: the rules of the examples as written only do not apply
PLANTED_LOADED_PASSES = {
    "defaults": LOADED_API_AND_OTA + "esphome:\n  name: x\n  platformio_options: {}\n  includes: []\n"
                "  includes_c: []\n  libraries: []\nesp32:\n  framework:\n    type: esp-idf\n    components: []\n",
    "local_source": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE,
    "wifi_networks": LOADED_API_AND_OTA + LOADED_WIFI_NETWORKS,
    "framework_addresses_esphome_sets": (LOADED_FRAMEWORK + f"    platform_version: {ESPHOME_PLATFORM_ADDRESS}\n"
                                         f"    source: {ESPHOME_SOURCE_ADDRESS}\n"),
    "framework_addresses_of_a_release": (
        LOADED_FRAMEWORK + "    platform_version: https://github.com/pioarduino/platform-espressif32/releases/download/"
        "55.03.31-2/platform-espressif32.zip\n    source: pioarduino/framework-espidf@https://github.com/pioarduino/"
        "esp-idf/releases/download/v5.5.1/esp-idf-v5.5.1.tar.xz\n"),
    "framework_source_as_a_zip": (LOADED_FRAMEWORK + "    source: pioarduino/framework-espidf@https://github.com/"
                                  "pioarduino/esp-idf/releases/download/v5.1.2/esp-idf-v5.1.2.zip\n"),
    "framework_platform_version_of_dev": (LOADED_FRAMEWORK + "    platform_version: https://github.com/pioarduino/"
                                          "platform-espressif32.git#develop\n"),
    "local_source_path_over_lines": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE.replace(
        "      path: ../components\n", "      path: /home/someone/clones of\n        esphome-ceza-modbus/components\n"),
    "string_over_lines": (LOADED_FRAMEWORK + "    sdkconfig_options:\n      CONFIG_X: 'y\n\n"
                          "        source: https://example.com/x.zip\n\n        external_components:\n\n        z'\n"
                          "    version: 6.1.1\n"),
    "no_external_components": LOADED_API_AND_OTA + "logger:\n  level: INFO\n",
    "secret_text_in_a_lambda": LOADED_API_AND_OTA + ("button:\n  - platform: template\n    on_press:\n"
                                                     "      - lambda: !lambda |-\n"
                                                     "          // neither !secret nor !include x is YAML here\n"),
}

# The component's folder, which the stove safety check reads beside the examples
COMPONENT = TESTS.parent / "components" / "ceza_modbus"
# The file and the line of the call of setup_bus in the hub
SETUP_BUS_FILE = "ceza-modbus.cpp"
SETUP_BUS_LINE = "  setup_bus(this->uart_, this->read_only_, this->send_board_info_);\n"
SETUP_STOVE_LINE = "  setup_stove(this->allow_unknown_firmware_, publish_result);\n"
# The stove switch's start, in the switch class
STOVE_START_LINE = "    send_start(this->source_);\n"
TEXT_SENSOR_BASES = "public esphome::PollingComponent,\n                        public RefreshedEntity {"
SWITCH_SETUP = "  void setup() override {}\n"
BOOT_STATE_KEYS_LINE = "BOOT_STATE_KEYS = (CONF_RESTORE_MODE, CONF_INITIAL_STATE, CONF_RESTORE_STATE)"
PELLET_LOADING_ROW = '"name": "Pellet loading", "code": "D100", "icon": "mdi:grain", "entity_category": "config",'
# A new class that takes the stove's limits, its constructor's body to fill in
LIMITS_LISTENER_CLASS = ("class StoveCase : public LimitsListener {{\n public:\n"
                         "  explicit StoveCase(CezaModbus *hub) {{{}}}\n"
                         "  void apply_limits(const StoveLimits *limits) override {{}}\n}};\n")


def added_at_end(file_name: str, text: str) -> tuple[str, None, str]:
    """A change that adds `text` at the end of the component's file `file_name`."""
    return file_name, None, text


# Changes of the component's files the stove safety check must find, as (file, old text, new text), the old text
# None to add at the end: each breaks one rule once
PLANTED_COMPONENT_BREAKS = {
    "code_bus_write": added_at_end("button/stove-button.cpp", "void x() { bus().clear_alarm(0, nullptr); }\n"),
    "code_stove_send": added_at_end("button/stove-button.cpp", "void x() { stove().send({}); }\n"),
    "code_plain_start": added_at_end("button/stove-button.cpp", 'void x() { send_on("F000", "x"); }\n'),
    "code_alarm_command": added_at_end("button/stove-button.cpp", 'void x() { send_command("D012", 0, "x"); }\n'),
    "code_member": added_at_end("number/stove-number.cpp", "void x() { bus().read_only = false; }\n"),
    "code_member_through_a_pointer": added_at_end("ceza-modbus.cpp", "void x() { stove_pointer->transmit = 0; }\n"),
    "setup_bus_twice": (SETUP_BUS_FILE, SETUP_BUS_LINE, SETUP_BUS_LINE * 2),
    "setup_stove_in_an_entity": added_at_end("sensor/stove-sensor.cpp", "void x() { setup_stove(true, nullptr); }\n"),
    "setup_stove_missing": (SETUP_BUS_FILE, SETUP_STOVE_LINE, ""),
    "switch_restores_its_state": ("switch/stove-switch.h", SWITCH_SETUP,
                                  "  void setup() override { this->get_initial_state_with_restore_mode(); }\n"),
    "climate_holds_a_preference": added_at_end("climate/stove-climate.h", "esphome::ESPPreferenceObject preference;\n"),
    "polled_class_not_refreshed": ("text_sensor/stove-text-sensor.h", TEXT_SENSOR_BASES,
                                   "public esphome::PollingComponent {"),
    "stove_switch_on_without_send_start": ("switch/stove-switch.cpp", STOVE_START_LINE,
                                           "    send_on(this->code_, this->source_);\n"),
    "switch_boot_state_not_refused": ("switch/__init__.py", "                no_boot_state,\n", ""),
    "switch_initial_state_not_refused": ("switch/__init__.py", BOOT_STATE_KEYS_LINE,
                                         BOOT_STATE_KEYS_LINE.replace(" CONF_INITIAL_STATE,", "")),
    "switch_restore_state_not_refused": ("switch/__init__.py", BOOT_STATE_KEYS_LINE,
                                         BOOT_STATE_KEYS_LINE.replace(", CONF_RESTORE_STATE", "")),
    "switch_restores_by_default": ("switch/__init__.py", 'DEFAULT_RESTORE_MODE = "DISABLED"',
                                   'DEFAULT_RESTORE_MODE = "RESTORE_DEFAULT_OFF"'),
    "switch_inverted_not_refused": ("switch/__init__.py", "                    block_inverted=True,\n", ""),
    "switch_inverted_allowed": ("switch/__init__.py", "block_inverted=True,", "block_inverted=False,"),
    "pellet_loading_without_config": ("switch/__init__.py", PELLET_LOADING_ROW, PELLET_LOADING_ROW.replace(
        ' "entity_category": "config",', "")),
    "climate_names_a_restore": added_at_end("climate/__init__.py", 'RESTORE_MODE = "RESTORE"\n'),
    "number_sends_the_stove_power": ("number/__init__.py", '"write_codes": ["E001"]', '"write_codes": ["F000"]'),
    "switch_sends_the_stove_power": ("switch/__init__.py", '"code": "F004"', '"code": "F000"'),
    "select_sends_the_alarm": ("select/__init__.py", '"code": "F001"', '"code": "D012"'),
    "mode_select_options_swapped": ("select/__init__.py", '["manual", "automatic"]', '["automatic", "manual"]'),
    "climate_not_registered_for_limits": ("climate/stove-climate.cpp", "  hub->register_limits_listener(this);\n", ""),
    "number_not_registered_for_limits": ("number/stove-number.h", "    this->hub_->register_limits_listener(this);\n",
                                         ""),
    "new_limits_listener_not_registered": added_at_end("select/stove-select.h", LIMITS_LISTENER_CLASS.format("")),
}
# Changes of the component's files the stove safety check must pass: forms near a rule that break none
PLANTED_COMPONENT_PASSES = {
    "member_in_a_comment": added_at_end("number/stove-number.cpp", "// bus().read_only is set by setup_bus only\n"),
    "restore_in_a_climate_comment": added_at_end("climate/__init__.py", "# the thermostat restores nothing at boot\n"),
    "clear_alarm_helper": added_at_end("button/stove-button.cpp", 'void x() { send_clear_alarm("x"); }\n'),
    "own_setter_of_a_check_option": added_at_end("ceza-modbus.cpp", "void x() { this->read_only_ = true; }\n"),
    "limits_listener_registered_in_its_class": added_at_end(
        "select/stove-select.h", LIMITS_LISTENER_CLASS.format(" hub->register_limits_listener(this); ")),
}

CHECKOUT_LINE = "      - uses: actions/checkout@0000000000000000000000000000000000000000  # v1\n"
# Planted workflows of the workflow check: each holds one checkout that keeps the token
PLANTED_WORKFLOW_BREAKS = {
    "no_with": f"jobs:\n  a:\n    steps:\n{CHECKOUT_LINE}      - run: make\n",
    "persist_credentials_true": f"jobs:\n  a:\n    steps:\n{CHECKOUT_LINE}        with:\n"
                                "          persist-credentials: true\n",
    "in_the_next_step": f"jobs:\n  a:\n    steps:\n{CHECKOUT_LINE}      - uses: other@1\n        with:\n"
                        "          persist-credentials: false\n",
    "named_step": "jobs:\n  a:\n    steps:\n      - name: Checkout\n        uses: actions/checkout@1\n",
}
# Planted workflows the workflow check must pass
PLANTED_WORKFLOW_PASSES = {
    "with_a_comment": f"jobs:\n  a:\n    steps:\n{CHECKOUT_LINE}        with:\n"
                      "          persist-credentials: false  # no token left behind\n",
    "named_step": "jobs:\n  a:\n    steps:\n      - name: Checkout\n        uses: actions/checkout@1\n        with:\n"
                  "          fetch-depth: 0\n          persist-credentials: false\n",
}

# The example with the status LED
STATUS_LED_EXAMPLE = TESTS.parent / "examples" / "m5stack-atom-lite.yaml"
# The example's last line: scripts and intervals added after it go at the end of the file
LAST_LINE = "      - delay: 30s\n"
# The one action of device_script_show_when_connected
CONNECTED_ACTION_LINE = "            - light.turn_off: device_status_led\n"
# The action of the boot item, with the line before it: the link sensor runs the same action at the same indent
BOOT_ACTION = "      then:\n        - script.execute: device_script_show_status\n"
# The link sensor's action
LINK_ACTION = "      on_state:\n        - script.execute: device_script_show_status\n"
# The LED's id line, with the end of the line before it: the id is written deeper in the example's actions too
LED_ID_LINE = "\n    id: device_status_led\n"


def led_effect_action(effect: str, light_id: str = "device_status_led") -> str:
    """A script action that turns the light `light_id` on with `effect`."""
    return f"      - light.turn_on:\n          id: {light_id}\n          effect: {effect}\n"


def extra_led_script(effect: str) -> str:
    """A script added at the end of the example that turns another light on with `effect`."""
    return "  - id: device_script_test\n    then:\n" + led_effect_action(effect, "device_light_test")


def led_off_action(item_indent: int) -> str:
    """An action at `item_indent` that turns the LED off, in two lines so it is not CONNECTED_ACTION_LINE."""
    return f"{' ' * item_indent}- light.turn_off:\n{' ' * (item_indent + 4)}id: device_status_led\n"


def added_interval(action: str) -> tuple[str, str]:
    """A change that adds, after the example's last line, an interval that runs `action` every second."""
    return LAST_LINE, LAST_LINE + "interval:\n  - interval: 1s\n    then:\n" + action


# The end of "Blink blue", and of "Blink yellow" with the light
BLINK_BLUE_END = "            - state: false\n              duration: 250ms\n      - strobe:"
LIGHT_END = "              duration: 250ms\n\n# https://esphome.io/components/script/\nscript:"
# The end of device_script_show_status's lambda
SHOW_STATUS_END = "              id(device_script_show_when_connected).execute();\n            }\n          }\n"


# One change of the example per rule of the status LED check, as (old text, new text): each breaks it once
PLANTED_STATUS_LED_BREAKS = {
    "boot_priority": ("    - priority: 600", "    - priority: -100"),
    "boot_runs_another_script": (BOOT_ACTION, BOOT_ACTION.replace("show_status", "show_wifi_connected")),
    "connect_without_wait": ("script.wait:", "script.execute:"),
    "disconnect_without_stop": ("    - script.stop: device_script_show_wifi_connected\n", ""),
    "wifi_hooks_under_another_key": ("\nwifi:\n", "\nethernet:\n"),
    "link_change_shows_nothing": (LINK_ACTION, "      on_state: []\n"),
    "link_sensor_without_its_id": ("      id: device_binary_sensor_stove_connected\n", ""),
    "blinks_swapped": ('set_effect("Blink blue")', 'set_effect("Blink yellow")'),
    "blink_stopped_without_turn_on": ('turn_on().set_effect("none")', 'make_call().set_effect("none")'),
    "blue_not_steady": ("          blue: 100%\n          effect: none", "          blue: 50%\n          effect: none"),
    "thirty_seconds_queued": ("    mode: restart", "    mode: queued"),
    "turn_on_after_the_thirty_seconds": (LAST_LINE, LAST_LINE + "      - light.turn_on: device_status_led\n"),
    "connected_turns_the_led_on": (CONNECTED_ACTION_LINE, "            - light.turn_on: device_status_led\n"),
    "connected_starts_a_blink": (CONNECTED_ACTION_LINE, "            - light.turn_on:\n"
                                 "                id: device_status_led\n                effect: \"Blink yellow\"\n"),
    "effect_not_of_the_led": (LAST_LINE, LAST_LINE + extra_led_script('"Blink grey"')),
    "lambda_effect_not_of_the_led": (LAST_LINE, LAST_LINE + "  - id: device_script_test\n    then:\n"
                                     "      - lambda: |-\n"
                                     '          id(device_light_test).turn_on().set_effect("Blink grey").perform();\n'),
    "led_not_internal": ("    internal: true", "    internal: false"),
    "led_internal_commented_out": ("    internal: true", "    # internal: true"),
    "blink_blue_is_red": ("              red: 0%\n", "              red: 100%\n"),
    "blink_yellow_is_blue": ("              red: 100%\n              green: 100%\n              blue: 0%\n",
                             "              red: 0%\n              green: 0%\n              blue: 100%\n"),
    "channels_in_rgb_order": ("    channel_colors: GRB", "    channel_colors: RGB"),
    "blink_blue_never_off": (BLINK_BLUE_END, BLINK_BLUE_END.replace("state: false", "state: true")),
    "blink_yellow_never_dark": ("            - state: false\n" + LIGHT_END, "            - state: true\n" + LIGHT_END),
    "when_connected_without_wifi": ("              - wifi.connected:\n", ""),
    "when_connected_during_the_thirty_seconds": (
        "              - not:\n                  script.is_running: device_script_show_wifi_connected\n", ""),
    "when_connected_without_the_stove": ("              - lambda: 'return ceza_modbus::is_connected();'\n", ""),
    "show_when_connected_run_elsewhere": (LAST_LINE, LAST_LINE + "  - id: device_script_test\n"
                                          "    then:\n      - script.execute: device_script_show_when_connected\n"),
    "show_status_then_off": (SHOW_STATUS_END, SHOW_STATUS_END + led_off_action(6)),
    "when_connected_else_off": (CONNECTED_ACTION_LINE, CONNECTED_ACTION_LINE + "          else:\n"
                                + led_off_action(12)),
    "link_release_off": (LINK_ACTION, LINK_ACTION + "      on_release:\n" + led_off_action(8)),
    "second_boot_item_off": (BOOT_ACTION, BOOT_ACTION + "    - priority: -100\n      then:\n" + led_off_action(8)),
    "blink_blue_red_step": (BLINK_BLUE_END, BLINK_BLUE_END.replace(
        "      - strobe:", "            - state: true\n              red: 100%\n              duration: 250ms\n"
                           "      - strobe:")),
    "blink_yellow_dark_step": (LIGHT_END, LIGHT_END.replace(
        "\n\n", "\n            - state: false\n              duration: 1000ms\n\n")),
    "interval_turns_off": added_interval(led_off_action(6)),
    "interval_runs_show_when_connected": added_interval(
        "      - script.execute: device_script_show_when_connected\n"),
    "interval_shows_wifi_connected": added_interval("      - script.execute: device_script_show_wifi_connected\n"),
    "light_turn_on_turns_it_off": ("    channel_colors: GRB\n", "    channel_colors: GRB\n    on_turn_on:\n"
                                   "      - light.turn_off: device_status_led\n"),
    "partition_light_on_the_led": (LIGHT_END, LIGHT_END.replace(
        "\n\n", "\n  - platform: partition\n    name: \"LED\"\n    segments:\n      - id: device_status_led\n"
                "        from: 0\n        to: 0\n\n")),
}
# Changes of the example the status LED check must pass: forms near a rule that break none
PLANTED_STATUS_LED_PASSES = {
    "comment_changed": ("  # Wi-Fi first, then the stove link", "  # Another comment"),
    "effect_name_in_another_case": (LAST_LINE, LAST_LINE + extra_led_script('"blink yellow"')),
    "comment_after_the_led_id": (LED_ID_LINE, LED_ID_LINE.replace("led\n", "led # the RGB LED\n")),
}


def files_folder(folder: Path, files: dict[str, str]) -> Path:
    """A folder with each file of `files` at its path."""
    for relative, text in files.items():
        (folder / relative).parent.mkdir(parents=True, exist_ok=True)
        (folder / relative).write_text(text, encoding="utf-8")
    return folder


def git(folder: Path, *arguments: str) -> None:
    subprocess.run(["git", "-C", str(folder), *arguments], capture_output=True, check=True)


def new_git_repository(folder: Path) -> Path:
    """A new git repository in `folder` that reads no excludes file of the user."""
    git(folder, "init", "-q")
    git(folder, "config", "core.excludesFile", os.devnull)
    return folder


def planted_git_repository(folder: Path, files: dict[str, str]) -> Path:
    """A new git repository with the planted ignore rules, a filled examples/secrets.yaml, a Finder file, a stand-in
    for the private data check and `files`; nothing added to git."""
    files_folder(new_git_repository(folder), {".gitignore": PLANTED_GITIGNORE, "examples/secrets.yaml": PLANTED_SECRETS,
                                              CHECK_STAND_IN: "", **files})
    (folder / ".DS_Store").write_bytes(FINDER_FILE)
    return folder


def private_data_files(folder: Path) -> list[str]:
    """The files the private data check reads in `folder`, from the folder."""
    return [path.relative_to(folder).as_posix() for path in PRIVATE_DATA.folder_files(folder)]


def other_repository_variables(folder: Path) -> dict[str, str]:
    """The git variables that name a second planted repository in `folder`, which holds the stand-in and ignores
    .gitignore."""
    git(planted_git_repository(folder, {}), "add", CHECK_STAND_IN)
    (folder / ".git" / "info").mkdir(exist_ok=True)
    (folder / ".git" / "info" / "exclude").write_text(".gitignore\n", encoding="utf-8")
    return {"GIT_DIR": str(folder / ".git"), "GIT_WORK_TREE": str(folder),
            "GIT_INDEX_FILE": str(folder / ".git" / "index"), "GIT_COMMON_DIR": str(folder / ".git")}


def run_private_data_check(folder: Path) -> tuple[int, list[str]]:
    """The exit code and the output lines of a copy of the private data check, run at its stand-in's place in
    `folder`."""
    check = folder / CHECK_STAND_IN
    shutil.copyfile(TESTS / "check-private-data.py", check)
    run = subprocess.run([sys.executable, str(check)], capture_output=True, text=True)
    return run.returncode, run.stdout.splitlines()


def planted_exchange(function: int, first: int, data: bytes) -> tuple[bytes, bytes]:
    """A request of `function` for the registers of `data` from register `first`, and its answer, each with its
    checksum."""
    head = bytes([PLANTED_STOVE_ADDRESS, function, first >> 8, first & 0xFF, 0, len(data) // 2])
    if function == 0x10:
        request = head + bytes([len(data)]) + data
        answer = head
    else:
        request = head
        answer = bytes([PLANTED_STOVE_ADDRESS, function, len(data)]) + data
    return request + PRIVATE_DATA.crc(request), answer + PRIVATE_DATA.crc(answer)


def fixture_line(exchange: tuple[bytes, bytes]) -> str:
    return " ".join(frame.hex() for frame in exchange) + "\n"


def in_read_byte_order(numbers: tuple[int, int, int, int]) -> bytes:
    """The four numbers of an IP address as a read gives them: each register low byte first."""
    return bytes([numbers[1], numbers[0], numbers[3], numbers[2]])


def planted_fixtures() -> tuple[dict[str, tuple[str, str]], dict[str, str]]:
    """Planted fixture lines of the private data check, at the registers of its planted table file: the breaks,
    each with the one problem it holds, and the near misses."""
    ip_address_register, ssid_register, ssid_register_count = PLANTED_BOARD_INFO_REGISTERS
    password_registers = PLANTED_PASSWORD_REGISTERS
    password_function, password_register = password_registers[0]
    ssid_bytes = 2 * ssid_register_count
    register_after_ssid = ssid_register + ssid_register_count
    planted_ssid = b"Planted WiFi".ljust(ssid_bytes, b"\0")
    placeholder_ssid = b"Example WiFi".ljust(ssid_bytes, b"\0")
    request, answer = planted_exchange(0x03, ip_address_register, bytes(4))
    breaks = {
        "wrong_checksum": (fixture_line((request, answer[:-1] + bytes([answer[-1] ^ 0xFF]))),
                           "a frame with an invalid checksum"),
        "wrong_checksum_of_the_request": (fixture_line((request[:-1] + bytes([request[-1] ^ 0xFF]), answer)),
                                          "a frame with an invalid checksum"),
        "ip_address_outside_the_documentation_ranges": (
            fixture_line(planted_exchange(0x03, ip_address_register, in_read_byte_order((10, 0, 0, 5)))),
            "the board's IP address is not a documentation address"),
        "another_ssid": (fixture_line(planted_exchange(0x03, ssid_register, planted_ssid)),
                         "the Wi-Fi name is not the placeholder"),
        "another_ssid_in_a_write": (fixture_line(planted_exchange(0x10, ssid_register, planted_ssid)),
                                    "the Wi-Fi name is not the placeholder"),
        "byte_after_the_placeholder_ssid": (
            fixture_line(planted_exchange(0x03, ssid_register, placeholder_ssid[:-1] + b"P")),
            "the Wi-Fi name is not the placeholder"),
        "password_not_zero": (fixture_line(planted_exchange(password_function, password_register, bytes([0, 1]))),
                              "the technical menu's password is not zero"),
        "not_hex": (PLANTED_FIXTURE_NOT_HEX, "not a request and an answer in hex"),
        "write_in_the_byte_order_of_a_read": (
            fixture_line(planted_exchange(0x10, ip_address_register, in_read_byte_order((192, 0, 2, 10)))),
            "the board's IP address is not a documentation address"),
    }
    # Each exchange that holds part of the Wi-Fi name: its function, its first register and its count of registers
    parts_of_the_ssid = {
        "part_of_the_ssid": (0x03, ssid_register, ssid_register_count - 1),
        "part_of_the_ssid_in_a_write": (0x10, ssid_register, ssid_register_count - 1),
        "last_register_of_the_ssid": (0x03, register_after_ssid - 1, 1),
        "from_inside_the_ssid_past_its_end": (0x03, ssid_register + 1, ssid_register_count),
        "from_before_the_ssid_into_it": (0x03, ssid_register - 1, 2),
        "inside_the_ssid": (0x03, ssid_register + 1, 2),
    }
    for name, (function, first, count) in parts_of_the_ssid.items():
        breaks[name] = (fixture_line(planted_exchange(function, first, bytes(2 * count))),
                        "part of the Wi-Fi name's registers: cannot be checked")
    for index in range(len(password_registers)):
        data = bytearray(2 * len(password_registers))
        data[2 * index + 1] = 1
        breaks[f"only_password_register_{index}_not_zero"] = (
            fixture_line(planted_exchange(password_function, password_register, bytes(data))),
            "the technical menu's password is not zero")
    near_misses = {
        "zero_ip_address": fixture_line((request, answer)),
        "zero_password": fixture_line(planted_exchange(password_function, password_register,
                                                       bytes(2 * len(password_registers)))),
        "documentation_address_in_a_read": fixture_line(planted_exchange(0x03, ip_address_register,
                                                                         in_read_byte_order((192, 0, 2, 10)))),
        "documentation_address_in_a_write": fixture_line(planted_exchange(0x10, ip_address_register,
                                                                          bytes((192, 0, 2, 10)))),
        "placeholder_ssid": fixture_line(planted_exchange(0x03, ssid_register, placeholder_ssid)),
        "placeholder_ssid_in_a_write": fixture_line(planted_exchange(0x10, ssid_register, placeholder_ssid)),
        "empty_ssid": fixture_line(planted_exchange(0x03, ssid_register, bytes(ssid_bytes))),
        "read_just_before_the_ssid": fixture_line(planted_exchange(0x03, ssid_register - 1, bytes([0, 1]))),
        "read_just_after_the_ssid": fixture_line(planted_exchange(0x03, register_after_ssid, bytes([0, 1]))),
        "input_registers_at_the_ip_address": fixture_line(planted_exchange(0x04, ip_address_register,
                                                                           in_read_byte_order((10, 0, 0, 5)))),
        "holding_register_at_the_password": fixture_line(planted_exchange(0x03, password_register, bytes([0, 1]))),
        "blank_line": "\n" + fixture_line((request, answer)),
    }
    return breaks, near_misses


def private_data_check_with_planted_table(folder: Path, table: str = PLANTED_TABLE_FILE):
    """A new copy of the private data check that reads `folder`, with `table` as its only table file."""
    check = load_module("check-private-data")
    check.FOLDER = check.TABLES = files_folder(folder, {"ceza-planted-registers.h": table})
    return check


def planted_fixture_problems(folder: Path, text: str, table: str = PLANTED_TABLE_FILE) -> list[str]:
    """What the private data check finds in a fixture of `text` in `folder`, read with `table` as its table file."""
    check = private_data_check_with_planted_table(folder, table)
    return check.fixture_problems(files_folder(folder, {"poll-round.txt": text}) / "poll-round.txt")


def changed_once(text: str, change: tuple[str, str], what: str) -> str:
    """`text` with the old text of `change` replaced by its new text; the old text must be there once."""
    old, new = change
    if text.count(old) != 1:
        raise AssertionError(f"{what} holds {old!r} {text.count(old)} times, not once")
    return text.replace(old, new)


def status_led_folder(folder: Path, change: tuple[str, str] | None) -> Path:
    """A folder with the LED example, changed once when `change` is given."""
    example = STATUS_LED_EXAMPLE.read_text(encoding="utf-8")
    if change is not None:
        example = changed_once(example, change, "the example")
    return files_folder(folder, {"examples/m5stack-atom-lite.yaml": example})


def planted_folder(folder: Path, extra_file: str | None = None, extra_path: str = "examples/device.yaml",
                   component_change: tuple[str, str | None, str] | None = None, has_example: bool = True) -> Path:
    """A folder with a clean example, unless `has_example` is false, and the component's files; `extra_file` at
    `extra_path` when given, with the API key and OTA lines an example lacks, and the component's file changed once
    when `component_change` is given."""
    if has_example:
        files_folder(folder, {"examples/clean.yaml": CLEAN_EXAMPLE})
    component = folder / "components" / "ceza_modbus"
    shutil.copytree(COMPONENT, component, ignore=shutil.ignore_patterns("__pycache__"))
    if extra_file is not None:
        is_example = Path(extra_path).name not in STOVE_SAFETY.SECRETS_FILES
        files_folder(folder, {extra_path: with_api_and_ota(extra_file) if is_example else extra_file})
    if component_change is not None:
        file_name, old, new = component_change
        path = component / file_name
        text = path.read_text(encoding="utf-8")
        text = text + new if old is None else changed_once(text, (old, new), file_name)
        path.write_text(text, encoding="utf-8")
    return folder


class CheckTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        # Git gets no GIT_ variable of the caller, reads neither the user's nor the system's config, and finds no
        # repository above the temporary folder
        non_git_variables = {name: value for name, value in os.environ.items() if not name.startswith("GIT_")}
        environment = mock.patch.dict(os.environ, {**non_git_variables, **self.git_variables()}, clear=True)
        environment.start()
        self.addCleanup(environment.stop)

    def git_variables(self) -> dict[str, str]:
        """The GIT_ variables each test starts with."""
        return {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1",
                "GIT_CEILING_DIRECTORIES": str(Path(self.temporary.name).parent)}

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
                self.assertEqual(len(PRIVATE_DATA.text_problems(planted, folder)),
                                 PLANTED_PRIVATE_VALUE_COUNTS.get(file_name, 1))

    def test_passes_each_planted_near_miss(self):
        for file_name, text in PLANTED_PRIVATE_DATA_PASSES.items():
            with self.subTest(file_name):
                folder = self.folder(file_name.replace(".", "_"))
                planted = folder / file_name
                planted.write_text(text, encoding="utf-8")
                self.assertEqual(PRIVATE_DATA.text_problems(planted, folder), [])

    def test_reads_a_fixture_saved_with_a_byte_order_mark(self):
        text = "\N{BYTE ORDER MARK}# A planted fixture with no exchange\n"
        self.assertEqual(planted_fixture_problems(self.folder("fixture"), text), [])

    def test_reads_the_private_registers_of_a_table_file(self):
        check = private_data_check_with_planted_table(self.folder("table"))
        self.assertEqual(check.board_info_registers(), [PLANTED_BOARD_INFO_REGISTERS])
        self.assertEqual(check.password_registers(), PLANTED_PASSWORD_REGISTERS)

    def test_stops_at_a_table_file_it_cannot_read(self):
        breaks, _ = planted_fixtures()
        for name, change in PLANTED_TABLE_FILE_STOPS.items():
            with self.subTest(name):
                table = changed_once(PLANTED_TABLE_FILE, change, "the planted table file")
                with self.assertRaisesRegex(SystemExit, "the check cannot run"):
                    planted_fixture_problems(self.folder(name), breaks["another_ssid"][0], table)

    def test_stops_without_a_table_file(self):
        check = load_module("check-private-data")
        check.FOLDER = check.TABLES = self.folder("no_table")
        with self.assertRaisesRegex(SystemExit, "the check cannot run"):
            check.board_info_registers()

    def test_finds_each_planted_fixture_break(self):
        breaks, _ = planted_fixtures()
        for name, (line, problem) in breaks.items():
            with self.subTest(name):
                self.assertEqual(planted_fixture_problems(self.folder(name), line), [f"poll-round.txt:1: {problem}"])

    def test_passes_each_planted_fixture_near_miss(self):
        _, near_misses = planted_fixtures()
        for name, line in near_misses.items():
            with self.subTest(name):
                self.assertEqual(planted_fixture_problems(self.folder(name), line), [])

    def test_reads_every_line_of_a_fixture(self):
        breaks, near_misses = planted_fixtures()
        text = ("# A planted fixture\n\n" + near_misses["zero_ip_address"] + breaks["another_ssid"][0]
                + breaks["not_hex"][0] + breaks["password_not_zero"][0])
        self.assertEqual(planted_fixture_problems(self.folder("lines"), text),
                         [f"poll-round.txt:4: {breaks['another_ssid'][1]}", f"poll-round.txt:5: {breaks['not_hex'][1]}",
                          f"poll-round.txt:6: {breaks['password_not_zero'][1]}"])


@unittest.skipIf(shutil.which("git") is None, "no git: the private data check reads every file")
class PrivateDataPublishedFilesCheckTest(CheckTest):
    def test_leaves_out_the_files_git_ignores(self):
        folder = planted_git_repository(self.folder("ignored"),
                                        {"examples/device.yaml": "password: !secret wifi_password\n"})
        self.assertEqual(private_data_files(folder), [".gitignore", "examples/device.yaml", CHECK_STAND_IN])

    def test_passes_a_folder_with_no_private_value(self):
        folder = planted_git_repository(self.folder("clean"),
                                        {"examples/device.yaml": "password: !secret wifi_password\n"})
        self.assertEqual(run_private_data_check(folder), (0, ["3 files checked: no private-looking value"]))

    def test_finds_a_value_in_a_file_git_does_not_hold_yet(self):
        folder = planted_git_repository(self.folder("not_added"), {"examples/device.yaml": PLANTED_MAC_ADDRESS})
        self.assertEqual(run_private_data_check(folder),
                         (1, ["examples/device.yaml:1: a MAC address", "3 files checked: 1 to fix"]))

    def test_finds_a_value_on_disk_in_a_file_git_holds_clean(self):
        folder = planted_git_repository(self.folder("changed_on_disk"),
                                        {"examples/device.yaml": "password: !secret wifi_password\n"})
        git(folder, "add", "examples/device.yaml")
        (folder / "examples" / "device.yaml").write_text(PLANTED_MAC_ADDRESS, encoding="utf-8")
        self.assertEqual(run_private_data_check(folder),
                         (1, ["examples/device.yaml:1: a MAC address", "3 files checked: 1 to fix"]))

    def test_finds_a_value_in_an_ignored_file_added_to_git(self):
        folder = planted_git_repository(self.folder("added_anyway"), {})
        git(folder, "add", "--force", "examples/secrets.yaml")
        self.assertEqual(run_private_data_check(folder),
                         (1, ["examples/secrets.yaml:1: wifi_password is written out, not a !secret",
                              "3 files checked: 1 to fix"]))

    def test_finds_a_fixture_line_that_is_not_hex(self):
        folder = planted_git_repository(self.folder("fixture"), {"tests/fixtures/planted.txt": PLANTED_FIXTURE_NOT_HEX})
        self.assertEqual(run_private_data_check(folder),
                         (1, ["tests/fixtures/planted.txt:1: not a request and an answer in hex",
                              "3 files checked: 1 to fix"]))

    def test_leaves_out_a_file_git_holds_that_is_gone_from_the_folder(self):
        folder = planted_git_repository(self.folder("moved"), {"examples/old.yaml": "esphome:\n"})
        git(folder, "add", "examples/old.yaml")
        (folder / "examples" / "old.yaml").rename(folder / "examples" / "new.yaml")
        self.assertEqual(private_data_files(folder), [".gitignore", "examples/new.yaml", CHECK_STAND_IN])

    def test_lists_a_file_whose_name_is_not_utf_8(self):
        folder = planted_git_repository(self.folder("not_utf_8"), {})
        name = os.fsdecode(b"examples/\xff.yaml")
        try:
            (folder / name).write_text("esphome:\n", encoding="utf-8")
        except OSError as error:
            self.skipTest(f"this file system takes no such name: {error}")
        self.assertIn(name, private_data_files(folder))

    def test_reads_the_list_through_a_link_to_the_folder(self):
        folder = planted_git_repository(self.folder("linked"), {})
        link = Path(self.temporary.name) / "link"
        try:
            link.symlink_to(folder)
        except OSError as error:
            self.skipTest(f"cannot make a link here: {error}")
        self.assertEqual(private_data_files(link), [".gitignore", CHECK_STAND_IN])

    def test_reads_every_file_of_a_folder_inside_another_repository(self):
        outer = files_folder(new_git_repository(self.folder("outer")), {".gitignore": "*.yaml\n"})
        folder = files_folder(outer / "copy", {"examples/device.yaml": "password: planted\n", CHECK_STAND_IN: ""})
        self.assertEqual(run_private_data_check(folder),
                         (1, ["examples/device.yaml:1: password is written out, not a !secret",
                              "2 files checked: 1 to fix"]))

    def test_reads_every_file_when_git_ignores_this_check(self):
        folder = planted_git_repository(self.folder("check_ignored"), {})
        (folder / ".git" / "info").mkdir(exist_ok=True)
        (folder / ".git" / "info" / "exclude").write_text("tests/\n", encoding="utf-8")
        self.assertEqual(private_data_files(folder),
                         [".DS_Store", ".gitignore", "examples/secrets.yaml", CHECK_STAND_IN])

    def test_lists_the_folders_own_repository_when_git_variables_name_another(self):
        variables = other_repository_variables(self.folder("other_repository"))
        folder = planted_git_repository(self.folder("own_repository"), {})
        git(folder, "add", "--force", "examples/secrets.yaml")
        for names in GIT_VARIABLE_SETS:
            with self.subTest(names), mock.patch.dict(os.environ, {name: variables[name] for name in names}):
                self.assertEqual(private_data_files(folder), [".gitignore", "examples/secrets.yaml", CHECK_STAND_IN])

    def test_reads_every_file_of_a_folder_outside_git_when_a_git_variable_names_a_repository(self):
        variables = other_repository_variables(self.folder("other_repository"))
        folder = files_folder(self.folder("outside_git"), {".gitignore": PLANTED_GITIGNORE,
                                                           "examples/secrets.yaml": PLANTED_SECRETS,
                                                           CHECK_STAND_IN: ""})
        with mock.patch.dict(os.environ, {"GIT_DIR": variables["GIT_DIR"]}):
            self.assertEqual(private_data_files(folder), [".gitignore", "examples/secrets.yaml", CHECK_STAND_IN])

    def test_keeps_the_git_config_a_variable_names(self):
        folder = planted_git_repository(self.folder("user_config"), {"examples/device.yaml": "esphome:\n"})
        git(folder, "config", "--unset", "core.excludesFile")
        user = files_folder(self.folder("user"), {"ignore": "device.yaml\n"})
        git(user, "config", "--file", "config", "core.excludesFile", str(user / "ignore"))
        with mock.patch.dict(os.environ, {"GIT_CONFIG_GLOBAL": str(user / "config")}):
            self.assertEqual(private_data_files(folder), [".gitignore", CHECK_STAND_IN])

    def test_lists_a_conflicted_file_once(self):
        folder = planted_git_repository(self.folder("conflicted"), {"examples/device.yaml": "esphome:\n"})
        blob = subprocess.run(["git", "-C", str(folder), "hash-object", "-w", "examples/device.yaml"],
                              capture_output=True, check=True, text=True).stdout.strip()
        stages = "".join(f"100644 {blob} {stage}\texamples/device.yaml\n" for stage in (1, 2, 3))
        subprocess.run(["git", "-C", str(folder), "update-index", "--index-info"], input=stages,
                       capture_output=True, check=True, text=True)
        self.assertEqual(private_data_files(folder), [".gitignore", "examples/device.yaml", CHECK_STAND_IN])

    def test_leaves_out_a_new_repository_inside_the_folder(self):
        folder = planted_git_repository(self.folder("inner_repository"), {})
        (folder / "vendor").mkdir()
        files_folder(new_git_repository(folder / "vendor"), {"device.yaml": "esphome:\n"})
        self.assertEqual(private_data_files(folder), [".gitignore", CHECK_STAND_IN])

    def test_lists_without_the_config_the_callers_git_variables_set(self):
        folder = planted_git_repository(self.folder("config_variables"), {})
        ignore = files_folder(self.folder("caller_ignore"), {"ignore": ".gitignore\n"}) / "ignore"
        for variables in ({"GIT_CONFIG_PARAMETERS": f"'core.excludesfile'='{ignore}'"},
                          {"GIT_CONFIG_COUNT": "1", "GIT_CONFIG_KEY_0": "core.excludesFile",
                           "GIT_CONFIG_VALUE_0": str(ignore)}):
            with self.subTest(sorted(variables)), mock.patch.dict(os.environ, variables):
                self.assertEqual(private_data_files(folder), [".gitignore", CHECK_STAND_IN])

    def test_leaves_the_repository_the_callers_git_variables_name_as_it_is(self):
        callers_repository = files_folder(self.folder("callers_repository"), {"README.md": "planted\n"})
        git(callers_repository, "init", "-q")
        git(callers_repository, "add", "README.md")
        config, index = callers_repository / ".git" / "config", callers_repository / ".git" / "index"
        before = config.read_bytes(), index.read_bytes()
        inherited = mock.patch.dict(os.environ, {"GIT_DIR": str(callers_repository / ".git"),
                                                 "GIT_INDEX_FILE": str(index)})
        inherited.start()
        self.addCleanup(inherited.stop)
        # As when git starts the tests with these variables
        self.setUp()
        folder = planted_git_repository(self.folder("started_by_git"), {})
        git(folder, "add", "--force", "examples/secrets.yaml")
        self.assertEqual((config.read_bytes(), index.read_bytes()), before)
        self.assertEqual(private_data_files(folder), [".gitignore", "examples/secrets.yaml", CHECK_STAND_IN])


class CheckTestSetUpTest(CheckTest):
    def test_starts_with_no_git_variable_of_the_caller(self):
        self.assertEqual({name: value for name, value in os.environ.items() if name.startswith("GIT_")},
                         {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1",
                          "GIT_CEILING_DIRECTORIES": str(Path(self.temporary.name).parent)})


class PrivateDataEveryFileCheckTest(CheckTest):
    def test_reads_every_file_of_a_folder_outside_git(self):
        folder = files_folder(self.folder("outside_git"), {"examples/secrets.yaml": PLANTED_SECRETS,
                                                           "build/device.yaml": PLANTED_SECRETS,
                                                           "__pycache__/check.cpython-39.pyc": PLANTED_SECRETS})
        (folder / ".DS_Store").write_bytes(FINDER_FILE)
        self.assertEqual(private_data_files(folder), [".DS_Store", "examples/secrets.yaml"])

    def test_reads_every_file_without_git(self):
        folder = files_folder(self.folder("no_git"), {"examples/secrets.yaml": PLANTED_SECRETS})
        with mock.patch.dict(os.environ, {"PATH": str(self.folder("empty_path"))}):
            self.assertEqual(private_data_files(folder), ["examples/secrets.yaml"])

    def test_runs_without_git(self):
        folder = files_folder(self.folder("run_no_git"), {"examples/device.yaml": "password: planted\n",
                                                          CHECK_STAND_IN: ""})
        with mock.patch.dict(os.environ, {"PATH": str(self.folder("run_empty_path"))}):
            self.assertEqual(run_private_data_check(folder),
                             (1, ["examples/device.yaml:1: password is written out, not a !secret",
                                  "2 files checked: 1 to fix"]))


class StoveSafetyCheckTest(CheckTest):
    def test_passes_a_clean_folder(self):
        self.assertEqual(STOVE_SAFETY.problems(planted_folder(self.folder("clean"))), [])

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

    def test_names_the_key_or_the_platform_that_breaks_the_rule(self):
        for name, message in PLANTED_MESSAGES.items():
            with self.subTest(name):
                folder = planted_folder(self.folder(name), PLANTED_BREAKS[name])
                self.assertEqual(STOVE_SAFETY.problems(folder), [message])

    def test_leaves_out_the_secrets_files(self):
        for name in sorted(STOVE_SAFETY.SECRETS_FILES):
            with self.subTest(name):
                folder = planted_folder(self.folder(name), 'wifi_ssid: "x"\n', f"examples/{name}")
                self.assertEqual(STOVE_SAFETY.problems(folder), [])

    def test_finds_each_planted_break_of_the_component(self):
        for name, change in PLANTED_COMPONENT_BREAKS.items():
            with self.subTest(name):
                folder = planted_folder(self.folder(name), component_change=change)
                self.assertEqual(len(STOVE_SAFETY.problems(folder)), 1)

    def test_passes_each_planted_near_miss_of_the_component(self):
        for name, change in PLANTED_COMPONENT_PASSES.items():
            with self.subTest(name):
                folder = planted_folder(self.folder(name), component_change=change)
                self.assertEqual(STOVE_SAFETY.problems(folder), [])

    def test_stops_without_an_example(self):
        folder = planted_folder(self.folder("no_example"), has_example=False)
        with self.assertRaisesRegex(SystemExit, "the check cannot run"):
            STOVE_SAFETY.problems(folder)

    def test_stops_without_the_component(self):
        folder = files_folder(self.folder("no_component"), {"examples/clean.yaml": CLEAN_EXAMPLE})
        with self.assertRaisesRegex(SystemExit, "the check cannot run"):
            STOVE_SAFETY.problems(folder)

    def test_finds_each_planted_break_in_what_esphome_loads(self):
        for name, planted in PLANTED_LOADED_BREAKS.items():
            with self.subTest(name):
                folder = files_folder(self.folder(name), {"device.yaml.config": planted})
                self.assertEqual(len(STOVE_SAFETY.esphome_config_problems([folder / "device.yaml.config"])), 1)

    def test_passes_what_esphome_loads_from_each_planted_near_miss(self):
        for name, planted in PLANTED_LOADED_PASSES.items():
            with self.subTest(name):
                folder = files_folder(self.folder(name), {"device.yaml.config": planted})
                self.assertEqual(STOVE_SAFETY.esphome_config_problems([folder / "device.yaml.config"]), [])

    def test_names_the_line_esphome_loaded_that_breaks_the_rule(self):
        for name, message in PLANTED_LOADED_MESSAGES.items():
            with self.subTest(name):
                path = files_folder(self.folder(name), {"device.yaml.config": PLANTED_LOADED_BREAKS[name]})
                path /= "device.yaml.config"
                self.assertEqual(STOVE_SAFETY.esphome_config_problems([path]), [f"{path}:{message}"])

    def test_names_the_output_of_esphome_config_that_breaks_a_rule(self):
        folder = files_folder(self.folder("two_outputs"), {"clean.yaml.config": LOADED_API_AND_OTA,
                                                           "device.yaml.config": PLANTED_LOADED_BREAKS["api_actions"]})
        problems = STOVE_SAFETY.esphome_config_problems([folder / "clean.yaml.config", folder / "device.yaml.config"])
        self.assertEqual(problems, [f"{folder / 'device.yaml.config'}: api: actions: lets a client send commands"])

    def test_stops_on_an_output_of_esphome_config_that_is_missing_or_empty(self):
        folder = files_folder(self.folder("empty_output"), {"empty.yaml.config": ""})
        for path in (folder / "empty.yaml.config", folder / "missing.yaml.config"):
            with self.subTest(path.name), self.assertRaisesRegex(SystemExit, "the check cannot run"):
                STOVE_SAFETY.esphome_config_problems([path])


class WorkflowCheckTest(CheckTest):
    def test_passes_the_folder(self):
        self.assertEqual(WORKFLOWS.problems(), [])

    def test_finds_each_planted_break(self):
        for name, text in PLANTED_WORKFLOW_BREAKS.items():
            with self.subTest(name):
                folder = files_folder(self.folder(name), {f".github/workflows/{name}.yml": text})
                self.assertEqual(len(WORKFLOWS.problems(folder)), 1)

    def test_passes_each_planted_near_miss(self):
        for name, text in PLANTED_WORKFLOW_PASSES.items():
            with self.subTest(name):
                folder = files_folder(self.folder(name), {f".github/workflows/{name}.yml": text})
                self.assertEqual(WORKFLOWS.problems(folder), [])

    def test_stops_without_a_workflow(self):
        with self.assertRaisesRegex(SystemExit, "the check cannot run"):
            WORKFLOWS.problems(self.folder("empty"))


class StatusLedCheckTest(CheckTest):
    def test_passes_the_example(self):
        self.assertEqual(load_module("check-status-led").problems(status_led_folder(self.folder("clean"), None)), [])

    def test_finds_each_planted_break(self):
        for name, change in PLANTED_STATUS_LED_BREAKS.items():
            with self.subTest(name):
                folder = status_led_folder(self.folder(name), change)
                self.assertEqual(len(load_module("check-status-led").problems(folder)), 1)

    def test_passes_each_planted_near_miss(self):
        for name, change in PLANTED_STATUS_LED_PASSES.items():
            with self.subTest(name):
                folder = status_led_folder(self.folder(name), change)
                self.assertEqual(load_module("check-status-led").problems(folder), [])

    def test_skips_another_example(self):
        folder = status_led_folder(self.folder("another"), None)
        files_folder(folder, {"examples/another.yaml": "light:\n  - platform: binary\n    id: device_status_led\n"})
        self.assertEqual(load_module("check-status-led").problems(folder), [])

    def test_stops_without_the_example(self):
        with self.assertRaisesRegex(SystemExit, "the check cannot run"):
            load_module("check-status-led").problems(self.folder("no_example"))

    def test_stops_when_the_example_has_no_status_led(self):
        folder = status_led_folder(self.folder("no_led"), (LED_ID_LINE, LED_ID_LINE.replace("status_led", "led")))
        with self.assertRaisesRegex(SystemExit, "the check cannot run"):
            load_module("check-status-led").problems(folder)


class ReleaseLinesCheckTest(CheckTest):
    CHANGELOG = "# Changelog\n\n## v1.1.0 (date of the tag)\n\n## v1.0.0 (2026-01-01)\n"
    SOURCE_LINE = "  - source: github://marco-igomes/esphome-ceza-modbus@{}\n"
    GIT_SOURCE = "  - source:\n      type: git\n      url: https://github.com/{}\n      ref: {}\n    components: [x]\n"
    FLOW_SOURCE = "  - source: {{type: git, url: https://github.com/{}, ref: {}}}\n"

    def git_source(self, ref: str, repository: str = "marco-igomes/esphome-ceza-modbus") -> str:
        """A git source of `repository` at `ref`; its `ref:` is on line 4."""
        return self.GIT_SOURCE.format(repository, ref)

    def release_folder(self, name: str, release: str) -> Path:
        return files_folder(self.folder(name), {
            "CHANGELOG.md": self.CHANGELOG, "README.md": self.SOURCE_LINE.format("v1.1.0"),
            "docs/setup.md": self.git_source("v1.1.0"), "examples/device.yaml": self.SOURCE_LINE.format(release)})

    def test_passes_when_every_line_names_the_newest_release(self):
        self.assertEqual(load_module("check-release-lines").problems(self.release_folder("newest", "v1.1.0")), [])

    def test_finds_a_source_line_and_a_ref_of_an_older_release(self):
        folder = self.release_folder("older", "v1.0.0")
        ref_above_url = ("  - source:\n      type: git\n      ref: 'v1.0.0'\n"
                         "      url: https://github.com/marco-igomes/esphome-ceza-modbus\n")
        files_folder(folder, {"docs/setup.md": self.git_source("v1.0.0"), "docs/other.md": ref_above_url})
        self.assertEqual(load_module("check-release-lines").problems(folder),
                         ["docs/other.md:3: names v1.0.0, not v1.1.0",
                          "docs/setup.md:4: names v1.0.0, not v1.1.0",
                          "examples/device.yaml:1: names v1.0.0, not v1.1.0"])

    def test_passes_the_newest_release_in_other_forms(self):
        pin = "github://marco-igomes/esphome-ceza-modbus@v1.1.0"
        plants = {
            "pin_in_backticks": {"docs/other.md": f"Pin `{pin}` in a device file.\n"},
            "pin_in_a_link": {"docs/other.md": f"See [the release]({pin}).\n"},
            "pin_in_quotes": {"examples/other.yaml": f"  - source: \"{pin}\"\n"},
            "quoted_ref": {"docs/other.md": self.git_source('"v1.1.0"')},
            "ref_of_another_repository": {"docs/other.md": self.git_source("v0.9.0", "someone/other")},
            "pre_release_heading": {"CHANGELOG.md": self.CHANGELOG.replace("## v1.1.0 ", "## v1.2.0-rc1 ", 1),
                                    "README.md": self.SOURCE_LINE.format("v1.2.0-rc1"),
                                    "docs/setup.md": self.git_source("v1.2.0-rc1"),
                                    "examples/device.yaml": self.SOURCE_LINE.format("v1.2.0-rc1")},
            "pin_before_a_full_stop": {"docs/other.md": f"Pin {pin}.\n"},
            "pin_in_a_flow_mapping": {"examples/other.yaml": f"  - {{source: {pin}}}\n"},
            "ref_in_a_flow_mapping": {"docs/other.md": self.FLOW_SOURCE.format("marco-igomes/esphome-ceza-modbus",
                                                                               "v1.1.0")},
        }
        for name, files in plants.items():
            with self.subTest(name):
                folder = files_folder(self.release_folder(name, "v1.1.0"), files)
                self.assertEqual(load_module("check-release-lines").problems(folder), [])

    def test_finds_an_older_release_in_other_forms(self):
        url = "      url: https://github.com/marco-igomes/esphome-ceza-modbus\n"
        source = "  - source:\n      type: git\n"
        plants = {
            "blank_line_before_the_ref": source + url + "\n      ref: v1.0.0\n",
            "comment_before_the_ref": source + url + "# the release\n      ref: v1.0.0\n",
            "url_as_the_first_key_of_an_item": "  - url: https://github.com/marco-igomes/esphome-ceza-modbus\n"
                                               "    ref: v1.0.0\n",
            "owner_in_another_case": source + url.replace("marco-igomes", "Marco-Igomes") + "      ref: v1.0.0\n",
            "two_spaces_after_the_ref_key": source + url + "      ref:  v1.0.0\n",
            "a_tab_after_the_ref_key": source + url + "      ref:\tv1.0.0\n",
            "two_spaces_after_the_url_key": source + url.replace("url: ", "url:  ") + "      ref: v1.0.0\n",
            "ref_without_a_url": source + "      ref: v1.0.0\n",
            "ref_in_a_flow_mapping": self.FLOW_SOURCE.format("marco-igomes/esphome-ceza-modbus", "v1.0.0"),
            "source_line_in_another_case": self.SOURCE_LINE.format("v1.0.0").replace("marco-igomes", "Marco-Igomes"),
        }
        for name, text in plants.items():
            with self.subTest(name):
                folder = files_folder(self.release_folder(name, "v1.1.0"), {"docs/other.md": text})
                problems = load_module("check-release-lines").problems(folder)
                self.assertEqual([problem.split(": ", 1)[1] for problem in problems], ["names v1.0.0, not v1.1.0"])

    def test_reads_each_git_source_by_its_own_mapping(self):
        components = "    components: [x]\n"
        text = ("external_components:\n" + self.git_source("v0.9.0", "someone/other").replace(components, "")
                + self.git_source("v1.0.0").replace(components, "")
                + "  - source:\n      type: git\n      ref: v0.8.0\n      options:\n"
                  "        url: https://github.com/someone/other\n"
                + self.SOURCE_LINE.format("v0.7.0")
                + "  - source:\n      type: git\n      ref: v0.6.0\n      options:\n"
                  "      - url: https://github.com/someone/other\n")
        folder = files_folder(self.release_folder("two_sources", "v1.1.0"), {"docs/other.md": text})
        self.assertEqual(load_module("check-release-lines").problems(folder),
                         ["docs/other.md:9: names v1.0.0, not v1.1.0", "docs/other.md:12: names v0.8.0, not v1.1.0",
                          "docs/other.md:15: names v0.7.0, not v1.1.0", "docs/other.md:18: names v0.6.0, not v1.1.0"])

    def assert_stops(self, folder: Path, reason: str):
        """The release check stops with exit 2 and prints `reason`."""
        with self.assertRaises(SystemExit) as stop, \
                mock.patch.object(sys, "stderr", new_callable=io.StringIO) as stderr:
            load_module("check-release-lines").problems(folder)
        self.assertEqual(stop.exception.code, 2)
        self.assertIn(f"{reason}: the check cannot run", stderr.getvalue())

    def test_stops_without_a_release_heading(self):
        self.assert_stops(files_folder(self.folder("no_heading"), {"CHANGELOG.md": "# Changelog\n"}),
                          "no release heading in CHANGELOG.md")

    def test_stops_without_a_changelog(self):
        self.assert_stops(files_folder(self.folder("no_changelog"), {"README.md": self.SOURCE_LINE.format("v1.1.0")}),
                          "no CHANGELOG.md found")

    def test_stops_when_no_line_names_a_release(self):
        folder = files_folder(self.folder("no_release_line"), {"CHANGELOG.md": self.CHANGELOG, "README.md": "x\n"})
        self.assert_stops(folder, "no line names a release of marco-igomes/esphome-ceza-modbus")


class ExampleSourceTest(CheckTest):
    def test_refuses_an_example_that_does_not_name_the_release_once(self):
        release_line = "  - source: github://marco-igomes/esphome-ceza-modbus@v1.0.0\n"
        texts = {"none": "external_components:\n", "twice": f"external_components:\n{release_line * 2}"}
        for name, text in texts.items():
            with self.subTest(name), self.assertRaisesRegex(ValueError, "does not name the release source once"):
                load_module("example-source").with_local_source(text, Path("/components"), Path("/out"))

    def test_stops_without_the_secrets_file(self):
        example_source = load_module("example-source")
        out = Path(self.temporary.name) / "out"
        with mock.patch.object(example_source, "REPOSITORY", Path(self.temporary.name)), \
                mock.patch.object(example_source, "EXAMPLES", self.folder("examples")), \
                mock.patch.object(sys, "argv", ["example-source.py", "--out", str(out)]), \
                mock.patch.object(sys, "stderr", new_callable=io.StringIO) as stderr:
            self.assertEqual(example_source.main(), 2)
        self.assertIn("examples/secrets.yaml is missing", stderr.getvalue())
        self.assertFalse(out.exists())


if __name__ == "__main__":
    unittest.main()
