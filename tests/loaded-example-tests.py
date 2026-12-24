"""Tests of the stove safety check on what ESPHome loads: it finds every planted break once, passes the outputs near
a rule and stops on a text `esphome config` does not print.

Run with `python3 loaded-example-tests.py`, with the Python that has ESPHome; `make examples` runs it after the check.
"""

import importlib.util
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


STOVE_SAFETY = load_module("check-stove-safety")

OUTPUT = Path("device.yaml.config")
# The addresses ESPHome itself sets for `esp32: framework: source:` and `platform_version:` on the PlatformIO toolchain
ESPHOME_SOURCE_ADDRESS = ("pioarduino/framework-espidf@https://github.com/pioarduino/esp-idf/releases/download/v6.1.1/"
                          "esp-idf-v6.1.1.tar.xz")
ESPHOME_PLATFORM_ADDRESS = ("https://github.com/pioarduino/platform-espressif32/releases/download/61.04.00/"
                            "platform-espressif32.zip")
# `..` parts that lead out of ESPHome's address; a plant puts them after it
ADDRESS_TAIL = "/../../../../../../o/r/releases/download/t/esp-idf-v6.1.1.tar.xz"

# The API key and OTA lines as `esphome config` prints them
LOADED_API_AND_OTA = ("api:\n  encryption:\n    key: !secret 'api_encryption_key'\n  port: 6053\n"
                      "ota:\n  - platform: esphome\n    encryption:\n      key: !secret 'api_encryption_key'\n"
                      "    version: 2\n")
LOADED_API = LOADED_API_AND_OTA[:LOADED_API_AND_OTA.index("ota:")]
LOADED_FRAMEWORK = LOADED_API_AND_OTA + "esp32:\n  framework:\n    type: esp-idf\n"
# The one item `esphome config` prints under `external_components:` for an example's copy
LOADED_LOCAL_SOURCE = ("external_components:\n  - source:\n      path: ../components\n      type: local\n"
                       "    components:\n      - ceza_modbus\n    refresh: 1d\n")
LOADED_COMPONENTS = "    components:\n      - ceza_modbus\n"
LOADED_WIFI_NETWORKS = "wifi:\n  networks:\n    - ssid: !secret 'wifi_ssid'\n      password: !secret 'wifi_password'\n"
LOADED_SWITCH = "switch:\n  - platform: template\n    name: X\n"
# A button's press up to its lambda, as `esphome config` prints it
LOADED_BUTTON = ("button:\n  - platform: template\n    name: X\n    on_press:\n      - then:\n"
                 "          - lambda: !lambda ")
# The scripts of the Atom Lite example, as `esphome config` prints them
LOADED_ATOM_LITE_SCRIPT = """script:
  - id: device_script_show_status
    then:
      - lambda: !lambda |-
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
          }
    mode: single
    parameters: {}
  - id: device_script_show_when_connected
    then:
      - if:
          condition:
            and:
              - wifi.connected: {}
              - not:
                  script.is_running:
                    id: device_script_show_wifi_connected
              - lambda: !lambda |-
                  return ceza_modbus::is_connected();
          then:
            - light.turn_off:
                id: device_status_led
                state: false
    mode: single
    parameters: {}
  - id: device_script_show_wifi_connected
    mode: restart
    then:
      - light.turn_on:
          id: device_status_led
          brightness: 1.0
          red: 0.0
          green: 0.0
          blue: 1.0
          effect: none
          state: true
      - delay: 30s
    parameters: {}
"""


def loaded_lambda(code: str) -> str:
    """LOADED_API_AND_OTA and a button whose press runs `code`, printed as a `|-` block."""
    return LOADED_API_AND_OTA + LOADED_BUTTON + "|-\n" + "".join(f"              {line}\n" for line in code.split("\n"))


def quoted_lambda(code: str) -> str:
    """The same button with `code` printed on one line in double quotes, as ESPHome prints a lambda that holds a tab
    or a space before a line break; `code` is the text between the quotes."""
    return LOADED_API_AND_OTA + LOADED_BUTTON + f'"{code}"\n'


