"""The component's text sensors, by key: codes of the stove as text, the result of the last command, and the
stove's limits in use."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text_sensor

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

StoveTextSensor = ceza_modbus_ns.class_("StoveTextSensor", text_sensor.TextSensor, cg.PollingComponent)
TextConversion = ceza_modbus_ns.enum("TextConversion", is_class=True)

SCHEMA_KEYS = ("icon", "entity_category")
COMMAND_RESULT_KEY = "stove_last_command_result"
STOVE_LIMITS_KEY = "stove_limits"

# Each text sensor: its default name, its code, how its number becomes text, and the defaults of its options
TEXT_SENSORS = {
    "stove_state": {"name": "Stove state", "code": "D009", "conversion": "STATE", "icon": "mdi:fireplace"},
    # The step the stove is in, finer than its state
    "stove_logic_state_code": {
        "name": "Stove logic state code", "code": "D006", "conversion": "NONE", "icon": "mdi:state-machine",
        "entity_category": "diagnostic",
    },
    # The level whose parameters the stove runs; while the fire is on, the power level, from 16 for level 1
    "stove_execution_state_code": {
        "name": "Stove execution state code", "code": "D007", "conversion": "NONE", "icon": "mdi:state-machine",
        "entity_category": "diagnostic",
    },
    # 0 when there is no alarm
    "stove_alarm_code": {
        "name": "Stove alarm code", "code": "D012", "conversion": "NONE", "icon": "mdi:alert-circle-outline",
        "entity_category": "diagnostic",
    },
    "stove_alarm_message": {
        "name": "Stove alarm message", "code": "D012", "conversion": "ALARM", "icon": "mdi:alert-circle-outline",
    },
    # Shown so an owner can check it: writes are refused unless the table lists it or allow_unknown_firmware is set
    "stove_firmware_code": {
        "name": "Stove firmware code", "code": "D002", "conversion": "NONE", "icon": "mdi:chip",
        "entity_category": "diagnostic",
    },
    # The parameter set the stove was given at the factory
    "stove_parameters_code": {
        "name": "Stove parameters code", "code": "D011", "conversion": "NONE", "icon": "mdi:chip",
        "entity_category": "diagnostic",
    },
}

# "<code>=<value> confirmed", or why not: published as each command ends, never polled
COMMAND_RESULT = {
    "name": "Stove last command result", "icon": "mdi:message-check-outline", "entity_category": "diagnostic",
}

# The limits the entities' ranges and lists come from, as one line, or "none": published by the hub
STOVE_LIMITS = {"name": "Stove limits", "icon": "mdi:tune-variant", "entity_category": "diagnostic"}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_CEZA_MODBUS_ID): cv.use_id(CezaModbus),
        **{
            cv.Optional(key): cv.All(
                with_defaults(entity_defaults(row)),
                text_sensor.text_sensor_schema(StoveTextSensor, **schema_options(row, SCHEMA_KEYS)).extend(
                    cv.polling_component_schema(UPDATE_INTERVAL)
                ),
            )
            for key, row in TEXT_SENSORS.items()
        },
        cv.Optional(COMMAND_RESULT_KEY): cv.All(
            with_defaults(entity_defaults(COMMAND_RESULT)),
            text_sensor.text_sensor_schema(**schema_options(COMMAND_RESULT, SCHEMA_KEYS)),
        ),
        cv.Optional(STOVE_LIMITS_KEY): cv.All(
            with_defaults(entity_defaults(STOVE_LIMITS)),
            text_sensor.text_sensor_schema(**schema_options(STOVE_LIMITS, SCHEMA_KEYS)),
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
    for key, row in TEXT_SENSORS.items():
        if key not in config:
            continue
        var = await text_sensor.new_text_sensor(config[key], hub)
        await cg.register_component(var, config[key])
        cg.add(var.set_code(row["code"]))
        cg.add(var.set_conversion(getattr(TextConversion, row["conversion"])))
    if COMMAND_RESULT_KEY in config:
        var = await text_sensor.new_text_sensor(config[COMMAND_RESULT_KEY])
        cg.add(hub.set_command_result_text_sensor(var))
    if STOVE_LIMITS_KEY in config:
        var = await text_sensor.new_text_sensor(config[STOVE_LIMITS_KEY])
        cg.add(hub.set_stove_limits_text_sensor(var))
