"""Fails when a stove file's refresh list misses a polled entity, or names one that is not polled.

A stove file (stoves/*.yaml) ends with an interval that calls `.update()` on every entity with an
`update_interval`, so a new value shows at once. An entity left out would show it up to 15 s late.
"""

import re
import sys
from pathlib import Path

STOVES = Path(__file__).resolve().parent.parent / "stoves"
ENTITY_START = re.compile(r"^  - platform: ")
ENTITY_ID = re.compile(r"^    id: (\w+)")
UPDATE_INTERVAL = re.compile(r"^    update_interval: (?!never)")
REFRESHED = re.compile(r"id\((\w+)\)\.update\(\)")


def polled_entities(text: str) -> list[str]:
    """The ids of the entities that have an update_interval."""
    polled, entity_id, is_polled = [], None, False
    for line in [*text.splitlines(), "  - platform: end"]:
        if ENTITY_START.match(line) or (line and not line.startswith(" ")):
            if entity_id and is_polled:
                polled.append(entity_id)
            entity_id, is_polled = None, False
        found = ENTITY_ID.match(line)
        if found:
            entity_id = found.group(1)
        if UPDATE_INTERVAL.match(line):
            is_polled = True
    return polled


def problems() -> list[str]:
    found = []
    for path in sorted(STOVES.glob("*.yaml")):
        text = path.read_text(encoding="utf-8-sig")
        polled, refreshed = set(polled_entities(text)), set(REFRESHED.findall(text))
        found += [f"{path.name}: {entity_id} is polled and not in the refresh list" for entity_id in sorted(polled - refreshed)]
        found += [f"{path.name}: {entity_id} is in the refresh list and not polled" for entity_id in sorted(refreshed - polled)]
        if not polled:
            found.append(f"{path.name}: no polled entity found")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print(f"refresh lists: {'complete' if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)
