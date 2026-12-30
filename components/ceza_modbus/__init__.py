"""ceza_modbus: an ESP32 as the Modbus RTU master of a pellet stove with a Ceza controller.

The hub's options, and the helpers the entity platforms share. Each platform file lists its entity keys.
It also builds for ESPHome's host platform, for the integration tests: there it reads no Wi-Fi.
"""

from pathlib import Path

import esphome.codegen as cg
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.components import esp32, time as time_, uart
from esphome.const import (
    CONF_ID,
    CONF_NAME,
    CONF_RX_BUFFER_SIZE,
    CONF_TIME_ID,
    CONF_UART_ID,
    PLATFORM_ESP32,
    PLATFORM_HOST,
)
from esphome.core import CORE

DOMAIN = "ceza_modbus"
# The ESP32 also needs wifi: FINAL_VALIDATE_SCHEMA checks it
DEPENDENCIES = ["uart", "time"]
# The entity domains the folder's own headers include; a device file's entities load the others
AUTO_LOAD = ["text_sensor", "binary_sensor", "climate"]
# One stove per board
MULTI_CONF = False

# Each table file of the folder, by its controller family: ceza-<family>-registers.h
CONTROLLER_FAMILIES = {
    path.name.removeprefix("ceza-").removesuffix("-registers.h"): path.name
    for path in sorted(Path(__file__).parent.glob("ceza-*-registers.h"))
}
DEFAULT_CONTROLLER_FAMILY = "ph2"

if DEFAULT_CONTROLLER_FAMILY not in CONTROLLER_FAMILIES:
    raise ValueError(f"{DOMAIN}: no table file ceza-{DEFAULT_CONTROLLER_FAMILY}-registers.h in its folder")

CONF_CEZA_MODBUS_ID = "ceza_modbus_id"
CONF_READ_ONLY = "read_only"
CONF_ALLOW_UNKNOWN_FIRMWARE = "allow_unknown_firmware"
CONF_SEND_BOARD_INFO = "send_board_info"
CONF_ALLOW_STOVE_TO_STAY_ON_DURING_ALARM = "allow_stove_to_stay_on_during_alarm"
CONF_CONTROLLER_FAMILY = "controller_family"

# The stove's line: Modbus RTU at 19200 baud, 8 data bits, no parity, 1 stop bit
STOVE_BAUD_RATE = 19200
STOVE_DATA_BITS = 8
STOVE_PARITY = "NONE"
STOVE_STOP_BITS = 1
UART_RX_BUFFER_SIZE_MIN = 1024

# The default update interval of the entities that also update at a refresh
UPDATE_INTERVAL = "15s"

ceza_modbus_ns = cg.global_ns.namespace("ceza_modbus")
CezaModbus = ceza_modbus_ns.class_("CezaModbus", cg.Component)


def _esp_idf_only(config):
    if CORE.is_esp32 and CORE.target_framework != esp32.FRAMEWORK_ESP_IDF:
        raise cv.Invalid("This component needs the ESP-IDF framework: set `framework: type: esp-idf`.")
    return config


def _choice(key, choices, default):
    """The schema of a key that picks one of `choices`: empty while there is one to pick from."""
    if len(choices) < 2:
        return {}
    return {cv.Optional(key, default=default): cv.one_of(*choices, lower=True)}


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(CezaModbus),
            cv.GenerateID(CONF_UART_ID): cv.use_id(uart.UARTComponent),
            cv.GenerateID(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
            cv.Optional(CONF_READ_ONLY, default=True): cv.boolean,
            cv.Optional(CONF_ALLOW_UNKNOWN_FIRMWARE, default=False): cv.boolean,
            cv.Optional(CONF_SEND_BOARD_INFO, default=False): cv.boolean,
            cv.Optional(CONF_ALLOW_STOVE_TO_STAY_ON_DURING_ALARM, default=False): cv.boolean,
            **_choice(CONF_CONTROLLER_FAMILY, CONTROLLER_FAMILIES, DEFAULT_CONTROLLER_FAMILY),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on([PLATFORM_ESP32, PLATFORM_HOST]),
    cv.require_esphome_version(2026, 11, 3),
    _esp_idf_only,
)


def _rx_buffer_size_check(uart_config):
    if uart_config[CONF_RX_BUFFER_SIZE] < UART_RX_BUFFER_SIZE_MIN:
        raise cv.Invalid(f"{DOMAIN} needs rx_buffer_size of at least {UART_RX_BUFFER_SIZE_MIN} on its uart")
    return uart_config


_UART_SETTINGS_SCHEMA = uart.final_validate_device_schema(
    DOMAIN,
    baud_rate=STOVE_BAUD_RATE,
    require_tx=True,
    require_rx=True,
    data_bits=STOVE_DATA_BITS,
    parity=STOVE_PARITY,
    stop_bits=STOVE_STOP_BITS,
)
_UART_BUFFER_SCHEMA = cv.Schema(
    {cv.Required(CONF_UART_ID): fv.id_declaration_match_schema(_rx_buffer_size_check)},
    extra=cv.ALLOW_EXTRA,
)


def FINAL_VALIDATE_SCHEMA(config):  # the name ESPHome looks for
    # The board info reads the ESP32's Wi-Fi; the host platform has none
    if CORE.is_esp32 and "wifi" not in fv.full_config.get():
        raise cv.Invalid(f"Component {DOMAIN} requires component wifi.")
    # Each schema reads the uart by its id: neither may get the other's output
    _UART_SETTINGS_SCHEMA(config)
    _UART_BUFFER_SCHEMA(config)
    return config


def _register_table_file(config):
    """The table file of the controller family the device file picks."""
    return CONTROLLER_FAMILIES[config.get(CONF_CONTROLLER_FAMILY, DEFAULT_CONTROLLER_FAMILY)]


def FILTER_SOURCE_FILES():  # the name ESPHome looks for
    """Leaves every table file but the picked one out of the build."""
    picked = _register_table_file(CORE.config[DOMAIN])
    return [file for file in CONTROLLER_FAMILIES.values() if file != picked]


def with_defaults(defaults):
    """A validator that gives an entity key the defaults the device file leaves out, such as its name.

    A key written with nothing under it gets them all; a value the device file writes wins.
    """

    def validator(value):
        if value is None:
            value = {}
        if not isinstance(value, dict):
            return value
        return {**defaults, **value}

    return validator


def entity_defaults(row):
    """The defaults of an entity key's row: its name."""
    return {CONF_NAME: row["name"]}


def schema_options(row, keys):
    """The row's values for the keyword arguments of an ESPHome entity schema, such as `icon`."""
    return {key: row[key] for key in keys if key in row}


async def to_code(config):
    cg.add_define("CEZA_TABLE_HEADER", _register_table_file(config))
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_uart(await cg.get_variable(config[CONF_UART_ID])))
    cg.add(var.set_time(await cg.get_variable(config[CONF_TIME_ID])))
    cg.add(var.set_read_only(config[CONF_READ_ONLY]))
    cg.add(var.set_allow_unknown_firmware(config[CONF_ALLOW_UNKNOWN_FIRMWARE]))
    cg.add(var.set_send_board_info(config[CONF_SEND_BOARD_INFO]))
    cg.add(var.set_allow_stove_to_stay_on_during_alarm(config[CONF_ALLOW_STOVE_TO_STAY_ON_DURING_ALARM]))
