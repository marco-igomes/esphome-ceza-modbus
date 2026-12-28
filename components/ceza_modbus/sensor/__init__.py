"""The component's sensors, by key: readings of the stove, and the counters since boot."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor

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

StoveSensor = ceza_modbus_ns.class_("StoveSensor", sensor.Sensor, cg.PollingComponent)
StoveCounterSensor = ceza_modbus_ns.class_("StoveCounterSensor", sensor.Sensor, cg.PollingComponent)
SensorReading = ceza_modbus_ns.enum("SensorReading", is_class=True)
Counter = ceza_modbus_ns.enum("Counter", is_class=True)

COUNTER_UPDATE_INTERVAL = "60s"
SCHEMA_KEYS = ("unit_of_measurement", "icon", "accuracy_decimals", "device_class", "state_class", "entity_category")

# Each reading: its default name, what it reads, and the defaults of its options
SENSORS = {
    # The stove's own room probe
    "room_temperature": {
        "name": "Room temperature", "reading": "CODE", "code": "D508", "unit_of_measurement": "°C",
        "device_class": "temperature", "state_class": "measurement", "accuracy_decimals": 1,
    },
    "fumes_temperature": {
        "name": "Fumes temperature", "reading": "CODE", "code": "D507", "unit_of_measurement": "°C",
        "device_class": "temperature", "state_class": "measurement", "accuracy_decimals": 0,
    },
    # The measured speed of the fumes extractor
    "fumes_extractor_speed": {
        "name": "Fumes extractor speed", "reading": "CODE", "code": "D506", "icon": "mdi:fan-chevron-up",
        "unit_of_measurement": "rpm", "state_class": "measurement", "accuracy_decimals": 0,
    },
    # The speed the stove asks of the fumes extractor
    "fumes_extractor_target_speed": {
        "name": "Fumes extractor target speed", "reading": "CODE", "code": "D155", "icon": "mdi:fan-chevron-up",
        "unit_of_measurement": "rpm", "state_class": "measurement", "accuracy_decimals": 0,
    },
    # Computed by the stove, proportional to the feeder ratio
    "pellet_consumption": {
        "name": "Pellet consumption", "reading": "CODE", "code": "D520", "icon": "mdi:grain",
        "unit_of_measurement": "kg/h", "state_class": "measurement", "accuracy_decimals": 2,
    },
    # The hours the stove has been switched on (F000) over its whole life, burning or not
    "operating_hours": {
        "name": "Operating hours", "reading": "CODE", "code": "D004", "unit_of_measurement": "h",
        "device_class": "duration", "state_class": "total_increasing", "accuracy_decimals": 0,
        "entity_category": "diagnostic",
    },
    # Hours of the last run the board recorded; counts only while the stove reads burning
    "current_on_time": {
        "name": "Current on time", "reading": "CURRENT_ON_TIME", "unit_of_measurement": "h",
        "device_class": "duration", "state_class": "measurement", "accuracy_decimals": 2,
    },
    # C101 less D005: below zero once the service is overdue
    "hours_until_service": {
        "name": "Hours until service", "reading": "HOURS_UNTIL_SERVICE", "unit_of_measurement": "h",
        "device_class": "duration", "state_class": "measurement", "accuracy_decimals": 0,
        "entity_category": "diagnostic",
    },
    # The speed the stove asks of the room fan
    "room_fan_speed": {
        "name": "Room fan speed", "reading": "CODE", "code": "D152", "icon": "mdi:fan",
        "unit_of_measurement": "rpm", "state_class": "measurement", "accuracy_decimals": 0,
    },
    # D154, the combustion airflow the stove asks for
    "combustion_airflow": {
        "name": "Combustion airflow", "reading": "COMBUSTION_AIRFLOW", "unit_of_measurement": "m³/h",
        "device_class": "volume_flow_rate", "state_class": "measurement", "accuracy_decimals": 0,
    },
    # D150 and D151: how long the pellet feeder runs and rests in each cycle
    "pellet_feeder_ratio": {
        "name": "Pellet feeder ratio", "reading": "PELLET_FEEDER_RATIO", "icon": "mdi:grain",
        "unit_of_measurement": "%", "state_class": "measurement", "accuracy_decimals": 0,
    },
}

# Each counter since boot: its default name, which counter, and the defaults of its options
COUNTERS = {
    # Requests sent, and those among them with no valid answer
    "stove_request_count": {
        "name": "Stove request count", "counter": "REQUESTS", "icon": "mdi:counter",
        "state_class": "total_increasing", "accuracy_decimals": 0, "entity_category": "diagnostic",
    },
    "stove_failed_request_count": {
        "name": "Stove failed request count", "counter": "FAILED_REQUESTS", "icon": "mdi:counter",
        "state_class": "total_increasing", "accuracy_decimals": 0, "entity_category": "diagnostic",
    },
    # Commands the bus took, sent or not
    "stove_command_count": {
        "name": "Stove command count", "counter": "COMMANDS", "icon": "mdi:counter",
        "state_class": "total_increasing", "accuracy_decimals": 0, "entity_category": "diagnostic",
    },
}


def _key_schema(row, class_, update_interval):
    return cv.All(
        with_defaults(entity_defaults(row)),
        sensor.sensor_schema(class_, **schema_options(row, SCHEMA_KEYS)).extend(
            cv.polling_component_schema(update_interval)
        ),
    )


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_CEZA_MODBUS_ID): cv.use_id(CezaModbus),
        **{cv.Optional(key): _key_schema(row, StoveSensor, UPDATE_INTERVAL) for key, row in SENSORS.items()},
        **{
            cv.Optional(key): _key_schema(row, StoveCounterSensor, COUNTER_UPDATE_INTERVAL)
            for key, row in COUNTERS.items()
        },
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
    for key, row in SENSORS.items():
        if key not in config:
            continue
        var = await sensor.new_sensor(config[key], hub)
        await cg.register_component(var, config[key])
        cg.add(var.set_reading(getattr(SensorReading, row["reading"])))
        if "code" in row:
            cg.add(var.set_code(row["code"]))
    for key, row in COUNTERS.items():
        if key not in config:
            continue
        var = await sensor.new_sensor(config[key])
        await cg.register_component(var, config[key])
        cg.add(var.set_counter(getattr(Counter, row["counter"])))
