"""Tests of the check-*.py scripts of script/: each finds every planted break once and passes the files near a rule.
Also the two refusals of example-source.py, what what-changed.py counts as code, and each case jobs-passed.py lets
the closing job of the workflow pass or fail.

Run with `python3 checks-tests.py`; `make checks` runs it after the checks.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPOSITORY = Path(__file__).resolve().parents[2]
SCRIPTS = REPOSITORY / "script"


def load_module(name: str):
    """Loads `script/<name>.py` as a module."""
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), SCRIPTS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    # A dataclass looks its module up in sys.modules
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def boot_step(step: str) -> str:
    """An example that runs `step` at boot."""
    return f"esphome:\n  name: x\n  on_boot:\n    - {step}\n"


def boot_lambda(code: str) -> str:
    """An example that runs `code` at boot as a one-line lambda."""
    return boot_step(f"lambda: '{code}'")


def status_script(lambda_text: str) -> str:
    """A script whose one step is `lambda_text`, as a `|-` block."""
    return ("script:\n  - id: device_script_show_status\n    then:\n      - lambda: |-\n"
            + "".join(f"          {line}\n" for line in lambda_text.split("\n")))


STOVE_SAFETY = load_module("check-stove-safety")
WORKFLOWS = load_module("check-workflows")
PRIVATE_DATA = load_module("check-private-data")
HEADER_TABLES = load_module("check-header-tables")
CHANGELOG_CHECK = load_module("check-changelog")
JOBS_PASSED = load_module("jobs-passed")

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
PLANTED_TABLE_FILE = ("inline constexpr BusProfile BUS_PROFILE = {\n    .board_info = {\n"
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


# The status script of the Atom Lite example, as the check's list holds it
STATUS_SCRIPT_LAMBDA = next(text for text in STOVE_SAFETY.EXAMPLE_LAMBDAS if "Blink yellow" in text)
# The one-line lambda the check's list holds
LISTED_LAMBDA = "return ceza_modbus::is_connected();"


def with_api_and_ota(text: str) -> str:
    """`text` with API_LINES and OTA_LINES after it, each when the text has no such top-level key."""
    for key, lines in (("api", API_LINES), ("ota", OTA_LINES)):
        if not re.search(rf"^\ufeff?{key}\b", text, re.MULTILINE):
            text += lines
    return text


# Planted files of the stove safety check: each breaks one rule once
PLANTED_BREAKS = {
    "switch_with_name_first": "switch:\n  - name: X\n    platform: template\n",
    "switch_after_a_byte_order_mark": "\N{BYTE ORDER MARK}switch:\n  - platform: template\n",
    "climate_in_an_example": "climate:\n  - platform: thermostat\n    restore_mode: RESTORE_DEFAULT_OFF\n",
    "uart_button": "button:\n  - platform: uart\n    uart_id: device_uart_stove\n    data: [0x01, 0x06]\n",
    "uart_switch": ("switch:\n  - platform: uart\n    uart_id: device_uart_stove\n    data: [0x01, 0x06]\n"
                    "    restore_mode: DISABLED\n"),
    "template_switch_that_restores_nothing": "switch:\n  - platform: template\n    restore_mode: DISABLED\n",
    "template_sensor": "sensor:\n  - platform: template\n",
    "time_from_home_assistant": "time:\n  - platform: homeassistant\n",
    "light_of_another_platform": "light:\n  - platform: binary\n",
    "switch_as_a_flow_list": "switch: [{platform: template}]\n",
    "sensor_without_an_item": "sensor: []\n",
    "platform_under_uart": "uart:\n  - id: device_uart_stove\n    platform: other\n",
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
    "api_actions_after_a_comment": "api: # the native API\n  encryption:\n    key: !secret api_encryption_key\n"
                                   "  actions:\n    - action: start\n",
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
    "ota_esphome_quoted_without_encryption": "ota:\n  - platform: \"esphome\"\n",
    "ota_esphome_as_a_mapping_without_encryption": "ota:\n  platform: esphome\n",
    "ota_platform_twice_without_encryption": "ota:\n  - platform: esphome\n    platform: esphome\n",
    "ota_web_server_in_the_esphome_item": "ota:\n  - platform: esphome\n    platform: web_server\n",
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
    "platformio_options_lib_deps": "esphome:\n  platformio_options:\n    lib_deps: someone/something\n",
    "platformio_options_build_flags": "esphome:\n  platformio_options:\n    build_flags: -DX=1\n",
    "build_flags": "esphome:\n  build_flags:\n    - -DX=1\n",
    "environment_variables": "esphome:\n  environment_variables:\n    PLATFORMIO_BUILD_FLAGS: -DX=1\n",
    "framework_components": "esp32:\n  framework:\n    components: [someone/somecomp^1.0.0]\n",
    "framework_source": "esp32:\n  framework:\n    source: https://example.com/x.zip\n",
    "framework_source_as_a_quoted_key": "esp32:\n  framework:\n    \"source\": https://example.com/x.zip\n",
    "framework_source_with_a_space_before_its_colon": "esp32:\n  framework:\n    source : https://example.com/x.zip\n",
    "framework_platform_version": "esp32:\n  framework:\n    platform_version: https://example.com/x.zip\n",
    "framework_platform_version_as_a_quoted_key": ("esp32:\n  framework:\n"
                                                   "    \"platform_version\": https://example.com/x.zip\n"),
    "framework_platform_version_with_a_space_before_its_colon": ("esp32:\n  framework:\n"
                                                                 "    platform_version : https://example.com/x.zip\n"),
    "switch_turn_on_at_connect": "wifi:\n  on_connect:\n    - switch.turn_on: x\n",
    "button_press_at_client_connect": API_LINES + "  on_client_connected:\n    - button.press: x\n",
    "climate_control_at_boot": "esphome:\n  name: x\n  on_boot:\n    - climate.control:\n        mode: HEAT\n",
    "number_set_on_time": ("time:\n  - platform: sntp\n    on_time:\n      - seconds: 0\n        then:\n"
                           "          - number.set:\n              value: 1\n"),
    "select_set_in_a_script": ("script:\n  - id: device_script_x\n    then:\n      - select.set:\n"
                               "          option: manual\n"),
    "uart_write_at_connect": "wifi:\n  on_connect:\n    - uart.write: [0x01, 0x06]\n",
    "command_key_as_a_quoted_key": "wifi:\n  on_connect:\n    - \"switch.turn_on\": x\n",
    "command_key_in_a_flow_list": "wifi:\n  on_connect: [{switch.turn_on: x}]\n",
    "condition_of_a_switch": ("wifi:\n  on_connect:\n    - if:\n        condition:\n          switch.is_on: x\n"
                              "        then:\n          - delay: 1s\n"),
    "log_tag_of_a_domain": "logger:\n  logs:\n    switch.template: WARN\n",
    "log_tag_with_a_dot": "logger:\n  logs:\n    ceza_modbus.bus: DEBUG\n",
    "key_with_another_character": "logger:\n  logs:\n    switch.gpio-fast: WARN\n",
    "homeassistant_action_at_boot": boot_step("homeassistant.action:\n        action: switch.turn_on"),
    "homeassistant_service_at_boot": boot_step("homeassistant.service:\n        service: switch.turn_on"),
    "logger_log_at_boot": boot_step("logger.log: x"),
    "text_set_at_boot": boot_step("text.set:\n        id: device_text_x\n        value: x"),
    "action_key_as_a_quoted_key": boot_step('"homeassistant.action": x'),
    "action_key_with_a_space_before_its_colon": boot_step("homeassistant.action : x"),
    "action_key_in_a_flow_mapping": boot_step("{homeassistant.action: {action: x}}"),
    "action_key_in_a_flow_list": boot_step("[switch.turn_on: x]"),
    "action_key_second_in_a_flow_mapping": boot_step("{delay: 1s, switch.turn_on: x}"),
    "quoted_action_key_in_a_flow_mapping": boot_step('{"switch.turn_on": x}'),
    "top_level_key_with_a_dot": "switch.turn_on: x\n",
    "lambda_by_a_made_up_variable": boot_lambda("ceza_modbus_stoveswitch_id->turn_on();"),
    "lambda_uart_write_bytes": boot_lambda('uart_write_bytes(UART_NUM_1, "\\x01", 1);'),
    "lambda_uart_device": boot_lambda("uart::UARTDevice device(&id(device_uart_stove)); device.write(1);"),
    "lambda_set_read_only": boot_lambda("id(device_ceza_modbus).set_read_only(false);"),
    "listed_lambda_with_a_sign_changed": boot_lambda("return !ceza_modbus::is_connected();"),
    "status_script_with_a_line_changed": status_script(STATUS_SCRIPT_LAMBDA.replace("Blink yellow", "Blink blue")),
    "listed_lambda_with_a_line_below": boot_step(f"lambda: {LISTED_LAMBDA}\n        return true;"),
    "lambda_in_a_flow_mapping": boot_step("if: {condition: {lambda: 'return true;'}, then: [{delay: 1s}]}"),
    "quoted_lambda_key_in_a_flow_mapping": boot_step("{\"lambda\": 'return true;'}"),
    "lambda_tag_on_a_delay": boot_step("delay: !lambda 'return 1000;'"),
    "lambda_tag_in_a_flow_mapping": boot_step("{delay: !lambda 'return 1000;'}"),
    "script_parameter": ("script:\n  - id: device_script_x\n    parameters:\n      wait_ms: int\n    then:\n"
                         "      - delay: 1s\n"),
    "script_as_a_mapping_with_a_parameter": ("script:\n  id: device_script_x\n  parameters:\n    wait_ms: int\n"
                                             "  then:\n    - delay: 1s\n"),
}
# Planted files and the problem each gives, with the line of the key or platform
PLANTED_MESSAGES = {
    "captive_portal_after_a_listed_key": "examples/device.yaml:2: captive_portal is not a key an example may hold",
    "ota_web_server_beside_esphome": "examples/device.yaml:4: under ota:, only platform: esphome, not web_server",
    "ota_without_a_platform": "examples/device.yaml:1: ota: without platform: esphome",
    "ota_item_as_a_flow_mapping": "examples/device.yaml:2: under ota:, only platform: esphome, not "
                                  "{platform: web_server}",
    "ota_item_without_a_platform": "examples/device.yaml:2: under ota:, only platform: esphome, not none",
    "ota_esphome_without_encryption": "examples/device.yaml:2: ota: platform esphome without encryption:",
    "ota_esphome_quoted_without_encryption": "examples/device.yaml:2: ota: platform esphome without encryption:",
    "ota_platform_twice_without_encryption": "examples/device.yaml:2: ota: platform esphome without encryption:",
    "ota_web_server_in_the_esphome_item": "examples/device.yaml:3: under ota:, only platform: esphome, not web_server",
    "api_without_a_key": "examples/device.yaml: api: without encryption: key",
    "tag_include": "examples/device.yaml:1: !include is not allowed in an example",
    "tag_env_var": "examples/device.yaml:2: !env_var is not allowed in an example",
    "secret_on_another_key": "examples/device.yaml:2: !secret is allowed only on the Wi-Fi ssid and password and "
                             "the API key",
    "includes": "examples/device.yaml:3: includes: is not allowed in an example",
    "second_external_source": "examples/device.yaml:4: under external_components:, only this repository's release",
    "release_line_twice": "examples/device.yaml:1: under external_components:, only this repository's release",
    "libraries": "examples/device.yaml:2: esphome: libraries: an example fetches no library",
    "platformio_options_lib_deps": "examples/device.yaml:2: esphome: platformio_options: an example sets no "
                                   "PlatformIO option",
    "platformio_options_build_flags": "examples/device.yaml:2: esphome: platformio_options: an example sets no "
                                      "PlatformIO option",
    "build_flags": "examples/device.yaml:2: esphome: build_flags: an example sets no compiler flag",
    "environment_variables": "examples/device.yaml:2: esphome: environment_variables: an example sets no variable of "
                             "the build",
    "framework_components": "examples/device.yaml:3: esp32: framework: components: an example fetches no ESP-IDF "
                            "part",
    "framework_source": "examples/device.yaml:3: esp32: framework: source: an example uses ESPHome's own ESP-IDF",
    "framework_platform_version": "examples/device.yaml:3: esp32: framework: platform_version: an example uses "
                                  "ESPHome's own PlatformIO platform",
    "first_key_after_spaces": "examples/device.yaml:1: spaces before the first key: a top-level key starts its line",
    "switch_turn_on_at_connect": "examples/device.yaml:3: switch.turn_on is not a key an example may hold",
    "homeassistant_action_at_boot": "examples/device.yaml:4: homeassistant.action is not a key an example may hold",
    "uart_button": "examples/device.yaml:2: under button:, only platform: ceza_modbus, not uart",
    "time_from_home_assistant": "examples/device.yaml:2: under time:, only platform: sntp, not homeassistant",
    "sensor_without_an_item": "examples/device.yaml:1: sensor: without platform: ceza_modbus",
    "platform_under_uart": "examples/device.yaml:3: under uart:, an example holds no platform",
    "lambda_uart_write_bytes": "examples/device.yaml:4: not a lambda an example may hold: its text is not in "
                               "EXAMPLE_LAMBDAS",
    "script_parameter": "examples/device.yaml:3: script: parameters: an example's script takes no parameter",
}
# Planted files the check must pass: forms near a rule that break none
PLANTED_PASSES = {
    "component_switches_without_restore_mode": "switch:\n  - platform: ceza_modbus\n    stove:\n"
                                               "    pellet_loading:\n      name: Pellet loading\n",
    "component_climate_without_restore_mode": "climate:\n  - platform: ceza_modbus\n    name: None\n",
    "ota_esphome": OTA_LINES,
    "ota_esphome_as_a_mapping": "ota:\n  platform: esphome\n  encryption:\n",
    "ota_platform_twice": "ota:\n  - platform: esphome\n    platform: esphome\n    encryption:\n",
    "ota_esphome_quoted_after_comments": "ota:  # firmware upload\n# the only one\n  - platform: \"esphome\"\n"
                                         "    encryption:\n",
    "wifi_secrets": "wifi:\n  ssid: !secret wifi_ssid\n  password: !secret wifi_password\n",
    "tag_words_in_a_block_text": "esphome:\n  name: x\n  comment: |-\n"
                                 "    neither !secret nor !include x is a tag here\n",
    "release_line_with_comments": "external_components:\n  # this repository\n"
                                  + RELEASE_LINES.removeprefix("external_components:\n") + "\n",
    "fetch_keys_holding_nothing": "esphome:\n  name: x\n  includes: []\n  libraries: []\n  platformio_options: {}\n"
                                  "  build_flags: []\n  environment_variables: {}\nesp32:\n  framework:\n"
                                  "    type: esp-idf\n    components: []\n",
    "script": "script:\n  - id: device_script_x\n    then:\n      - delay: 1s\n",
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
    "each_listed_key": ("script:\n  - id: device_script_x\n    then:\n      - light.turn_on: device_status_led\n"
                        "      - light.turn_off: device_status_led\n      - script.execute: device_script_y\n"
                        "      - script.wait: device_script_y\n      - script.stop: device_script_y\n"
                        "      - if:\n          condition:\n            and:\n              - wifi.connected:\n"
                        "              - script.is_running: device_script_y\n"
                        f"              - lambda: '{LISTED_LAMBDA}'\n          then:\n            - delay: 1s\n"),
    "status_script": (status_script(STATUS_SCRIPT_LAMBDA)
                      + "  # another script\n  - id: device_script_x\n    then:\n      - delay: 1s\n"),
    "listed_lambda_in_a_clip_block": boot_step(f"lambda: |\n        {LISTED_LAMBDA}"),
    "listed_lambda_after_its_tag": boot_step(f"lambda: !lambda '{LISTED_LAMBDA}'"),
    "listed_lambda_with_spaces_at_its_ends": boot_lambda(f"  {LISTED_LAMBDA}  "),
    "listed_lambda_with_a_key_below_at_its_column": boot_step(f"lambda: '{LISTED_LAMBDA}'\n      priority: 600"),
    "listed_lambda_with_a_blank_line_after_it": boot_lambda(LISTED_LAMBDA) + "\n",
    "script_parameters_holding_nothing": ("script:\n  - id: device_script_x\n    parameters: {}\n    then:\n"
                                          "      - delay: 1s\n"),
    "id_on_a_stove_entity": "switch:\n  - platform: ceza_modbus\n    stove:\n      id: device_switch_stove\n",
    "id_on_a_sensor": ("binary_sensor:\n  - platform: ceza_modbus\n    stove_connected:\n"
                       "      id: device_binary_sensor_stove_connected\n"),
    "id_on_the_uart": "uart:\n  id: device_uart_stove\n  tx_pin: GPIO26\n  rx_pin: GPIO32\n  baud_rate: 9600\n",
    "address_in_a_value": ("esphome:\n  name: x\n"
                           "  comment: \"See https://esphome.io/components/switch.html: the switch page\"\n"),
}
CLEAN_EXAMPLE = (
    "switch:\n  - platform: ceza_modbus\n    stove:\n"
    "climate:\n  - platform: ceza_modbus\n    name: None\n"
    "light:\n  - platform: esp32_rmt_led_strip\n    id: device_status_led\n"
    "script:\n  - id: device_script_x\n    then:\n      - light.turn_on: device_status_led\n"
    f"      - if:\n          condition:\n            lambda: '{LISTED_LAMBDA}'\n"
    "          then:\n            - delay: 1s\n" + API_LINES + OTA_LINES
)

# The component's folder, which the stove safety check reads beside the examples
COMPONENT = REPOSITORY / "components" / "ceza_modbus"
# The file and the line of the call of setup_bus in the hub
SETUP_BUS_FILE = "ceza-modbus.cpp"
SETUP_BUS_LINE = "  setup_bus(this->uart_, this->read_only_, this->send_board_info_);\n"
SETUP_STOVE_LINE = ("  setup_stove(this->allow_unknown_firmware_, this->allow_stove_to_stay_on_during_alarm_, "
                    "publish_result);\n")
# The stove switch's start, in the switch class
STOVE_START_LINE = "    send_start(this->source_);\n"
TEXT_SENSOR_BASES = "public esphome::PollingComponent,\n                        public RefreshedEntity {"
SWITCH_SETUP = "  void setup() override {}\n"
BOOT_STATE_KEYS_LINE = "BOOT_STATE_KEYS = (CONF_RESTORE_MODE, CONF_INITIAL_STATE, CONF_RESTORE_STATE)"
PELLET_LOADING_ROW = '"name": "Pellet loading", "code": "D100", "icon": "mdi:grain", "entity_category": "config",'
BURNER_CLEANING_ROW = '"name": "Burner cleaning", "code": "D104", "icon": "mdi:broom", "entity_category": "config",'
# A new class that takes the stove's limits, its constructor's body to fill in
LIMITS_LISTENER_CLASS = ("class StoveCase : public LimitsListener {{\n public:\n"
                         "  explicit StoveCase(CezaModbus *hub) {{{}}}\n"
                         "  void apply_limits(const StoveLimits *limits) override {{}}\n}};\n")


def added_at_end(file_name: str, text: str) -> tuple[str, None, str]:
    """A change that adds `text` at the end of the component's file `file_name`."""
    return file_name, None, text


