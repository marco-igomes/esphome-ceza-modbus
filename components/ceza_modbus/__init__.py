"""ceza_modbus: an ESP32 as the Modbus RTU master of a pellet stove with a Ceza controller.

The hub's options, and the helpers the entity platforms share. Each platform file lists its entity keys.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.components import time as time_, uart
from esphome.const import CONF_ID, CONF_NAME, CONF_RX_BUFFER_SIZE, CONF_TIME_ID, CONF_UART_ID
from esphome.core import CORE

DOMAIN = "ceza_modbus"
DEPENDENCIES = ["uart", "time", "wifi"]
# Every header of the folder is compiled, the entity classes too
AUTO_LOAD = ["sensor", "binary_sensor", "text_sensor", "number", "select", "switch", "button", "climate"]
# One stove per board
MULTI_CONF = False

CONF_CEZA_MODBUS_ID = "ceza_modbus_id"
CONF_READ_ONLY = "read_only"
CONF_ALLOW_UNKNOWN_FIRMWARE = "allow_unknown_firmware"
CONF_SEND_BOARD_INFO = "send_board_info"
CONF_HIGHEST_POWER_LEVEL = "highest_power_level"
CONF_ROOM_FAN_AUTOMATIC_LEVEL = "room_fan_automatic_level"
CONF_TARGET_TEMPERATURE_MIN = "target_temperature_min"
CONF_TARGET_TEMPERATURE_MAX = "target_temperature_max"
CONF_STEPS_MIN = "steps_min"
CONF_STEPS_MAX = "steps_max"
CONF_SERVICE_INTERVAL_MAX_HOURS = "service_interval_max_hours"

# The stove's line: Modbus RTU at 19200 baud, 8 data bits, no parity, 1 stop bit
STOVE_BAUD_RATE = 19200
STOVE_DATA_BITS = 8
STOVE_PARITY = "NONE"
STOVE_STOP_BITS = 1
UART_RX_BUFFER_SIZE_MIN = 1024

ceza_modbus_ns = cg.global_ns.namespace("ceza_modbus")
CezaModbus = ceza_modbus_ns.class_("CezaModbus", cg.Component)


def _min_below_max(min_key, max_key):
    def validator(config):
        if config[min_key] >= config[max_key]:
            raise cv.Invalid(f"{min_key} must be below {max_key}", path=[min_key])
        return config

    return validator


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(CezaModbus),
            cv.GenerateID(CONF_UART_ID): cv.use_id(uart.UARTComponent),
            cv.GenerateID(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
            cv.Optional(CONF_READ_ONLY, default=True): cv.boolean,
            cv.Optional(CONF_ALLOW_UNKNOWN_FIRMWARE, default=False): cv.boolean,
            cv.Optional(CONF_SEND_BOARD_INFO, default=False): cv.boolean,
            # E600: the thermostat's presets are one digit, PL1 to PL9
            cv.Optional(CONF_HIGHEST_POWER_LEVEL, default=5): cv.int_range(min=1, max=9),
            # E601: the level that means automatic; the fixed levels below it are one digit
            cv.Optional(CONF_ROOM_FAN_AUTOMATIC_LEVEL, default=6): cv.int_range(min=2, max=10),
            # E001, °C
            cv.Optional(CONF_TARGET_TEMPERATURE_MIN, default=5): cv.int_,
            cv.Optional(CONF_TARGET_TEMPERATURE_MAX, default=40): cv.int_,
            # E615 to E618, in the stove's own steps
            cv.Optional(CONF_STEPS_MIN, default=-10): cv.int_,
            cv.Optional(CONF_STEPS_MAX, default=10): cv.int_,
            # C101, hours
            cv.Optional(CONF_SERVICE_INTERVAL_MAX_HOURS, default=50000): cv.int_range(min=0),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
    cv.require_esphome_version(2026, 11, 3),
    _min_below_max(CONF_TARGET_TEMPERATURE_MIN, CONF_TARGET_TEMPERATURE_MAX),
    _min_below_max(CONF_STEPS_MIN, CONF_STEPS_MAX),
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
    # Each schema reads the uart by its id: neither may get the other's output
    _UART_SETTINGS_SCHEMA(config)
    _UART_BUFFER_SCHEMA(config)
    return config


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
    """The defaults of an entity key's row: its name, and its mode when it has one."""
    defaults = {CONF_NAME: row["name"]}
    if "mode" in row:
        defaults["mode"] = row["mode"]
    return defaults


def schema_options(row, keys):
    """The row's values for the keyword arguments of an ESPHome entity schema, such as `icon`."""
    return {key: row[key] for key in keys if key in row}


def hub_options():
    """The hub's validated options, for a platform's code."""
    return CORE.config[DOMAIN]


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_uart(await cg.get_variable(config[CONF_UART_ID])))
    cg.add(var.set_time(await cg.get_variable(config[CONF_TIME_ID])))
    cg.add(var.set_read_only(config[CONF_READ_ONLY]))
    cg.add(var.set_allow_unknown_firmware(config[CONF_ALLOW_UNKNOWN_FIRMWARE]))
    cg.add(var.set_send_board_info(config[CONF_SEND_BOARD_INFO]))
    cg.add(var.set_highest_power_level(config[CONF_HIGHEST_POWER_LEVEL]))
    cg.add(var.set_room_fan_automatic_level(config[CONF_ROOM_FAN_AUTOMATIC_LEVEL]))
