"""The component's thermostat: one climate entity. Its presets and fan modes come from the hub's options."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import climate

from .. import (
    CONF_CEZA_MODBUS_ID,
    CONF_HIGHEST_POWER_LEVEL,
    CONF_ROOM_FAN_AUTOMATIC_LEVEL,
    CONF_TARGET_TEMPERATURE_MAX,
    CONF_TARGET_TEMPERATURE_MIN,
    UPDATE_INTERVAL,
    CezaModbus,
    ceza_modbus_ns,
    entity_defaults,
    hub_options,
    schema_options,
    with_defaults,
)

DEPENDENCIES = ["ceza_modbus"]

StoveClimate = ceza_modbus_ns.class_("StoveClimate", climate.Climate, cg.PollingComponent)

SCHEMA_KEYS = ("icon",)
# The power level presets: PL1, PL2 and so on
POWER_PRESET_PREFIX = "PL"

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
    options = hub_options()
    var = await climate.new_climate(config, hub)
    await cg.register_component(var, config)
    cg.add(var.set_target_temperature_range(options[CONF_TARGET_TEMPERATURE_MIN], options[CONF_TARGET_TEMPERATURE_MAX]))
    fixed_room_fan_levels = range(1, options[CONF_ROOM_FAN_AUTOMATIC_LEVEL])
    climate.set_custom_fan_modes(var, [str(level) for level in fixed_room_fan_levels])
    power_levels = range(1, options[CONF_HIGHEST_POWER_LEVEL] + 1)
    climate.set_custom_presets(var, [f"{POWER_PRESET_PREFIX}{level}" for level in power_levels])
