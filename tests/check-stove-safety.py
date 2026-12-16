"""Fails when a YAML file of this folder breaks a safety rule the C++ cannot keep.

  - a switch without `restore_mode: DISABLED`, or a climate without `restore_mode: NO_RESTORE`, in any YAML of
    the folder: a reboot of the board would send a command
  - a lambda that starts the stove (F000 = 1) other than through send_start, or sends D012 other than through
    send_clear_alarm_and_start; the code as text or as codes::STOVE_POWER and codes::ALARM
  - a lambda that sets the master's write check, read only or transmit, or allow_unknown_firmware other than
    through setup_stove: each would undo a check of the board
  - a pellet loading or burner cleaning switch (D100, D104) without `entity_category: config`
  - `actions:` (or the older `services:`) under `api:`, a `web_server:` or an `mqtt:`, in any YAML of the folder:
    a way in that sends commands
"""

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
SKIPPED_FOLDERS = {"build", ".git", "__pycache__"}

TOP_LEVEL_KEY = re.compile(r"^(\w[\w ]*):")
# Any list item of a top-level key starts an entity, whichever key comes first
ENTITY_START = re.compile(r"^  - ")
RESTORE_MODE = re.compile(r"^    restore_mode: (\w+)")
# F000 as text or as its name in codes::
STOVE_POWER = r"(?:\"F000\"|(?:\w+::)*codes::STOVE_POWER\b)"
# A start sent as a plain on/off or number command, such as send_on("F000", ...) or send_command("F000", 1, ...)
PLAIN_START = re.compile(rf"send_on\(\s*{STOVE_POWER}|send_command\(\s*{STOVE_POWER}\s*,(?!\s*0(?:\.0f?)?\s*,)")
# D012 in any send_ call: only send_clear_alarm_and_start may clear the alarm
ALARM_COMMAND = re.compile(r"send_\w+\(\s*(?:\"D012\"|(?:\w+::)*codes::ALARM\b)")
# A member that holds a check of the board, set from a lambda
WRITE_CONTROL = re.compile(r"(?:\.|->)(?:is_write_allowed|read_only|transmit|allow_unknown_firmware)\b")
# The two motor-run codes
MOTOR_RUN_CODE = re.compile(r"send_\w+\(\s*\"D10[04]\"")
ENTITY_CATEGORY = re.compile(r"^    entity_category: (\w+)")
# At any indent under `api:`, also with a comment after `api:`
API_ACTIONS = re.compile(r"^api:[ \t]*(?:#.*)?$(?:\n(?:[ #].*)?$)*?\n[ \t]+(?:actions|services):", re.MULTILINE)
WEB_SERVER = re.compile(r"^web_server:", re.MULTILINE)
MQTT = re.compile(r"^mqtt:", re.MULTILINE)

# The restore mode each entity domain must have
RESTORE_MODES = {"switch": "DISABLED", "climate": "NO_RESTORE"}


def restore_mode_problems(relative: Path, text: str) -> list[str]:
    """Each entity of the domains in RESTORE_MODES without the restore mode it must have."""
    problems, domain, entity_line, restore_mode = [], None, None, None

    def close_entity() -> None:
        if domain in RESTORE_MODES and entity_line is not None and restore_mode != RESTORE_MODES[domain]:
            problems.append(f"{relative}:{entity_line}: a {domain} without restore_mode: {RESTORE_MODES[domain]}")

    for number, line in enumerate(text.splitlines(), start=1):
        top_level = TOP_LEVEL_KEY.match(line)
        if top_level or ENTITY_START.match(line):
            close_entity()
            entity_line, restore_mode = None, None
        if top_level:
            domain = top_level.group(1)
        elif ENTITY_START.match(line):
            entity_line = number
        found = RESTORE_MODE.match(line)
        if found:
            restore_mode = found.group(1)
    close_entity()
    return problems


def motor_run_category_problems(relative: Path, text: str) -> list[str]:
    """Each switch that sends D100 or D104 without `entity_category: config`."""
    problems, domain, entity_line, sends_motor_run, category = [], None, None, False, None

    def close_entity() -> None:
        if domain == "switch" and entity_line is not None and sends_motor_run and category != "config":
            problems.append(f"{relative}:{entity_line}: a motor-run switch without entity_category: config")

    for number, line in enumerate(text.splitlines(), start=1):
        top_level = TOP_LEVEL_KEY.match(line)
        if top_level or ENTITY_START.match(line):
            close_entity()
            entity_line, sends_motor_run, category = None, False, None
        if top_level:
            domain = top_level.group(1)
        elif ENTITY_START.match(line):
            entity_line = number
        sends_motor_run = sends_motor_run or bool(MOTOR_RUN_CODE.search(line))
        found = ENTITY_CATEGORY.match(line)
        if found:
            category = found.group(1)
    close_entity()
    return problems


def command_problems(relative: Path, text: str) -> list[str]:
    problems = []
    for number, line in enumerate(text.splitlines(), start=1):
        if PLAIN_START.search(line):
            problems.append(f"{relative}:{number}: F000 = 1 sent other than through send_start")
        if ALARM_COMMAND.search(line):
            problems.append(f"{relative}:{number}: D012 sent other than through send_clear_alarm_and_start")
        if not line.lstrip().startswith("#") and WRITE_CONTROL.search(line):
            problems.append(f"{relative}:{number}: a lambda sets a check of the board; only setup_bus and setup_stove may")
    return problems


def folder_yaml_files(folder: Path) -> list[Path]:
    return sorted(path for path in folder.rglob("*.yaml")
                  if not SKIPPED_FOLDERS.intersection(path.relative_to(folder).parts))


def problems(folder: Path = FOLDER) -> list[str]:
    found = []
    if not sorted((folder / "stoves").glob("*.yaml")):
        sys.exit("no stove file found in stoves/: the check cannot run")
    for path in folder_yaml_files(folder):
        text = path.read_text()
        relative = path.relative_to(folder)
        found += restore_mode_problems(relative, text)
        found += motor_run_category_problems(relative, text)
        found += command_problems(relative, text)
        if API_ACTIONS.search(text):
            found.append(f"{relative}: api: actions: lets a client send commands")
        if WEB_SERVER.search(text):
            found.append(f"{relative}: web_server: lets a browser send commands")
        if MQTT.search(text):
            found.append(f"{relative}: mqtt: lets a broker client send commands")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print(f"stove safety: {'every rule kept' if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)
