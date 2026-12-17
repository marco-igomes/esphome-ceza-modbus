"""Fails when the board's time is not read through the substitution time_id.

  - the bus package core/bus/ceza-bus.yaml gives no default for time_id
  - a YAML file of this folder reads a time by an id other than ${time_id}, such as id(device_time).now()
  - an example device file (examples/*.yaml with packages:) has no `time:` entry with the id its time_id names:
    its own substitution, else the bus package's default
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
SKIPPED_FOLDERS = {"build", ".git", "__pycache__"}
BUS_PACKAGE = Path("core") / "bus" / "ceza-bus.yaml"

TIME_ID_SUBSTITUTION = re.compile(r"^  time_id: (\w+)", re.MULTILINE)
TIME_READ = re.compile(r"\bid\(([^()]*)\)\.now\(\)")
TIME_ID_READ = "${time_id}"
TOP_LEVEL_KEY = re.compile(r"^(\w[\w ]*):")
# An id under a top-level key, as an item's first key or a later one; a commented line has no match
ITEM_ID = re.compile(r"^\s+(?:-\s+)?id:\s*(\w+)\s*$")


def time_ids(text: str) -> list[str]:
    """The ids of the items of the file's `time:` entry."""
    found, is_in_time = [], False
    for line in text.splitlines():
        top_level = TOP_LEVEL_KEY.match(line)
        if top_level:
            is_in_time = top_level.group(1) == "time"
            continue
        item_id = ITEM_ID.match(line)
        if is_in_time and item_id:
            found.append(item_id.group(1))
    return found


def read_problems(relative: Path, text: str) -> list[str]:
    """Each line, comments left out, that reads a time by an id other than ${time_id}."""
    return [f"{relative}:{number}: reads the time of {read} in place of id({TIME_ID_READ})"
            for number, line in enumerate(text.splitlines(), start=1) if not line.lstrip().startswith("#")
            for read in TIME_READ.findall(line) if read != TIME_ID_READ]


def folder_yaml_files(folder: Path) -> list[Path]:
    return sorted(path for path in folder.rglob("*.yaml")
                  if not SKIPPED_FOLDERS.intersection(path.relative_to(folder).parts))


def problems(folder: Path = FOLDER) -> list[str]:
    bus_package = folder / BUS_PACKAGE
    if not bus_package.exists():
        sys.exit(f"no {BUS_PACKAGE} found: the check cannot run")
    default = TIME_ID_SUBSTITUTION.findall(bus_package.read_text(encoding="utf-8-sig"))
    found = [] if default else [f"{BUS_PACKAGE}: no default for time_id"]
    for path in folder_yaml_files(folder):
        relative = path.relative_to(folder)
        text = path.read_text(encoding="utf-8-sig")
        found += read_problems(relative, text)
        is_example_device_file = relative.parts[0] == "examples" and "\npackages:" in f"\n{text}"
        if is_example_device_file and default:
            own = TIME_ID_SUBSTITUTION.findall(text)
            time_id = own[0] if own else default[0]
            if time_id not in time_ids(text):
                found.append(f"{relative}: no time: entry with the id {time_id} that time_id names")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print("time id: " + ("read through time_id" if not found else f"{len(found)} to fix"))
    sys.exit(1 if found else 0)
