"""The component's numbers, by key: settings of the stove. Most ranges come from the stove's own limits."""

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
    schema_options,
    with_defaults,
)

DEPENDENCIES = ["ceza_modbus"]

StoveNumber = ceza_modbus_ns.class_("StoveNumber", number.Number, cg.PollingComponent)

SCHEMA_KEYS = ("icon", "entity_category", "device_class", "unit_of_measurement")
# The mode of every number: a box to type a value in
NUMBER_MODE = "BOX"

# Each number: its default name, the code it reads, the codes one value is written to, its range (min and max, or
# the code whose limits the stove gives at boot), and the defaults of its options
NUMBERS = {
    # The room temperature the stove aims for; it decides the power in automatic mode only
    "target_temperature": {
        "name": "Target temperature", "code": "E001", "write_codes": ["E001"],
        "range_code": "E001", "step": 1,
        "unit_of_measurement": "°C", "device_class": "temperature",
    },
    # The power level in manual mode, 1 the lowest; the stove's display shows pL1, pL2 and so on
    "power_level": {
        "name": "Power level", "code": "E600", "write_codes": ["E600"],
        "range_code": "E600", "step": 1,
        "icon": "mdi:fire",
    },
    # The room fan's level: the fixed levels, then the level that means automatic
    "room_fan_level": {
        "name": "Room fan level", "code": "E601", "write_codes": ["E601"],
        "range_code": "E601", "step": 1,
        "icon": "mdi:fan",
    },
    # The manual's "OAC": E616 while the stove runs, E615 while it starts and stops; one write sets both
    "combustion_air_offset": {
        "name": "Combustion air offset", "code": "E616", "write_codes": ["E615", "E616"],
        "range_code": "E616", "step": 1,
        "icon": "mdi:weather-windy", "entity_category": "config",
    },
    # The manual's "rPel": E618 while the stove runs, E617 while it starts and stops; one write sets both
    "pellet_recipe": {
        "name": "Pellet recipe", "code": "E618", "write_codes": ["E617", "E618"],
        "range_code": "E618", "step": 1,
        "icon": "mdi:grain", "entity_category": "config",
    },
    # The hours the stove has been switched on (F000) since the last service, burning or not; 0 after a service
    "hours_since_service": {
        "name": "Hours since service", "code": "D005", "write_codes": ["D005"],
        "min": 0, "max": 65535, "step": 1,
        "icon": "mdi:wrench-clock", "unit_of_measurement": "h", "device_class": "duration",
        "entity_category": "config",
    },
    # The hours between two services; "Service due" turns on once D005 passes it, while F000 is 1
    "service_interval": {
        "name": "Service interval", "code": "C101", "write_codes": ["C101"],
        "range_code": "C101", "step": 100,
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


async def to_code(config):
    hub = await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
    for key, row in NUMBERS.items():
        if key not in config:
            continue
        # A stove range is set at boot, before any client connects
        var = await number.new_number(
            config[key], hub, min_value=row.get("min", 0), max_value=row.get("max", 0), step=row["step"]
        )
        await cg.register_component(var, config[key])
        cg.add(var.set_code(row["code"]))
        if "range_code" in row:
            cg.add(var.set_range_code(row["range_code"]))
        cg.add(var.set_write_code(row["write_codes"][0]))
        if len(row["write_codes"]) > 1:
            cg.add(var.set_second_write_code(row["write_codes"][1]))
        cg.add(var.set_source(f"number {row['name']}"))
