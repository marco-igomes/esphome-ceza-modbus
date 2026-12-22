"""The component's binary sensors, by key: on/off codes of the stove, the link to it, and where its limits came from."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor

from .. import CONF_CEZA_MODBUS_ID, CezaModbus, ceza_modbus_ns, entity_defaults, schema_options, with_defaults

DEPENDENCIES = ["ceza_modbus"]

StoveBinarySensor = ceza_modbus_ns.class_("StoveBinarySensor", binary_sensor.BinarySensor, cg.Component)
BinaryReading = ceza_modbus_ns.enum("BinaryReading", is_class=True)

SCHEMA_KEYS = ("icon", "device_class", "entity_category")
LIMITS_FROM_STOVE_KEY = "limits_from_stove"

# Each binary sensor: its default name, what it reads, and the defaults of its options
BINARY_SENSORS = {
    # D012 above 0
    "stove_alarm": {"name": "Stove alarm", "reading": "CODE", "code": "D012", "device_class": "problem"},
    # D005 passed C101: a notice only, the stove keeps working
    "service_due": {
        "name": "Service due", "reading": "CODE", "code": "D402", "device_class": "problem",
        "entity_category": "diagnostic",
    },
    # On while the stove answers
    "stove_connected": {
        "name": "Stove connected", "reading": "CONNECTED", "device_class": "connectivity",
        "entity_category": "diagnostic",
    },
}

# On while the stove gives the limits the entities took at this boot; off with none, or while the stove's limits are
# unread or other than at boot. Published by the hub
LIMITS_FROM_STOVE = {"name": "Limits from stove", "icon": "mdi:tune-variant", "entity_category": "diagnostic"}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_CEZA_MODBUS_ID): cv.use_id(CezaModbus),
        **{
            cv.Optional(key): cv.All(
                with_defaults(entity_defaults(row)),
                binary_sensor.binary_sensor_schema(StoveBinarySensor, **schema_options(row, SCHEMA_KEYS)).extend(
                    cv.COMPONENT_SCHEMA
                ),
            )
            for key, row in BINARY_SENSORS.items()
        },
        cv.Optional(LIMITS_FROM_STOVE_KEY): cv.All(
            with_defaults(entity_defaults(LIMITS_FROM_STOVE)),
            binary_sensor.binary_sensor_schema(**schema_options(LIMITS_FROM_STOVE, SCHEMA_KEYS)),
        ),
    }
)


async def to_code(config):
    for key, row in BINARY_SENSORS.items():
        if key not in config:
            continue
        var = await binary_sensor.new_binary_sensor(config[key])
        await cg.register_component(var, config[key])
        cg.add(var.set_reading(getattr(BinaryReading, row["reading"])))
        if "code" in row:
            cg.add(var.set_code(row["code"]))
    if LIMITS_FROM_STOVE_KEY in config:
        hub = await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
        var = await binary_sensor.new_binary_sensor(config[LIMITS_FROM_STOVE_KEY])
        cg.add(hub.set_limits_from_stove_binary_sensor(var))
