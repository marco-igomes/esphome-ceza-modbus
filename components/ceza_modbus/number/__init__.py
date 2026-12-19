"""The component's numbers, by key: settings of the stove. Each range comes from the hub's options."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import CONF_MODE

from .. import (
    CONF_CEZA_MODBUS_ID,
    UPDATE_INTERVAL,
    CezaModbus,
    ceza_modbus_ns,
    entity_defaults,
    hub_options,
    schema_options,
    with_defaults,
)

DEPENDENCIES = ["ceza_modbus"]

StoveNumber = ceza_modbus_ns.class_("StoveNumber", number.Number, cg.PollingComponent)

SCHEMA_KEYS = ("icon", "entity_category", "device_class", "unit_of_measurement")
# The mode of every number: a box to type a value in
NUMBER_MODE = "BOX"

# Each number: its default name, the code it reads, the codes one value is written to, its range (a number, or
# the name of a hub option), and the defaults of its options
NUMBERS = {
    # The room temperature the stove aims for; it decides the power in automatic mode only
    "target_temperature": {
        "name": "Target temperature", "code": "E001", "write_codes": ["E001"],
        "min": "target_temperature_min", "max": "target_temperature_max", "step": 1,
        "unit_of_measurement": "°C", "device_class": "temperature",
    },
    # The power level in manual mode, 1 the lowest; the stove's display shows pL1, pL2 and so on
    "power_level": {
        "name": "Power level", "code": "E600", "write_codes": ["E600"],
        "min": 1, "max": "highest_power_level", "step": 1,
        "icon": "mdi:fire",
    },
    # The room fan's level: the fixed levels, then the level that means automatic
    "room_fan_level": {
        "name": "Room fan level", "code": "E601", "write_codes": ["E601"],
        "min": 1, "max": "room_fan_automatic_level", "step": 1,
        "icon": "mdi:fan",
    },
    # The manual's "OAC": E616 while the stove runs, E615 while it starts and stops; one write sets both
    "combustion_air_offset": {
        "name": "Combustion air offset", "code": "E616", "write_codes": ["E615", "E616"],
        "min": "steps_min", "max": "steps_max", "step": 1,
        "icon": "mdi:weather-windy", "entity_category": "config",
    },
    # The manual's "rPel": E618 while the stove runs, E617 while it starts and stops; one write sets both
    "pellet_recipe": {
        "name": "Pellet recipe", "code": "E618", "write_codes": ["E617", "E618"],
        "min": "steps_min", "max": "steps_max", "step": 1,
        "icon": "mdi:grain", "entity_category": "config",
    },
    # The hours the stove has been on since the last service; 0 after a service
    "hours_since_service": {
        "name": "Hours since service", "code": "D005", "write_codes": ["D005"],
        "min": 0, "max": 65535, "step": 1,
        "icon": "mdi:wrench-clock", "unit_of_measurement": "h", "device_class": "duration",
        "entity_category": "config",
    },
    # The hours between two services; "Service due" turns on once D005 passes it, while the stove runs
    "service_interval": {
        "name": "Service interval", "code": "C101", "write_codes": ["C101"],
        "min": 0, "max": "service_interval_max_hours", "step": 100,
        "icon": "mdi:wrench-clock", "unit_of_measurement": "h", "device_class": "duration",
        "entity_category": "config",
    },
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_CEZA_MODBUS_ID): cv.use_id(CezaModbus),
        **{
            cv.Optional(key): cv.All(
                with_defaults({**entity_defaults(row), CONF_MODE: NUMBER_MODE}),
                number.number_schema(StoveNumber, **schema_options(row, SCHEMA_KEYS)).extend(
                    cv.polling_component_schema(UPDATE_INTERVAL)
                ),
            )
            for key, row in NUMBERS.items()
        },
    }
)


def _limit(value, options):
    """A range end: the number itself, or the hub option it names."""
    return options[value] if isinstance(value, str) else value


async def to_code(config):
    hub = await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
    options = hub_options()
    for key, row in NUMBERS.items():
        if key not in config:
            continue
        var = await number.new_number(
            config[key],
            hub,
            min_value=_limit(row["min"], options),
            max_value=_limit(row["max"], options),
            step=row["step"],
        )
        await cg.register_component(var, config[key])
        cg.add(var.set_code(row["code"]))
        cg.add(var.set_write_code(row["write_codes"][0]))
        if len(row["write_codes"]) > 1:
            cg.add(var.set_second_write_code(row["write_codes"][1]))
        cg.add(var.set_source(f"number {row['name']}"))
