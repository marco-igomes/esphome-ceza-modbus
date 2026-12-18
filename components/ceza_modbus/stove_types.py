"""Kinds of stove: the limits each kind has when a device file sets none."""

STOVE_TYPES = {
    "air_pellet_insert": {
        "highest_power_level": 5,
        "room_fan_automatic_level": 6,
        "target_temperature_min": 5,
        "target_temperature_max": 40,
        "steps_min": -10,
        "steps_max": 10,
        "service_interval_max_hours": 50000,
    },
}
DEFAULT_STOVE_TYPE = "air_pellet_insert"
