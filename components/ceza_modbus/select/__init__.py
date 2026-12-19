"""The component's selects, by key: on/off codes of the stove shown as two options."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select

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

StoveSelect = ceza_modbus_ns.class_("StoveSelect", select.Select, cg.PollingComponent)

SCHEMA_KEYS = ("icon", "entity_category")

# Each select: its default name, its code, its two options in the order of the code's values 0 and 1, and the
# defaults of its options
SELECTS = {
    # Who sets the power: manual the power level E600, automatic the target E001
    "stove_mode": {"name": "Stove mode", "code": "F001", "options": ["manual", "automatic"], "icon": "mdi:cog-play"},
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_CEZA_MODBUS_ID): cv.use_id(CezaModbus),
        **{
            cv.Optional(key): cv.All(
                with_defaults(entity_defaults(row)),
                select.select_schema(StoveSelect, **schema_options(row, SCHEMA_KEYS)).extend(
                    cv.polling_component_schema(UPDATE_INTERVAL)
                ),
            )
            for key, row in SELECTS.items()
        },
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
    for key, row in SELECTS.items():
        if key not in config:
            continue
        var = await select.new_select(config[key], hub, options=row["options"])
        await cg.register_component(var, config[key])
        cg.add(var.set_code(row["code"]))
        cg.add(var.set_source(f"select {row['name']}"))
