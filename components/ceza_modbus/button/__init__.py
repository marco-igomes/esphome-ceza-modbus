"""The component's buttons, by key: one command of the stove each, or a log of the values."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button

from .. import CONF_CEZA_MODBUS_ID, CezaModbus, ceza_modbus_ns, entity_defaults, schema_options, with_defaults

DEPENDENCIES = ["ceza_modbus"]

StoveButton = ceza_modbus_ns.class_("StoveButton", button.Button)
ButtonAction = ceza_modbus_ns.enum("ButtonAction", is_class=True)

SCHEMA_KEYS = ("icon", "entity_category")

# Each button: its default name, what it does, and the defaults of its options
BUTTONS = {
    # D012 = 0: clears the alarm
    "clear_alarm": {"name": "Clear alarm", "action": "CLEAR_ALARM", "icon": "mdi:alert-remove-outline"},
    # D005 = 0: resets the hours since the last service; the operating hours (D004) stay
    "reset_service_time": {
        "name": "Reset service time", "action": "RESET_SERVICE_TIME", "icon": "mdi:wrench-clock",
        "entity_category": "config",
    },
    # Logs every code of the table with its value, and the limits of the settings, at INFO; sends nothing
    "log_stove_values": {
        "name": "Log stove values", "action": "LOG_VALUES", "icon": "mdi:text-box-search-outline",
        "entity_category": "diagnostic",
    },
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_CEZA_MODBUS_ID): cv.use_id(CezaModbus),
        **{
            cv.Optional(key): cv.All(
                with_defaults(entity_defaults(row)),
                button.button_schema(StoveButton, **schema_options(row, SCHEMA_KEYS)),
            )
            for key, row in BUTTONS.items()
        },
    }
)


async def to_code(config):
    # The hub comes first: its setup starts the stove the buttons send through
    await cg.get_variable(config[CONF_CEZA_MODBUS_ID])
    for key, row in BUTTONS.items():
        if key not in config:
            continue
        var = await button.new_button(config[key])
        cg.add(var.set_action(getattr(ButtonAction, row["action"])))
        cg.add(var.set_source(f"button {row['name']}"))