# Outputs of `esphome config` planted for the stove safety check: each breaks one rule once
PLANTED_LOADED_BREAKS = {
    "api_actions": LOADED_API_AND_OTA.replace("  port: 6053\n", "  actions:\n    - action: start\n"),
    "api_services": LOADED_API_AND_OTA.replace("  port: 6053\n", "  services:\n    - service: start\n"),
    "api_actions_under_a_list": LOADED_API_AND_OTA.replace(
        "  port: 6053\n", "  on_client_connected:\n    - actions:\n        - action: start\n"),
    "api_without_a_key": LOADED_API_AND_OTA.replace("  encryption:\n    key: !secret 'api_encryption_key'\n", ""),
    "api_with_an_empty_key": LOADED_API_AND_OTA.replace("    key: !secret 'api_encryption_key'\n  port",
                                                         "    key: ''\n  port"),
    "ota_web_server": LOADED_API_AND_OTA + "  - platform: web_server\n",
    "ota_esphome_without_encryption": LOADED_API_AND_OTA.replace(
        "    encryption:\n      key: !secret 'api_encryption_key'\n", ""),
    "ota_as_a_text": LOADED_API + "ota: web_server\n",
    "ota_without_an_item": LOADED_API + "ota: []\n",
    "ota_item_as_a_text": LOADED_API + "ota:\n  - web_server\n",
    "ota_item_without_a_platform": LOADED_API + "ota:\n  - port: 3232\n",
    "ota_http_request_as_a_mapping": LOADED_API + "ota:\n  platform: http_request\n",
    "ota_platform_with_a_tag": LOADED_API + "ota:\n  - platform: !literal 'esphome'\n    encryption:\n",
    "switch_restored": LOADED_API_AND_OTA + LOADED_SWITCH + "    restore_mode: ALWAYS_ON\n",
    "switch_without_restore_mode": LOADED_API_AND_OTA + LOADED_SWITCH,
    "switch_as_a_mapping": LOADED_API_AND_OTA + "switch:\n  platform: template\n  name: X\n",
    "switch_restore_mode_with_a_tag": LOADED_API_AND_OTA + LOADED_SWITCH + "    restore_mode: !literal 'DISABLED'\n",
    "climate_restored": LOADED_API_AND_OTA + ("climate:\n  - platform: thermostat\n"
                                              "    restore_mode: RESTORE_DEFAULT_OFF\n"),
    "motor_run_without_category": LOADED_API_AND_OTA + LOADED_SWITCH + (
        "    restore_mode: DISABLED\n    turn_on_action:\n      then:\n        - lambda: !lambda |-\n"
        "            send_on(\"D100\", \"x\");\n"),
    "motor_run_over_lines": LOADED_API_AND_OTA + LOADED_SWITCH + (
        "    restore_mode: DISABLED\n    turn_on_action:\n      then:\n        - lambda: !lambda |-\n"
        "            send_on(\n              codes::BURNER_CLEANING, \"x\");\n"),
    "plain_start": loaded_lambda('send_on("F000", "x");'),
    "plain_start_as_a_number": loaded_lambda('send_command("F000", 1.0f, "x");'),
    "plain_start_over_lines": loaded_lambda('send_on(\n  "F000", "x");'),
    "plain_start_in_a_quoted_lambda": quoted_lambda('send_on(\\"F000\\", \\"x\\");\\t'),
    "plain_start_in_a_quoted_lambda_over_lines": quoted_lambda('send_on(\\n\\t\\"F000\\", \\"x\\");'),
    "plain_start_before_a_space_at_a_line_end": quoted_lambda('send_on(\\"F000\\", \\"x\\"); \\nint y = 0;'),
    "alarm_command": loaded_lambda('send_command("D012", 0, "x");'),
    "bus_write": loaded_lambda("bus().write_registers(0x0008, {21}, millis(), nullptr);"),
    "stove_send": loaded_lambda("stove().send({});"),
    "write_control": loaded_lambda("stove().allow_unknown_firmware = true;"),
    "write_control_in_a_define": loaded_lambda("int y = 0;\n#define W bus().read_only"),
    "setup_bus_call": loaded_lambda("setup_bus(id(device_uart_stove), false, true);"),
    "setup_stove_call": loaded_lambda("setup_stove(true, nullptr);"),
    "setup_stove_call_in_a_list_used_twice": LOADED_API_AND_OTA + (
        "esphome:\n  name: x\n  on_boot: &actions\n    - lambda: !lambda 'setup_stove(true, nullptr);'\n"
        "  on_shutdown: *actions\n"),
    "switch_turn_on_at_connect": LOADED_API_AND_OTA + ("wifi:\n  on_connect:\n    then:\n      - switch.turn_on:\n"
                                                       "          id: x\n"),
    "id_on_a_key_under_the_item": LOADED_API_AND_OTA + ("switch:\n  - platform: ceza_modbus\n    stove:\n"
                                                        "      id: device_switch_stove\n      name: Stove\n"),
    "id_on_the_item": LOADED_API_AND_OTA + ("climate:\n  - platform: ceza_modbus\n    id: device_climate_stove\n"
                                            "    name: Stove\n"),
    "helper_in_a_block_lambda": loaded_lambda('ceza_modbus::send_start("x");'),
    "helper_in_a_quoted_lambda": quoted_lambda('ceza_modbus::send_start(\\"x\\");\\t'),
    "application_object": loaded_lambda("for (auto *one : App.get_switches()) one->turn_on();"),
    "uart_write": loaded_lambda("id(device_uart_stove).write_array({1, 6});"),
    "web_server": LOADED_API_AND_OTA + "web_server:\n  port: 80\n",
    "includes": LOADED_API_AND_OTA + "esphome:\n  name: x\n  includes:\n    - extra.h\n",
    "includes_c": LOADED_API_AND_OTA + "esphome:\n  name: x\n  includes_c:\n    - extra.c\n",
    "libraries": LOADED_API_AND_OTA + "esphome:\n  name: x\n  libraries:\n    - someone/somelib\n",
    **{f"platformio_options_{key}": (LOADED_API_AND_OTA
                                     + f"esphome:\n  platformio_options:\n    {key}:\n      - someone/something\n")
       for key in STOVE_SAFETY.PLATFORMIO_FETCH_KEYS},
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
    "framework_source_then_a_deeper_line": (LOADED_FRAMEWORK + f"    source: {ESPHOME_SOURCE_ADDRESS}\n"
                                            f"      {ADDRESS_TAIL}\n    sdkconfig_options: {{}}\n"),
    "framework_source_then_a_blank_and_a_deeper_line": (
        LOADED_FRAMEWORK + f"    source: '{ESPHOME_SOURCE_ADDRESS}\n\n      {ADDRESS_TAIL}'\n"
        "    sdkconfig_options: {}\n"),
    "framework_source_with_a_tag": LOADED_FRAMEWORK + f"    source: !literal '{ESPHOME_SOURCE_ADDRESS}'\n",
    "framework_platform_version": LOADED_FRAMEWORK + "    platform_version: https://example.com/platform.zip\n",
    "framework_platform_version_of_another_owner": LOADED_FRAMEWORK + "    platform_version: " + (
        ESPHOME_PLATFORM_ADDRESS.replace("pioarduino/platform-espressif32", "someone/platform-espressif32")) + "\n",
    "framework_platform_version_holding_the_source_address": (LOADED_FRAMEWORK
                                                              + f"    platform_version: {ESPHOME_SOURCE_ADDRESS}\n"),
    "framework_platform_version_with_a_parent_folder": (
        LOADED_FRAMEWORK + "    platform_version: https://github.com/pioarduino/platform-espressif32/releases/"
        "download/../platform-espressif32.zip\n"),
    "framework_platform_version_then_a_deeper_line": (
        LOADED_FRAMEWORK + f"    platform_version: {ESPHOME_PLATFORM_ADDRESS}\n"
        "      /../../../../o/r/releases/download/t/platform-espressif32.zip\n    sdkconfig_options: {}\n"),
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
    "external_components_as_a_text": LOADED_API_AND_OTA + "external_components: github://someone/other@main\n",
    "external_source_with_another_key": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE.replace(
        "      type: local\n", "      type: local\n      url: https://github.com/someone/other\n"),
    "external_source_without_a_type": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE.replace("      type: local\n", ""),
    "external_source_with_no_component": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE.replace(
        LOADED_COMPONENTS, "    components: []\n"),
}
# Planted outputs of `esphome config` and the line and problem each gives, after the output's path
PLANTED_LOADED_MESSAGES = {
    "framework_source": "13: esp32: framework: source: an example uses ESPHome's own ESP-IDF",
    "framework_source_then_a_deeper_line": "13: esp32: framework: source: an example uses ESPHome's own ESP-IDF",
    "framework_platform_version": "13: esp32: framework: platform_version: an example uses ESPHome's own PlatformIO "
                                  "platform",
    "secret_on_a_lambda": "14: !secret is allowed only on the Wi-Fi ssid and password and the API key",
    "second_external_source": "17: under external_components:, only this repository's release",
    "external_source_twice": "17: under external_components:, only this repository's release",
    "external_source_without_a_type": "12: under external_components:, only this repository's release",
    "plain_start_over_lines": "16: F000 = 1 sent other than through send_start",
    "plain_start_in_a_quoted_lambda_over_lines": "15: F000 = 1 sent other than through send_start",
    "write_control_in_a_define": "17: names a check of the board; only setup_bus and setup_stove may",
    "web_server": "10: web_server is not a key an example may hold",
    "ota_as_a_text": "5: under ota:, only platform: esphome, not web_server",
    "ota_item_without_a_platform": "6: under ota:, only platform: esphome, not none",
    "ota_platform_with_a_tag": "6: under ota:, only platform: esphome, not esphome",
    "switch_as_a_mapping": "11: a switch without restore_mode: DISABLED",
    "switch_turn_on_at_connect": "13: switch.turn_on is not a key an example may hold: an example sends no stove "
                                 "command",
    "id_on_a_key_under_the_item": "13: an id on a switch: an example names no entity that sends to the stove",
    "helper_in_a_block_lambda": "16: names ceza_modbus:: other than is_connected(): an example sends no stove command",
    "application_object": "16: names ESPHome's App object: an example sends no stove command",
    "uart_write": "16: a write to the stove past its checks; only the send_ helpers may",
}
# The planted breaks the read of the example as written reads too: both reads give the same problem
PLANTED_ON_BOTH_READS = (
    "api_actions", "api_services", "api_actions_under_a_list", "api_without_a_key", "api_with_an_empty_key",
    "ota_web_server", "ota_esphome_without_encryption", "ota_as_a_text", "ota_without_an_item", "ota_item_as_a_text",
    "ota_item_without_a_platform", "ota_http_request_as_a_mapping", "switch_restored", "switch_without_restore_mode",
    "climate_restored", "motor_run_without_category", "plain_start", "plain_start_as_a_number", "alarm_command",
    "bus_write", "stove_send", "write_control", "setup_bus_call", "setup_stove_call", "web_server", "includes",
    "includes_c", "libraries", *(f"platformio_options_{key}" for key in STOVE_SAFETY.PLATFORMIO_FETCH_KEYS),
    "framework_components", "framework_source", "framework_platform_version", "secret_on_a_lambda",
    "secret_on_the_access_point", "secret_as_a_key", "secret_on_a_name", "switch_turn_on_at_connect",
    "id_on_a_key_under_the_item", "id_on_the_item", "helper_in_a_block_lambda", "helper_in_a_quoted_lambda",
    "application_object", "uart_write",
)
# Outputs of `esphome config` the check must pass: forms near a rule that break none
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
    "local_source_without_a_refresh": LOADED_API_AND_OTA + LOADED_LOCAL_SOURCE.replace("    refresh: 1d\n", ""),
    "string_over_lines": (LOADED_FRAMEWORK + "    sdkconfig_options:\n      CONFIG_X: 'y\n\n"
                          "        source: https://example.com/x.zip\n\n        external_components:\n\n        z'\n"
                          "    version: 6.1.1\n"),
    "fetch_key_holding_null": LOADED_API_AND_OTA + "esphome:\n  name: x\n  libraries: null\n",
    "no_external_components": LOADED_API_AND_OTA + "logger:\n  level: INFO\n",
    "external_components_holding_nothing": LOADED_API_AND_OTA + "external_components: []\n",
    "secret_text_in_a_lambda": loaded_lambda("// neither !secret nor !include x is YAML here"),
    "secret_words_in_a_string": LOADED_API_AND_OTA + "esphome:\n  name: x\n  comment: see !secret wifi_ssid\n",
    "component_entities_without_restore_mode": LOADED_API_AND_OTA + (
        "switch:\n  - platform: ceza_modbus\n    stove:\n      name: Stove\n"
        "climate:\n  - platform: ceza_modbus\n    name: ''\n"),
    "motor_run_with_category": LOADED_API_AND_OTA + LOADED_SWITCH + (
        "    restore_mode: DISABLED\n    entity_category: config\n    turn_on_action:\n      then:\n"
        "        - lambda: !lambda |-\n            send_on(\"D100\", \"x\");\n"),
    "stop_and_clear_alarm_helpers": loaded_lambda('send_command("F000", 0, "x");\nsend_clear_alarm("x");'),
    "ota_esphome_as_a_mapping": LOADED_API + "ota:\n  platform: esphome\n  encryption:\n",
    "no_ota": LOADED_API,
    "alias_of_a_list": LOADED_API_AND_OTA + ("esphome:\n  name: x\n  on_boot: &actions\n    - logger.log: x\n"
                                             "  on_shutdown: *actions\n"),
    "literal_tag_on_each_kind": LOADED_API_AND_OTA + (
        "esphome:\n  name: x\n  comment: !literal 'x ${name}'\n  on_boot: !literal\n    - logger.log: x\n"
        "  project: !literal\n    name: a.b\n    version: '1'\n"),
    "each_kind_of_value": LOADED_API_AND_OTA + (
        "substitutions:\n  built: 2026-12-23\nlogger:\n  level: INFO\n  baud_rate: 115200\n"
        "  deassert_rts_dtr: false\n  hardware_uart: null\n  tx_buffer_size: 1.5\n  logs: {}\n  initial_level: ''\n"),
    "hidden_value": LOADED_API_AND_OTA + LOADED_WIFI_NETWORKS + "  ap:\n    ssid: \\033[8mfallback\\033[28m\n",
    "two_keys_an_int_and_its_text": LOADED_API_AND_OTA + "logger:\n  logs:\n    1: INFO\n    '1': ERROR\n",
    "atom_lite_script": LOADED_API_AND_OTA + LOADED_ATOM_LITE_SCRIPT,
    "key_with_another_character": LOADED_API_AND_OTA + "logger:\n  logs:\n    switch.gpio-fast: WARN\n",
    "application_as_part_of_a_word": LOADED_API_AND_OTA + "esphome:\n  name: x\n  comment: Apple Application app\n",
}
# Texts `esphome config` does not print, and the line the check stops at
PLANTED_LOADED_STOPS = {
    "include_tag": ("logger: !include logger.yaml\n", 1),
    "extend_tag": ("logger: !extend x\n", 1),
    "remove_tag": ("logger: !remove x\n", 1),
    "env_var_tag": ("logger:\n  level: !env_var LOG_LEVEL\n", 2),
    "lambda_tag_on_a_list": ("logger: !lambda [x]\n", 1),
    "literal_tag_on_a_key": ("logger:\n  !literal 'level': INFO\n", 2),
    "lambda_tag_on_a_key": ("api:\n  !lambda 'actions': []\n", 2),
    "merge_key": ("logger:\n  <<: {level: INFO}\n", 2),
    "key_twice": ("logger:\n  level: INFO\n  level: ERROR\n", 3),
    "top_level_key_twice": ("logger:\nlogger:\n", 2),
    "list_as_a_key": ("logger:\n  ? [level]\n  : INFO\n", 2),
    "value_inside_itself": ("logger:\n  logs: &logs [*logs]\n", 2),
    "two_documents": ("logger:\n---\napi:\n", 2),
    "list_at_the_root": ("- logger\n", 1),
    "text_at_the_root": ("logger\n", 1),
    "comments_only": ("# nothing\n", 1),
    "not_yaml": ("logger:\n  logs: [\n", 3),
    "raw_control_character": ("logger:\n  level: \x1b[8mINFO\n", 2),
    "hidden_value_with_a_colon": ("substitutions:\n  my_key: \\033[8m'a: b'\\033[28m\n", 2),
}


