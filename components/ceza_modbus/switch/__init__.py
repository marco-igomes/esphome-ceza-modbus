"""The component's switches, by key: on/off codes of the stove. None restores a state at boot."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch
from esphome.const import CONF_INITIAL_STATE, CONF_RESTORE_MODE, CONF_RESTORE_STATE

from .. import CONF_CEZA_MODBUS_ID, CezaModbus, ceza_modbus_ns, entity_defaults, schema_options, with_defaults

DEPENDENCIES = ["ceza_modbus"]

StoveSwitch = ceza_modbus_ns.class_("StoveSwitch", switch.Switch, cg.Component)

SCHEMA_KEYS = ("icon", "entity_category")
# What the switch class does at boot: nothing
DEFAULT_RESTORE_MODE = "DISABLED"

# Each switch: its default name, its code, and the defaults of its options
SWITCHES = {
    # Starts and stops the stove; "on" is a stove start
    "stove": {"name": "Stove", "code": "F000", "icon": "mdi:fireplace"},
    # The manual's "eco": at the target the stove goes to its lowest power, then off; "off" can relight it
    "eco_stop": {"name": "Eco stop", "code": "F004", "icon": "mdi:leaf"},
    # The manual's "TErA"; "off" can relight the stove
    "room_thermostat": {
        "name": "Room thermostat", "code": "F003", "icon": "mdi:thermostat", "entity_category": "config",
    },
    # The manual's "CApe": runs the pellet feeder to fill its channel; only with the stove off
    "pellet_loading": {
        "name": "Pellet loading", "code": "D100", "icon": "mdi:grain", "entity_category": "config",
    },
    # The manual's "liMp": runs the fumes extractor to clean the burn pot; only with the stove off
    "burner_cleaning": {
        "name": "Burner cleaning", "code": "D104", "icon": "mdi:broom", "entity_category": "config",
    },
}


# The keys of ESPHome's switch schema that set a state at boot
BOOT_STATE_KEYS = (CONF_RESTORE_MODE, CONF_INITIAL_STATE, CONF_RESTORE_STATE)


def no_boot_state(value):
    """Refuses each key that sets a state at boot: a stove switch sends no command at boot."""
    if isinstance(value, dict):
        for key in BOOT_STATE_KEYS:
            if key in value:
                raise cv.Invalid(f"a stove switch sends no command at boot: remove {key}", path=[key])
    return value


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_CEZA_MODBUS_ID): cv.use_id(CezaModbus),
        **{
            cv.Optional(key): cv.All(
                with_defaults(entity_defaults(row)),
                no_boot_state,
                switch.switch_schema(
                    StoveSwitch,
                    block_inverted=True,
                    default_restore_mode=DEFAULT_RESTORE_MODE,
                    **schema_options(row, SCHEMA_KEYS),
                ).extend(cv.COMPONENT_SCHEMA),
            )
            for key, row in SWITCHES.items()
        },
    }
)


async def to_code(config):
    # The hub comes first: its setup starts the stove the switches send through
    await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
    for key, row in SWITCHES.items():
        if key not in config:
            continue
        var = await switch.new_switch(config[key])
        await cg.register_component(var, config[key])
        cg.add(var.set_code(row["code"]))
        cg.add(var.set_source(f"switch {row['name']}"))
