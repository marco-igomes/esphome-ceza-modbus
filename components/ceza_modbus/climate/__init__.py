"""The component's thermostat: one climate entity. Its presets, fan modes and range come from the stove at boot."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import climate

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

StoveClimate = ceza_modbus_ns.class_("StoveClimate", climate.Climate, cg.PollingComponent)

SCHEMA_KEYS = ("icon",)

# No name: the device's main entity, which needs the device file's friendly_name
CLIMATE = {"name": "None", "icon": "mdi:fireplace"}

CONFIG_SCHEMA = cv.All(
    with_defaults(entity_defaults(CLIMATE)),
    climate.climate_schema(StoveClimate, **schema_options(CLIMATE, SCHEMA_KEYS))
    .extend(cv.polling_component_schema(UPDATE_INTERVAL))
    .extend({cv.GenerateID(CONF_CEZA_MODBUS_ID): cv.use_id(CezaModbus)}),
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
    var = await climate.new_climate(config, hub)
    await cg.register_component(var, config)
