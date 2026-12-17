"""Fails when a stove file's thermostat lists do not match its substitutions.

A stove file (stoves/*.yaml) with a climate entity lists its power presets and room fan levels by hand. The
presets must be PL1 to stove_highest_power_level, the custom fan modes 1 to one below
stove_room_fan_automatic_level, or a level the stove has would be missing from the thermostat, or one it has not
would be offered. The thermostat reads a level as one digit, so the highest power level is at most 9 and the
automatic room fan level at most 10.
"""

# Keeps the type hints as text, so `list[str] | None` also runs on Python 3.9
from __future__ import annotations

import re
import sys
from pathlib import Path

STOVES = Path(__file__).resolve().parent.parent / "stoves"
# A number, bare or in double or single quotes
SUBSTITUTION = re.compile(r"""^  (\w+): ["']?(-?\d+)["']?(?:\s|$)""", re.MULTILINE)
HIGHEST_POWER_LEVEL_MAX = 9
AUTOMATIC_ROOM_FAN_LEVEL_MAX = 10
LIST_ITEM = re.compile(r'^      - "?([\w]+)"?\s*$')


def listed(text: str, key: str) -> list[str] | None:
    """The items of the list under `    <key>:`; None when the file has no such list."""
    lines = text.splitlines()
    for index, line in enumerate(lines):
        if line == f"    {key}:":
            items = []
            for item_line in lines[index + 1:]:
                found = LIST_ITEM.match(item_line)
                if not found:
                    break
                items.append(found.group(1))
            return items
    return None


def problems() -> list[str]:
    found = []
    for path in sorted(STOVES.glob("*.yaml")):
        text = path.read_text(encoding="utf-8-sig")
        if "\nclimate:" not in text:
            continue
        substitutions = dict(SUBSTITUTION.findall(text))
        try:
            highest_power_level = int(substitutions["stove_highest_power_level"])
            automatic_fan_level = int(substitutions["stove_room_fan_automatic_level"])
        except KeyError as missing:
            found.append(f"{path.name}: substitution {missing} not found")
            continue
        if highest_power_level > HIGHEST_POWER_LEVEL_MAX:
            found.append(f"{path.name}: stove_highest_power_level is over {HIGHEST_POWER_LEVEL_MAX}")
            continue
        if automatic_fan_level > AUTOMATIC_ROOM_FAN_LEVEL_MAX:
            found.append(f"{path.name}: stove_room_fan_automatic_level is over {AUTOMATIC_ROOM_FAN_LEVEL_MAX}")
            continue
        expected_presets = [f"PL{level}" for level in range(1, highest_power_level + 1)]
        expected_fan_modes = [str(level) for level in range(1, automatic_fan_level)]
        if listed(text, "custom_presets") != expected_presets:
            found.append(f"{path.name}: custom_presets should be {', '.join(expected_presets)}")
        if listed(text, "custom_fan_modes") != expected_fan_modes:
            found.append(f"{path.name}: custom_fan_modes should be {', '.join(expected_fan_modes)}")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print("climate lists: " + ("match the substitutions" if not found else f"{len(found)} to fix"))
    sys.exit(1 if found else 0)