def button_code(code: str) -> tuple[str, None, str]:
    """A change that adds a function that runs `code` at the end of the button class's file."""
    return added_at_end("button/stove-button.cpp", f"void x() {{ {code} }}\n")


# Changes of the component's files the stove safety check must find, as (file, old text, new text), the old text
# None to add at the end: each breaks one rule once
PLANTED_COMPONENT_BREAKS = {
    "code_bus_write": added_at_end("button/stove-button.cpp", "void x() { bus().clear_alarm(0, nullptr); }\n"),
    "code_stove_send": added_at_end("button/stove-button.cpp", "void x() { stove().send({}); }\n"),
    "code_plain_start": added_at_end("button/stove-button.cpp", 'void x() { send_on("F000", "x"); }\n'),
    "code_alarm_command": added_at_end("button/stove-button.cpp", 'void x() { send_command("D012", 0, "x"); }\n'),
    "code_member": added_at_end("number/stove-number.cpp", "void x() { bus().read_only = false; }\n"),
    "code_member_through_a_pointer": added_at_end("ceza-modbus.cpp", "void x() { stove_pointer->transmit = 0; }\n"),
    "plain_start_as_a_number": button_code('send_command("F000", 1.0f, "x");'),
    "plain_start_as_a_code_name": button_code('send_on(codes::STOVE_POWER, "x");'),
    "plain_start_as_a_fraction": button_code('send_command("F000", 0.5f, "x");'),
    "plain_start_as_a_variable": button_code('send_command("F000", x, "x");'),
    "alarm_command_as_a_code_name": button_code('send_command(codes::ALARM, 0, "x");'),
    "bus_write_register_bits": button_code("bus().write_register_bits(0x0007, 1, 1, millis(), nullptr);"),
    "bus_write_registers": button_code("bus().write_registers(0x0008, {21}, millis(), nullptr);"),
    "bus_run_motor": button_code("bus().run_motor(5, true, millis(), nullptr);"),
    "bus_write_chrono_program": button_code("bus().write_chrono_program({}, millis(), nullptr);"),
    "bus_write_through_a_variable": button_code("auto &stove_bus = bus(); stove_bus.clear_alarm(millis(), nullptr);"),
    "member_through_a_pointer": button_code("(&bus())->read_only = false;"),
    # code_member plants read_only
    **{f"member_{member}": button_code(f"stove_or_bus.{member} = 0;")
       for member in STOVE_SAFETY.BOARD_CHECK_MEMBERS if member != "read_only"},
    "uart_write_array": button_code("this->uart_->write_array({1, 6});"),
    "uart_write_byte": button_code("this->uart_->write_byte(1);"),
    "uart_write_str": button_code('this->uart_->write_str("x");'),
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
    "burner_cleaning_without_config": ("switch/__init__.py", BURNER_CLEANING_ROW, BURNER_CLEANING_ROW.replace(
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
    "final_limits_listener_not_registered": added_at_end("select/stove-select.h", LIMITS_LISTENER_CLASS.replace(
        "class StoveCase :", "class StoveCase final :").format("")),
    "limits_listener_struct_not_registered": added_at_end("select/stove-select.h", LIMITS_LISTENER_CLASS.replace(
        "class StoveCase :", "struct StoveCase :").format("")),
    "limits_listener_by_its_namespace_not_registered": added_at_end(
        "select/stove-select.h",
        LIMITS_LISTENER_CLASS.replace("public LimitsListener", "public ceza_modbus::LimitsListener").format("")),
    "limits_listener_registered_in_a_later_class": added_at_end(
        "select/stove-select.h",
        LIMITS_LISTENER_CLASS.format("") + "class Later {\n  void x() { hub->register_limits_listener(this); }\n};\n"),
    "limits_listener_registered_in_a_comment": added_at_end(
        "select/stove-select.h", LIMITS_LISTENER_CLASS.format(" x();  // hub->register_limits_listener(this);\n ")),
}
# Changes of the component's files the stove safety check must pass: forms near a rule that break none
PLANTED_COMPONENT_PASSES = {
    "member_in_a_comment": added_at_end("number/stove-number.cpp", "// bus().read_only is set by setup_bus only\n"),
    "restore_in_a_climate_comment": added_at_end("climate/__init__.py", "# the thermostat restores nothing at boot\n"),
    "clear_alarm_helper": added_at_end("button/stove-button.cpp", 'void x() { send_clear_alarm("x"); }\n'),
    "stove_stop_as_a_number": button_code('send_command("F000", 0, "x");'),
    "thermostat_change": button_code('send_climate_change(stove(), change, 5, "x");'),
    "own_setter_of_a_check_option": added_at_end("ceza-modbus.cpp", "void x() { this->read_only_ = true; }\n"),
    "limits_listener_registered_in_its_class": added_at_end(
        "select/stove-select.h", LIMITS_LISTENER_CLASS.format(" hub->register_limits_listener(this); ")),
}

CHECKOUT_LINE = "      - uses: actions/checkout@0000000000000000000000000000000000000000  # v1\n"
# The start of a workflow with the jobs `a` and `b-2`, then its closing job up to its `needs:`
CLOSED_JOBS = ("on: push\njobs:\n  a:\n    name: A\n    steps:\n      - run: make\n\n  # A comment\n  b-2:\n"
               "    needs: a\n    steps:\n      - run: make\n\n  closing:\n    name: Everything passed\n")
# Planted workflows of the workflow check: each holds one checkout that keeps the token, or one closing job that
# leaves a job out
PLANTED_WORKFLOW_BREAKS = {
    "closing_job_needs_one_job_of_two": CLOSED_JOBS + "    needs: [a]\n    steps:\n      - run: make\n",
    "closing_job_lists_one_job_of_two": CLOSED_JOBS + "    needs:\n      - b-2\n    steps:\n      - run: make\n",
    "closing_job_with_no_needs": CLOSED_JOBS + "    steps:\n      - run: make\n",
    "closing_job_with_a_needs_of_one_step": CLOSED_JOBS + "    steps:\n      - run: make\n        needs: [a, b-2]\n",
    "closing_job_with_a_job_in_a_comment": CLOSED_JOBS + "    needs: [a]  # b-2\n",
    "closing_job_first": "jobs:\n  closing:\n    name: \"Everything passed\"\n    needs: a\n  a:\n    name: A\n"
                         "  b:\n    name: B\n",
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
    "closing_job_needs_each_job": CLOSED_JOBS + "    needs: [a, b-2]  # both\n    if: always()\n",
    "closing_job_lists_each_job": CLOSED_JOBS + "    needs:\n      - a\n      - b-2  # the second\n    if: always()\n",
    "closing_job_alone": "jobs:\n  closing:\n    name: Everything passed\n",
    "no_closing_job": "jobs:\n  a:\n    name: A\n  b:\n    name: Not passed yet\n    needs: a\n",
    "step_named_as_a_closing_job": "jobs:\n  a:\n    name: A\n  b:\n    name: B\n    steps:\n"
                                   "      - name: Everything passed\n        run: make\n",
    "key_after_the_jobs": CLOSED_JOBS + "    needs: [a, b-2]\n\nenv:\n  c:\n",
}

# Planted headers of the header table check: each holds one table, `TABLE`, that each source file gets a copy of
PLANTED_HEADER_BREAKS = {
    "array": "constexpr CodeRow TABLE[] = {{1}, {2}};\n",
    "array_of_numbers": "constexpr uint32_t TABLE[] = {1, 2};\n",
    "array_of_texts": "constexpr const char *TABLE[] = {\"D001\"};\n",
    "array_of_function_pointers": "constexpr bool (*TABLE[])(int) = {is_on};\n",
    "array_with_a_call_in_its_bound": "constexpr CodeRow TABLE[sizeof(OTHER)] = {};\n",
    "standard_array": "constexpr std::array<const char *, 6> TABLE = {};\n",
    "calls_in_template_arguments": "constexpr std::array<Handler<void(int)>, std::max(1, 2)> TABLE = {};\n",
    "struct": "constexpr BusProfile TABLE = {\n    .count = 1,\n};\n",
    "struct_without_an_equals_sign": "constexpr BusProfile TABLE{1};\n",
    "values_from_a_call": "constexpr auto TABLE = std::to_array<int>({1, 2});\n",
    "aligned": "alignas(4) constexpr uint8_t TABLE[] = {1};\n",
    "decltype": "constexpr decltype(OTHER) TABLE = {};\n",
    "with_its_struct": "struct Row {\n  int code;\n} constexpr TABLE = {1};\n",
    "const": "const CodeRow TABLE[] = {{1}};\n",
    "static": "static CodeRow TABLE[] = {{1}};\n",
    "static_inline": "static inline constexpr CodeRow TABLE[] = {{1}};\n",
    "indented": "  constexpr CodeRow TABLE[] = {{1}};\n",
    "on_two_lines": "constexpr CodeRow\n    TABLE[] = {{1}};\n",
    "in_an_unnamed_namespace": "namespace {\ninline constexpr CodeRow TABLE[] = {{1}};\n}\n",
    "in_a_namespace_in_an_unnamed_one": "namespace {\nnamespace a {\ninline constexpr CodeRow TABLE[] = {{1}};\n}\n}\n",
    "in_a_namespace_with_an_attribute": "namespace [[deprecated]] a {\nconstexpr CodeRow TABLE[] = {{1}};\n}\n",
    "in_an_extern_block": "extern \"C\" {\nconstexpr CodeRow TABLE[] = {{1}};\n}\n",
    "after_a_function": "inline int f() {\n  if (true) {\n    return 1;\n  }\n}\nconstexpr CodeRow TABLE[] = {{1}};\n",
    "after_a_class": "class A : public B {\n  int a{1};\n};\nconstexpr CodeRow TABLE[] = {{1}};\n",
    "after_a_brace_in_a_comment": "// {\n/* {\n { */\nconstexpr CodeRow TABLE[] = {{1}};\n",
    "after_a_brace_in_a_text": "constexpr const char *TEXT = \"\\\"{\";\nconstexpr CodeRow TABLE[] = {{1}};\n",
    "after_a_brace_in_a_character": "constexpr char OPENING = '{';\nconstexpr CodeRow TABLE[] = {{1}};\n",
    "after_a_brace_in_a_macro": "#define OPEN \\\n  {\nconstexpr CodeRow TABLE[] = {{1}};\n",
    "between_digit_separators": ("constexpr int A = 1'000; constexpr CodeRow TABLE[] = {{1}}; "
                                 "constexpr int B = 1'000;\n"),
}
# Planted headers the header table check must pass
PLANTED_HEADER_PASSES = {
    "inline_array": "inline constexpr CodeRow TABLE[] = {{1}, {2}};\n",
    "inline_struct": PLANTED_TABLE_FILE,
    "constexpr_inline": "constexpr inline CodeRow TABLE[] = {{1}};\n",
    "numbers": "constexpr uint8_t A = 1;\nconstexpr std::size_t B{2};\nstatic const unsigned long C = 3;\n",
    "count_of_a_table": "constexpr size_t COUNT = sizeof(TABLE) / sizeof(TABLE[0]);\n",
    "texts": "constexpr const char *A = \"[\";\nstatic const char *const B = \"b\";\n",
    "pointer": "static const CodeRow *const FIRST = TABLE;\n",
    "reference": "static const CodeRow &FIRST = TABLE[0];\n",
    "function_pointer": "constexpr bool (*CHECK)(int) = is_on;\n",
    "functions": "constexpr bool f(const CodeRow *rows, int count = 1) { return true; }\n"
                 "static const std::map<int, A> &g() {\n  static const int TABLE[] = {1};\n}\n"
                 "constexpr const int *h (const int (&rows)[2]);\n",
    "function_with_braces_in_its_parameters": "inline int f(A a = {}, const char *texts[] = {}) { return 1; }\n",
    "operator": "constexpr A operator|=(A a, const A &b) { return a; }\n",
    "in_a_class": "class A {\n  static constexpr int TABLE[] = {1};\n  void f() {}\n"
                  "  static constexpr int OTHER[] = {1};\n};\n",
    "in_a_function": "inline int f() {\n  constexpr int TABLE[] = {1};\n  return TABLE[0];\n}\n",
    "declared_extern": "extern const CodeRow TABLE[];\n",
    "template": "template <typename T> constexpr T TABLE[] = {T{1}};\n",
    "type_name": "typedef const int Pair[2];\n",
    "in_a_comment": "// constexpr CodeRow TABLE[] = {{1}};\n",
    "in_a_macro": "#define ROWS \\\n  constexpr CodeRow TABLE[] = {{1}};\n",
}
# Where the header table check must read: each folder of the component and of the tests
PLANTED_HEADER_PATHS = ("components/ceza_modbus/a.h", "components/ceza_modbus/sensor/a.h", "tests/fixtures/a.h",
                        "tests/unit/a.h", "tests/unit/stubs/esphome/a.h",
                        "tests/integration/components/fake_stove/a.h")

# The example with the status LED
STATUS_LED_EXAMPLE = REPOSITORY / "examples" / "m5stack-atom-lite.yaml"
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
    shutil.copyfile(SCRIPTS / "check-private-data.py", check)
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
        (folder / ".git" / "info" / "exclude").write_text("script/\n", encoding="utf-8")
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

    def test_each_list_entry_is_in_an_example(self):
        platforms, keys, texts = set(), set(), []
        for path in (REPOSITORY / "examples").glob("*.yaml"):
            if path.name in STOVE_SAFETY.SECRETS_FILES:
                continue
            text = path.read_text(encoding="utf-8")
            entries = STOVE_SAFETY.block_entries(text)
            platforms |= {(entry.parents[0], entry.value) for entry in entries if entry.key == "platform"}
            keys |= {key for entry in entries for key in STOVE_SAFETY.written_keys(entry)}
            texts.append("\n".join(line.strip() for line in text.splitlines()))
        self.assertLessEqual(set(STOVE_SAFETY.EXAMPLE_PLATFORMS.items()), platforms)
        self.assertLessEqual(STOVE_SAFETY.EXAMPLE_ACTION_KEYS, keys)
        for lambda_text in STOVE_SAFETY.EXAMPLE_LAMBDAS:
            lines = "\n".join(line.strip() for line in lambda_text.splitlines())
            self.assertTrue(any(lines in text for text in texts), lambda_text)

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


class HeaderTableCheckTest(CheckTest):
    NO_TABLE = "constexpr int ONE = 1;\n"
    TABLE = "constexpr CodeRow TABLE[] = {{1}};\n"

    def header_folder(self, name: str, files: dict[str, str]) -> Path:
        """A folder with a header of the component and one of the tests that hold no table, and `files`."""
        return files_folder(self.folder(name), {"components/ceza_modbus/none.h": self.NO_TABLE,
                                                "tests/unit/none.h": self.NO_TABLE, **files})

    def test_passes_the_folder(self):
        self.assertEqual(HEADER_TABLES.problems(), [])

    def test_finds_each_planted_break(self):
        for name, text in PLANTED_HEADER_BREAKS.items():
            with self.subTest(name):
                folder = self.header_folder(name, {"components/ceza_modbus/a.h": text})
                problems = HEADER_TABLES.problems(folder)
                self.assertEqual([problem.split(": ")[1] for problem in problems], ["TABLE"])

    def test_passes_each_planted_near_miss(self):
        for name, text in PLANTED_HEADER_PASSES.items():
            with self.subTest(name):
                folder = self.header_folder(name, {"components/ceza_modbus/a.h": text})
                self.assertEqual(HEADER_TABLES.problems(folder), [])

    def test_names_the_file_and_the_line_of_each_table(self):
        text = f"/* two\n   lines */\nnamespace stove::tables {{\n\n{self.TABLE}\n  {self.TABLE}}}\n"
        for index, path in enumerate(PLANTED_HEADER_PATHS):
            with self.subTest(path):
                problems = HEADER_TABLES.problems(self.header_folder(str(index), {path: text}))
                self.assertEqual([problem.split(": ")[0] for problem in problems], [f"{path}:5", f"{path}:7"])

    def test_leaves_out_the_build_folder(self):
        folder = self.header_folder("build", {"tests/build/config-tests/a.h": self.TABLE})
        self.assertEqual(HEADER_TABLES.problems(folder), [])

    def test_stops_without_a_header(self):
        for name, path in (("no_component", "tests/unit/a.h"), ("no_tests", "components/ceza_modbus/a.h")):
            with self.subTest(name), self.assertRaisesRegex(SystemExit, "no header found in .*the check cannot run"):
                HEADER_TABLES.problems(files_folder(self.folder(name), {path: self.NO_TABLE}))

    def test_stops_at_braces_that_do_not_pair(self):
        for name, text in (("no_end", "namespace a {\n"), ("no_start", "}\n")):
            with self.subTest(name), self.assertRaisesRegex(SystemExit, "a.h: a . without its .: the check cannot run"):
                HEADER_TABLES.problems(self.header_folder(name, {"tests/unit/a.h": text}))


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

    def test_reads_the_newest_release_under_an_unreleased_section(self):
        folder = self.release_folder("unreleased", "v1.1.0")
        unreleased = "## Unreleased\n\n### New\n\n- A line that names v9.9.9.\n\n## v1.1.0 "
        files_folder(folder, {"CHANGELOG.md": self.CHANGELOG.replace("## v1.1.0 ", unreleased, 1)})
        self.assertEqual(load_module("check-release-lines").problems(folder), [])

    def tagged_folder(self, name: str, tags: list[str]) -> Path:
        """A release folder whose newest release is v1.1.0, in a git repository whose origin holds `tags`."""
        origin = self.folder(f"{name}_origin")
        git(origin, "init", "-q", "--bare")
        folder = new_git_repository(self.release_folder(name, "v1.1.0"))
        git(folder, "remote", "add", "origin", str(origin))
        git(folder, "-c", "user.name=planted", "-c", "user.email=planted", "commit", "-q", "--allow-empty", "-m", "x")
        for tag in tags:
            git(folder, "tag", tag)
            git(folder, "push", "-q", "origin", tag)
        return folder

    def test_tagged_finds_a_newest_release_with_no_tag_on_origin(self):
        for name, tags in {"no_tag": [], "older_tag": ["v1.0.0"], "longer_tag": ["v1.1.01"]}.items():
            with self.subTest(name):
                folder = self.tagged_folder(name, tags)
                self.assertEqual(load_module("check-release-lines").problems(folder, is_tag_needed=True),
                                 ["CHANGELOG.md: v1.1.0 has no tag on origin"])
                self.assertEqual(load_module("check-release-lines").problems(folder), [])

    def test_tagged_passes_when_origin_has_the_tag(self):
        folder = self.tagged_folder("tagged", ["v1.0.0", "v1.1.0"])
        self.assertEqual(load_module("check-release-lines").problems(folder, is_tag_needed=True), [])

    def test_tagged_stops_when_git_cannot_list_the_tags_of_origin(self):
        folder = new_git_repository(self.release_folder("no_origin", "v1.1.0"))
        with self.assertRaises(SystemExit) as stop, \
                mock.patch.object(sys, "stderr", new_callable=io.StringIO) as stderr:
            load_module("check-release-lines").problems(folder, is_tag_needed=True)
        self.assertEqual(stop.exception.code, 2)
        self.assertIn("git could not list the tags of origin", stderr.getvalue())


class ChangelogCheckTest(CheckTest):
    RELEASED = "## v1.0.0 (2026-01-01)\n\n- A line under no heading, as an older release holds.\n"
    NOT_UNDER_A_LEVEL = "a line that is not under `### Breaking`, `### New` or `### Fixed`"

    def problems(self, name: str, changelog: str) -> list[str]:
        return CHANGELOG_CHECK.problems(files_folder(self.folder(name), {"CHANGELOG.md": changelog}))

    def test_passes_the_folder(self):
        self.assertEqual(CHANGELOG_CHECK.problems(), [])

    def test_passes_each_planted_near_miss(self):
        plants = {
            "no_unreleased_section": "# Changelog\n\n" + self.RELEASED,
            "empty_section": "# Changelog\n\n## Unreleased\n\n" + self.RELEASED,
            "every_heading": "## Unreleased\n\n### Breaking\n\n- One.\n\n### New\n- Two.\n  Its second line.\n\n"
                             "### Fixed\n\n- Three.\n\n" + self.RELEASED,
            "heading_without_a_line": "## Unreleased\n\n### Fixed\n\n" + self.RELEASED,
            "deeper_heading_under_a_level": "## Unreleased\n\n### New\n\n#### A part\n\n- One.\n",
            "other_heading_in_a_release": "## Unreleased\n\n" + self.RELEASED + "\n### Changed\n\n- One.\n",
        }
        for name, changelog in plants.items():
            with self.subTest(name):
                self.assertEqual(self.problems(name, changelog), [])

    def test_finds_each_planted_break_once(self):
        plants = {
            "line_before_a_heading": ("## Unreleased\n\n- One.\n  Its second line.\n\n- Two.\n\n### Fixed\n\n- Three.\n",
                                      f"3: {self.NOT_UNDER_A_LEVEL}"),
            "other_heading": ("## Unreleased\n\n### Changed\n\n- One.\n- Two.\n",
                              "3: `### Changed` is not `### Breaking`, `### New` or `### Fixed`"),
            "heading_in_another_case": ("## Unreleased\n\n### fixed\n\n- One.\n",
                                        "3: `### fixed` is not `### Breaking`, `### New` or `### Fixed`"),
            "second_heading": ("## Unreleased\n\n### New\n\n- One.\n\n### New\n\n- Two.\n", "7: a second `### New`"),
            "not_the_first_section": (self.RELEASED + "\n## Unreleased\n\n### New\n\n- One.\n",
                                      "5: `## Unreleased` is not the first section"),
            "section_that_is_no_release": ("## Unreleased\n\n### New\n\n- One.\n\n## Notes\n\n### Fixed\n\n- Two.\n",
                                           "7: `## Notes` is not `## Unreleased` or `## v<x.y.z> (<date>)`"),
            "release_heading_without_a_date": ("## Unreleased\n\n## v1.0.0\n\n- One.\n",
                                               "3: `## v1.0.0` is not `## Unreleased` or `## v<x.y.z> (<date>)`"),
        }
        for name, (changelog, problem) in plants.items():
            with self.subTest(name):
                self.assertEqual(self.problems(name, changelog), [f"CHANGELOG.md:{problem}"])

    def test_reads_the_lines_under_each_heading(self):
        text = "## Unreleased\n\n### New\n\n- One.\n  Its second line.\n\n### Fixed\n\n" + self.RELEASED
        self.assertEqual(CHANGELOG_CHECK.read_unreleased(text),
                         ({"New": ["", "- One.", "  Its second line.", ""], "Fixed": [""]}, []))

    def test_stops_without_a_changelog(self):
        with self.assertRaises(SystemExit) as stop, \
                mock.patch.object(sys, "stderr", new_callable=io.StringIO) as stderr:
            CHANGELOG_CHECK.problems(self.folder("no_changelog"))
        self.assertEqual(stop.exception.code, 2)
        self.assertIn("no CHANGELOG.md found: the check cannot run", stderr.getvalue())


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


class WhatChangedTest(CheckTest):
    SOURCE_LINE = "external_components:\n  - source: github://marco-igomes/esphome-ceza-modbus@{}\n"
    GIT_SOURCE = "  - source:\n      type: git\n      url: https://github.com/{}\n      ref: {}\n"
    FILES = {"README.md": "v1.0.0\n", "docs/setup.md": "v1.0.0\n", "LICENSE": "A license\n",
             ".github/ISSUE_TEMPLATE/stove.yml": "name: My stove\n", "components/code.h": "// code\n",
             "examples/device.yaml": SOURCE_LINE.format("v1.0.0") + "esphome:\n  name: stove\n",
             "examples/git-source.yaml": GIT_SOURCE.format("marco-igomes/esphome-ceza-modbus", "v1.0.0")
             + GIT_SOURCE.format("someone/other", "v1.0.0")}

    def git_variables(self) -> dict[str, str]:
        identity = {f"GIT_{who}_{what}": "planted" for who in ("AUTHOR", "COMMITTER") for what in ("NAME", "EMAIL")}
        return {**super().git_variables(), **identity}

    def setUp(self):
        super().setUp()
        self.what_changed = load_module("what-changed")
        self.clone = files_folder(new_git_repository(self.folder("clone")), self.FILES)
        self.base = self.commit("First")

    def commit(self, message: str) -> str:
        """Commits every change of the clone. Returns the commit."""
        git(self.clone, "add", "--all")
        git(self.clone, "commit", "--quiet", "--message", message)
        return subprocess.run(["git", "-C", str(self.clone), "rev-parse", "HEAD"], capture_output=True,
                              text=True).stdout.strip()

    def code_files(self, files: dict[str, str], removed: tuple[str, ...] = ()) -> list[str] | None:
        """What the script counts as code after a commit that writes `files` and removes `removed`."""
        files_folder(self.clone, files)
        if removed:
            git(self.clone, "rm", "--quiet", "--", *removed)
        self.commit("Change")
        return self.what_changed.code_files(self.base, folder=self.clone)

    def test_counts_no_change_to_the_docs_as_code(self):
        self.assertEqual(self.code_files({"README.md": "x\n", "docs/setup.md": "x\n", "docs/new/page.txt": "x\n",
                                          "LICENSE": "x\n", ".github/ISSUE_TEMPLATE/stove.yml": "name: x\n",
                                          "CHANGELOG.md": "x\n"}), [])

    def test_counts_an_example_that_only_names_another_release_as_docs(self):
        changed = {"examples/device.yaml": self.FILES["examples/device.yaml"].replace("v1.0.0", "v1.1.0"),
                   "examples/git-source.yaml": self.GIT_SOURCE.format("marco-igomes/esphome-ceza-modbus", "v1.1.0")
                   + self.GIT_SOURCE.format("someone/other", "v1.0.0"), "CHANGELOG.md": "## v1.1.0\n"}
        self.assertEqual(self.code_files(changed), [])

    def test_counts_every_other_change_as_code(self):
        device = self.FILES["examples/device.yaml"]
        plants = {
            "code": ({"components/code.h": "// changed\n"}, (), ["components/code.h"]),
            "new_file": ({"tests/new.py": "x\n", "README.md": "x\n"}, (), ["tests/new.py"]),
            "workflow": ({".github/workflows/ci.yml": "name: x\n"}, (), [".github/workflows/ci.yml"]),
            "example_with_another_line_changed": (
                {"examples/device.yaml": device.replace("v1.0.0", "v1.1.0").replace("name: stove", "name: other")},
                (), ["examples/device.yaml"]),
            "example_with_a_line_added": ({"examples/device.yaml": device + "logger:\n"}, (),
                                          ["examples/device.yaml"]),
            "example_that_names_another_repository_at_another_ref": (
                {"examples/git-source.yaml": self.FILES["examples/git-source.yaml"].replace(
                    "someone/other\n      ref: v1.0.0", "someone/other\n      ref: v1.1.0")},
                (), ["examples/git-source.yaml"]),
            "example_added": ({"examples/new.yaml": device}, (), ["examples/new.yaml"]),
            "example_removed": ({}, ("examples/device.yaml",), ["examples/device.yaml"]),
            "file_in_a_folder_of_examples": ({"examples/parts/part.yaml": device}, (), ["examples/parts/part.yaml"]),
            "file_moved_into_docs": ({"docs/code.h": "// code\n"}, ("components/code.h",), ["components/code.h"]),
        }
        for name, (files, removed, expected) in plants.items():
            with self.subTest(name):
                self.clone = files_folder(new_git_repository(self.folder(name)), self.FILES)
                self.base = self.commit("First")
                self.assertEqual(self.code_files(files, removed), expected)

    def test_compares_with_the_commit_the_branch_left_the_other_at(self):
        git(self.clone, "switch", "--quiet", "--create", "docs")
        files_folder(self.clone, {"README.md": "x\n"})
        self.commit("Docs")
        git(self.clone, "switch", "--quiet", "-")
        files_folder(self.clone, {"components/code.h": "// changed on the other branch\n"})
        other = self.commit("Code")
        self.assertEqual(self.what_changed.code_files(other, "docs", self.clone), [])

    def test_counts_everything_as_code_without_a_commit_to_compare_with(self):
        for name, base in {"empty": "", "zeros": "0" * 40, "not_in_the_clone": "1" * 40, "an_option": "--all"}.items():
            with self.subTest(name):
                self.assertIsNone(self.what_changed.code_files(base, folder=self.clone))

    def test_counts_everything_as_code_between_two_histories(self):
        git(self.clone, "switch", "--quiet", "--orphan", "other")
        files_folder(self.clone, {"README.md": "x\n"})
        self.commit("Another first")
        self.assertIsNone(self.what_changed.code_files(self.base, folder=self.clone))

    def said(self, *arguments: str) -> tuple[int, str, str]:
        """The exit code of the script in the clone, and what it prints on stdout and on stderr."""
        with mock.patch.object(sys, "stdout", new_callable=io.StringIO) as stdout, \
                mock.patch.object(sys, "stderr", new_callable=io.StringIO) as stderr:
            code = self.what_changed.main(list(arguments), self.clone)
        return code, stdout.getvalue(), stderr.getvalue()

    def test_prints_whether_code_changed(self):
        files_folder(self.clone, {"README.md": "x\n"})
        self.commit("Docs")
        self.assertEqual(self.said(self.base), (0, "code=false\n", "the docs alone changed\n"))
        files_folder(self.clone, {"components/code.h": "// changed\n"})
        self.commit("Code")
        self.assertEqual(self.said(self.base), (0, "code=true\n", "changed, and not docs:\n  components/code.h\n"))
        self.assertEqual(self.said(""), (0, "code=true\n", "no commit to compare with: everything counts as code\n"))

    def test_stops_without_one_commit_named(self):
        self.assertEqual(self.said(), (2, "", "usage: what-changed.py <commit>\n"))


class JobsPassedTest(unittest.TestCase):
    FILE_CHECKS = ("changes", "lint", "security", "docs")
    WORKFLOWS_FOLDER = REPOSITORY / ".github" / "workflows"
    WORKFLOW = WORKFLOWS_FOLDER / "ci.yml"

    def needs(self, test_result: str = "success", /, **results: str) -> dict[str, dict]:
        """The `needs` of the closing job: every test job with `test_result`, every file check passed, and the
        jobs of `results`, named with `_` for `-`, with theirs."""
        needs = {job: "success" for job in self.FILE_CHECKS} | {job: test_result for job in JOBS_PASSED.TEST_JOBS}
        needs |= {job.replace("_", "-"): result for job, result in results.items()}
        return {job: {"result": result, "outputs": {}} for job, result in needs.items()}

    def test_passes_when_every_job_passed_whatever_the_event(self):
        for event in ("pull_request", "push", "workflow_dispatch", "schedule"):
            for code in ("true", "false"):
                with self.subTest(event=event, code=code):
                    self.assertEqual(JOBS_PASSED.failures(self.needs(), event, code), [])

    def test_lets_the_tests_be_skipped_only_on_the_weekly_run_or_for_docs_alone(self):
        skipped = self.needs("skipped")
        passes = [("schedule", "true"), ("schedule", "false"), ("schedule", ""), ("pull_request", "false"),
                  ("push", "false")]
        fails = [("pull_request", "true"), ("push", "true"), ("workflow_dispatch", "true"), ("pull_request", ""),
                 ("push", "False"), ("pull_request", "code=false")]
        for event, code in passes:
            with self.subTest(event=event, code=code):
                self.assertEqual(JOBS_PASSED.failures(skipped, event, code), [])
        for event, code in fails:
            with self.subTest(event=event, code=code):
                found = JOBS_PASSED.failures(skipped, event, code)
                self.assertEqual(len(found), len(JOBS_PASSED.TEST_JOBS))
                self.assertTrue(all("the change is not docs alone" in reason for reason in found), found)

    def test_fails_on_any_job_that_failed_or_was_cancelled(self):
        for job in (*self.FILE_CHECKS, *JOBS_PASSED.TEST_JOBS):
            for result in ("failure", "cancelled"):
                for event, code in (("pull_request", "true"), ("pull_request", "false"), ("schedule", "true")):
                    with self.subTest(job=job, result=result, event=event, code=code):
                        # A file check that did not pass skips the tests, so the one reason is the job's own
                        needs = self.needs("skipped" if job in self.FILE_CHECKS else "success", **{job: result})
                        self.assertEqual(JOBS_PASSED.failures(needs, event, code), [f"{job}: {result}"])

    def test_gives_only_the_file_check_as_the_reason_when_it_skipped_the_tests(self):
        for job in self.FILE_CHECKS:
            for event in ("pull_request", "push", "workflow_dispatch"):
                with self.subTest(job=job, event=event):
                    self.assertEqual(JOBS_PASSED.failures(self.needs("skipped", **{job: "failure"}), event, "true"),
                                     [f"{job}: failure"])
                    self.assertEqual(JOBS_PASSED.failures(self.needs("skipped", **{job: "skipped"}), event, "true"),
                                     [f"{job}: skipped, and a file check runs for every change"])

    def test_fails_on_a_file_check_that_was_skipped_whatever_the_event(self):
        for job in self.FILE_CHECKS:
            for event, code in (("pull_request", "true"), ("pull_request", "false"), ("schedule", "true"),
                                ("workflow_dispatch", "true")):
                with self.subTest(job=job, event=event, code=code):
                    found = JOBS_PASSED.failures(self.needs(**{job: "skipped"}), event, code)
                    self.assertEqual(found, [f"{job}: skipped, and a file check runs for every change"])

    def test_fails_when_one_test_job_was_skipped_and_the_others_ran(self):
        for job in JOBS_PASSED.TEST_JOBS:
            for event, code in (("pull_request", "false"), ("schedule", "true")):
                with self.subTest(job=job, event=event):
                    self.assertEqual(JOBS_PASSED.failures(self.needs(**{job: "skipped"}), event, code),
                                     ["some test jobs were skipped and others ran"])
            with self.subTest(job=job, event="pull_request", code="true"):
                self.assertEqual(len(JOBS_PASSED.failures(self.needs(**{job: "skipped"}), "pull_request", "true")), 2)

    def test_fails_on_a_result_it_does_not_know_and_on_a_job_with_none(self):
        self.assertEqual(JOBS_PASSED.failures(self.needs(lint="neutral"), "push", "true"), ["lint: neutral"])
        needs = self.needs()
        needs["lint"] = {}
        self.assertEqual(JOBS_PASSED.failures(needs, "push", "true"), ["lint: None"])
        needs["lint"] = None
        self.assertEqual(JOBS_PASSED.failures(needs, "push", "true"), ["lint: None"])

    def test_fails_when_the_closing_job_does_not_need_a_test_job(self):
        for job in JOBS_PASSED.TEST_JOBS:
            with self.subTest(job):
                needs = self.needs()
                del needs[job]
                self.assertEqual(JOBS_PASSED.failures(needs, "push", "true"),
                                 [f"{job}: not among the jobs the closing job needs"])
        self.assertEqual(len(JOBS_PASSED.failures({}, "schedule", "false")), len(JOBS_PASSED.TEST_JOBS))

    def said(self, **environment: str) -> tuple[int, str, str]:
        """The exit code of the script with `environment`, and what it prints on stdout and on stderr."""
        with mock.patch.object(sys, "stdout", new_callable=io.StringIO) as stdout, \
                mock.patch.object(sys, "stderr", new_callable=io.StringIO) as stderr:
            code = JOBS_PASSED.main(environment)
        return code, stdout.getvalue(), stderr.getvalue()

    def test_reads_the_values_of_the_job_and_says_each_reason(self):
        code, printed, errors = self.said(NEEDS=json.dumps(self.needs("skipped")), EVENT="pull_request", CODE="false")
        self.assertEqual((code, errors), (0, ""))
        self.assertIn("tests: skipped\n", printed)
        self.assertTrue(printed.endswith("event pull_request, code=false: passes\n"), printed)
        code, printed, errors = self.said(NEEDS=json.dumps(self.needs(lint="failure")), EVENT="push", CODE="true")
        self.assertEqual((code, errors), (1, "fails: lint: failure\n"))
        self.assertTrue(printed.endswith("event push, code=true: 1 to fix\n"), printed)

    def test_stops_on_values_it_cannot_read(self):
        needs = '{"lint": {"result": "success"}}'
        cases = {"no_needs": {"EVENT": "push", "CODE": "true"}, "no_event": {"NEEDS": needs, "CODE": "true"},
                 "no_code": {"NEEDS": needs, "EVENT": "push"},
                 "needs_not_json": {"NEEDS": "success success", "EVENT": "push", "CODE": "true"},
                 "needs_a_list": {"NEEDS": '["success"]', "EVENT": "push", "CODE": "true"},
                 "a_job_that_is_a_text": {"NEEDS": '{"lint": "success"}', "EVENT": "push", "CODE": "true"}}
        for name, environment in cases.items():
            with self.subTest(name):
                code, printed, errors = self.said(**environment)
                self.assertEqual((code, printed), (2, ""))
                self.assertNotEqual(errors, "")

    def test_names_as_test_jobs_the_jobs_of_the_workflow_with_the_one_condition(self):
        jobs = WORKFLOWS.jobs_of(self.WORKFLOW.read_text(encoding="utf-8").splitlines())
        conditions = {job: [line.strip() for line in lines if line.startswith("    if: ")]
                      for job, lines in jobs.items()}
        closing = [job for job, lines in jobs.items() if any(line.endswith(" passed") for line in lines)]
        self.assertEqual(len(closing), 1)
        self.assertEqual(conditions[closing[0]], ["if: always()"])
        with_a_condition = {job for job, found in conditions.items() if found} - set(closing)
        self.assertEqual(with_a_condition, set(JOBS_PASSED.TEST_JOBS))
        self.assertEqual({tuple(conditions[job]) for job in JOBS_PASSED.TEST_JOBS},
                         {("if: github.event_name != 'schedule' && needs.changes.outputs.code == 'true'",)})
        self.assertEqual(set(jobs) - set(closing) - with_a_condition, set(self.FILE_CHECKS))
        # A test job waits for every file check, so one that fails skips it
        for job in JOBS_PASSED.TEST_JOBS:
            self.assertIn(f"    needs: [{', '.join(self.FILE_CHECKS)}]", jobs[job], job)

    def test_no_job_of_a_called_workflow_file_has_a_condition_of_its_own(self):
        jobs = WORKFLOWS.jobs_of(self.WORKFLOW.read_text(encoding="utf-8").splitlines())
        called = {line.rsplit("/", 1)[1] for lines in jobs.values() for line in lines
                  if line.startswith("    uses: ./")}
        self.assertEqual(called, {path.name for path in self.WORKFLOWS_FOLDER.glob("*.yml")} - {self.WORKFLOW.name})
        for name in sorted(called):
            lines = (self.WORKFLOWS_FOLDER / name).read_text(encoding="utf-8").splitlines()
            self.assertIn("on:\n  workflow_call:\n", "\n".join(lines) + "\n", name)
            for job, job_lines in WORKFLOWS.jobs_of(lines).items():
                # The calling job has one result for the file: it would not show a job that was skipped here
                self.assertEqual([line for line in job_lines if line.startswith("    if: ")], [], f"{name}: {job}")


if __name__ == "__main__":
    unittest.main()