class LoadedExampleTest(unittest.TestCase):
    def test_finds_each_planted_break_in_what_esphome_loads(self):
        for name, planted in PLANTED_LOADED_BREAKS.items():
            with self.subTest(name):
                self.assertEqual(len(STOVE_SAFETY.loaded_example_problems(OUTPUT, planted)), 1)

    def test_passes_what_esphome_loads_from_each_planted_near_miss(self):
        for name, planted in PLANTED_LOADED_PASSES.items():
            with self.subTest(name):
                self.assertEqual(STOVE_SAFETY.loaded_example_problems(OUTPUT, planted), [])

    def test_names_the_line_of_the_esphome_config_output_that_breaks_a_rule(self):
        for name, message in PLANTED_LOADED_MESSAGES.items():
            with self.subTest(name):
                self.assertEqual(STOVE_SAFETY.loaded_example_problems(OUTPUT, PLANTED_LOADED_BREAKS[name]),
                                 [f"{OUTPUT}:{message}"])

    def test_gives_the_problem_of_the_read_as_written(self):
        for name in PLANTED_ON_BOTH_READS:
            with self.subTest(name):
                planted = PLANTED_LOADED_BREAKS[name]
                self.assertEqual(STOVE_SAFETY.loaded_example_problems(OUTPUT, planted),
                                 STOVE_SAFETY.example_problems(OUTPUT, planted))

    def test_names_the_output_of_esphome_config_that_breaks_a_rule(self):
        with tempfile.TemporaryDirectory() as temporary:
            clean, device = Path(temporary) / "clean.yaml.config", Path(temporary) / "device.yaml.config"
            clean.write_text(LOADED_API_AND_OTA, encoding="utf-8")
            device.write_text(PLANTED_LOADED_BREAKS["api_actions"], encoding="utf-8")
            self.assertEqual(STOVE_SAFETY.esphome_config_problems([clean, device]),
                             [f"{device}: api: actions: lets a client send commands"])

    def test_stops_on_a_text_esphome_config_does_not_print(self):
        for name, (planted, line) in PLANTED_LOADED_STOPS.items():
            with self.subTest(name):
                with self.assertRaises(SystemExit) as stop:
                    STOVE_SAFETY.loaded_example_problems(OUTPUT, planted)
                self.assertEqual(str(stop.exception),
                                 f"{OUTPUT}:{line}: not YAML as esphome config prints it: the check cannot run")

    def test_stops_without_pyyaml(self):
        with mock.patch.object(STOVE_SAFETY, "yaml", None), self.assertRaisesRegex(
                SystemExit, "^PyYAML is missing: .*: the check cannot run$"):
            STOVE_SAFETY.loaded_example_problems(OUTPUT, LOADED_API_AND_OTA)


if __name__ == "__main__":
    unittest.main()
