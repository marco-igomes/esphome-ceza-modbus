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

SCRIPTS = Path(__file__).resolve().parents[2] / "script"


def load_module(name: str):
    """Loads `script/<name>.py` as a module."""
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), SCRIPTS / f"{name}.py")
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


def loaded_boot_step(step: str) -> str:
    """LOADED_API_AND_OTA and a `step` that runs at boot, as `esphome config` prints it."""
    return (LOADED_API_AND_OTA
            + f"esphome:\n  name: x\n  on_boot:\n    - then:\n        - {step}\n      priority: 600.0\n")


def loaded_lambda(code: str) -> str:
    """An output that runs `code` at boot, printed as a `|-` block."""
    return loaded_boot_step(f"lambda: !lambda |-\n            {code}")


def quoted_lambda(code: str) -> str:
    """An output that runs `code` at boot, printed on one line in double quotes, as ESPHome prints a lambda that holds
    a tab or a space before a line break; `code` is the text between the quotes."""
    return loaded_boot_step(f'lambda: !lambda "{code}"')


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
    "switch_as_a_mapping": LOADED_API_AND_OTA + "switch:\n  platform: template\n  name: X\n",
    "template_switch_that_restores_nothing": LOADED_API_AND_OTA + ("switch:\n  - platform: template\n    name: X\n"
                                                                   "    restore_mode: DISABLED\n"),
    "uart_button": LOADED_API_AND_OTA + ("button:\n  - platform: uart\n    uart_id: device_uart_stove\n    data:\n"
                                         "      - 1\n      - 6\n"),
    "sensor_without_an_item": LOADED_API_AND_OTA + "sensor: []\n",
    "platform_under_uart": LOADED_API_AND_OTA + "uart:\n  - id: device_uart_stove\n    platform: other\n",
    "platform_under_a_mapping": LOADED_API_AND_OTA + "logger:\n  level: INFO\n  platform: other\n",
    "switch_turn_on_at_connect": LOADED_API_AND_OTA + ("wifi:\n  on_connect:\n    then:\n      - switch.turn_on:\n"
                                                       "          id: x\n"),
    "homeassistant_action_at_boot": loaded_boot_step("homeassistant.action:\n            action: switch.turn_on"),
    "logger_log_at_boot": loaded_boot_step("logger.log:\n            format: x"),
    "top_level_key_with_a_dot": LOADED_API_AND_OTA + "switch.turn_on: x\n",
    "key_with_another_character": LOADED_API_AND_OTA + "logger:\n  logs:\n    switch.gpio-fast: WARN\n",
    "lambda_by_a_made_up_variable": loaded_lambda("ceza_modbus_stoveswitch_id->turn_on();"),
    "lambda_uart_write_bytes": loaded_lambda('uart_write_bytes(UART_NUM_1, "\\x01", 1);'),
    "lambda_set_read_only": loaded_lambda("id(device_ceza_modbus).set_read_only(false);"),
    "listed_lambda_with_a_sign_changed": quoted_lambda("return !ceza_modbus::is_connected();"),
    "lambda_tag_on_a_delay": loaded_boot_step("delay: !lambda |-\n            return 1000;"),
    "script_parameter": LOADED_API_AND_OTA + ("script:\n  - id: device_script_x\n    parameters:\n      wait_ms: int\n"
                                              "    then:\n      - delay: 1s\n    mode: single\n"),
    "script_as_a_mapping_with_a_parameter": LOADED_API_AND_OTA + (
        "script:\n  id: device_script_x\n  parameters:\n    wait_ms: int\n  then:\n    - delay: 1s\n  mode: single\n"),
    "web_server": LOADED_API_AND_OTA + "web_server:\n  port: 80\n",
    "includes": LOADED_API_AND_OTA + "esphome:\n  name: x\n  includes:\n    - extra.h\n",
    "includes_c": LOADED_API_AND_OTA + "esphome:\n  name: x\n  includes_c:\n    - extra.c\n",
    "libraries": LOADED_API_AND_OTA + "esphome:\n  name: x\n  libraries:\n    - someone/somelib\n",
    "platformio_options_lib_deps": (LOADED_API_AND_OTA
                                    + "esphome:\n  platformio_options:\n    lib_deps:\n      - someone/something\n"),
    "platformio_options_holding_an_option": (LOADED_API_AND_OTA
                                             + "esphome:\n  platformio_options:\n    upload_speed: 115200\n"),
    "build_flags": LOADED_API_AND_OTA + "esphome:\n  name: x\n  build_flags:\n    - -DX=1\n",
    "environment_variables": (LOADED_API_AND_OTA + "esphome:\n  name: x\n  environment_variables:\n"
                              "    PLATFORMIO_BUILD_FLAGS: -DX=1\n"),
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
    "web_server": "10: web_server is not a key an example may hold",
    "ota_as_a_text": "5: under ota:, only platform: esphome, not web_server",
    "ota_item_without_a_platform": "6: under ota:, only platform: esphome, not none",
    "ota_platform_with_a_tag": "6: under ota:, only platform: esphome, not esphome",
    "switch_as_a_mapping": "11: under switch:, only platform: ceza_modbus, not template",
    "sensor_without_an_item": "10: sensor: without platform: ceza_modbus",
    "platform_under_uart": "12: under uart:, an example holds no platform",
    "switch_turn_on_at_connect": "13: switch.turn_on is not a key an example may hold",
    "lambda_uart_write_bytes": "14: not a lambda an example may hold: its text is not in EXAMPLE_LAMBDAS",
    "script_parameter": "12: script: parameters: an example's script takes no parameter",
    "platformio_options_lib_deps": "11: esphome: platformio_options: an example sets no PlatformIO option",
    "build_flags": "12: esphome: build_flags: an example sets no compiler flag",
    "environment_variables": "12: esphome: environment_variables: an example sets no variable of the build",
}
# The planted breaks the read of the example as written reads too: both reads give the same problem
PLANTED_ON_BOTH_READS = (
    "api_actions", "api_services", "api_actions_under_a_list", "api_without_a_key", "api_with_an_empty_key",
    "ota_web_server", "ota_esphome_without_encryption", "ota_as_a_text", "ota_without_an_item", "ota_item_as_a_text",
    "ota_item_without_a_platform", "ota_http_request_as_a_mapping", "template_switch_that_restores_nothing",
    "uart_button", "sensor_without_an_item", "platform_under_uart", "platform_under_a_mapping",
    "switch_turn_on_at_connect", "homeassistant_action_at_boot", "logger_log_at_boot", "top_level_key_with_a_dot",
    "key_with_another_character", "lambda_by_a_made_up_variable", "lambda_uart_write_bytes",
    "lambda_set_read_only", "listed_lambda_with_a_sign_changed", "lambda_tag_on_a_delay", "script_parameter",
    "script_as_a_mapping_with_a_parameter", "web_server", "includes", "includes_c", "libraries",
    "platformio_options_lib_deps", "platformio_options_holding_an_option", "build_flags", "environment_variables",
    "framework_components", "framework_source", "framework_platform_version", "secret_on_the_access_point",
    "secret_as_a_key", "secret_on_a_name",
)
# Outputs of `esphome config` the check must pass: forms near a rule that break none
PLANTED_LOADED_PASSES = {
    "defaults": LOADED_API_AND_OTA + "esphome:\n  name: x\n  platformio_options: {}\n  includes: []\n"
                "  includes_c: []\n  libraries: []\n  build_flags: []\n  environment_variables: {}\n"
                "esp32:\n  framework:\n    type: esp-idf\n    components: []\n",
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
    "tag_words_in_a_block_text": (LOADED_API_AND_OTA + "esphome:\n  name: x\n  comment: |-\n"
                                  "    // neither !secret nor !include x is YAML here\n"),
    "secret_words_in_a_string": LOADED_API_AND_OTA + "esphome:\n  name: x\n  comment: see !secret wifi_ssid\n",
    "component_entities_without_restore_mode": LOADED_API_AND_OTA + (
        "switch:\n  - platform: ceza_modbus\n    stove:\n      name: Stove\n"
        "climate:\n  - platform: ceza_modbus\n    name: ''\n"),
    "listed_lambda_in_a_clip_block": loaded_boot_step(
        "lambda: !lambda |\n            return ceza_modbus::is_connected();"),
    "ota_esphome_as_a_mapping": LOADED_API + "ota:\n  platform: esphome\n  encryption:\n",
    "no_ota": LOADED_API,
    "alias_of_a_list": LOADED_API_AND_OTA + ("esphome:\n  name: x\n  on_boot: &actions\n    - delay: 1s\n"
                                             "  on_shutdown: *actions\n"),
    "literal_tag_on_each_kind": LOADED_API_AND_OTA + (
        "esphome:\n  name: x\n  comment: !literal 'x ${name}'\n  on_boot: !literal\n    - delay: 1s\n"
        "  project: !literal\n    name: a.b\n    version: '1'\n"),
    "each_kind_of_value": LOADED_API_AND_OTA + (
        "substitutions:\n  built: 2026-12-23\nlogger:\n  level: INFO\n  baud_rate: 115200\n"
        "  deassert_rts_dtr: false\n  hardware_uart: null\n  tx_buffer_size: 1.5\n  logs: {}\n  initial_level: ''\n"),
    "hidden_value": LOADED_API_AND_OTA + LOADED_WIFI_NETWORKS + "  ap:\n    ssid: \\033[8mfallback\\033[28m\n",
    "two_keys_an_int_and_its_text": LOADED_API_AND_OTA + "logger:\n  logs:\n    1: INFO\n    '1': ERROR\n",
    "atom_lite_script": LOADED_API_AND_OTA + LOADED_ATOM_LITE_SCRIPT,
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

    def test_a_secret_on_a_lambda_also_breaks_the_lambda_rule_as_written(self):
        self.assertEqual(STOVE_SAFETY.example_problems(OUTPUT, PLANTED_LOADED_BREAKS["secret_on_a_lambda"]),
                         [f"{OUTPUT}:14: not a lambda an example may hold: its text is not in EXAMPLE_LAMBDAS",
                          f"{OUTPUT}:{PLANTED_LOADED_MESSAGES['secret_on_a_lambda']}"])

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
