"""Fails when a YAML file of this folder breaks a safety rule the C++ cannot keep.

  - a switch of a stove file (stoves/*.yaml) without `restore_mode: DISABLED`, or a climate without
    `restore_mode: NO_RESTORE`: a reboot of the board would send a command
  - a lambda that starts the stove (F000 = 1) other than through send_start, or sends D012 other than through
    send_clear_alarm_and_start
  - `actions:` under `api:`, or a `web_server:`, in any YAML of the folder: a way in that sends commands
"""

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
STOVES = FOLDER / "stoves"
SKIPPED_FOLDERS = {"build", ".git", "__pycache__"}

TOP_LEVEL_KEY = re.compile(r"^(\w[\w ]*):")
ENTITY_START = re.compile(r"^  - platform: ")
RESTORE_MODE = re.compile(r"^    restore_mode: (\w+)")
# A start sent as a plain on/off or number command, such as send_on("F000", ...) or send_command("F000", 1, ...)
PLAIN_START = re.compile(r"send_on\(\s*\"F000\"|send_command\(\s*\"F000\"\s*,\s*(?!0(?:\.0f?)?\s*,)")
# D012 in any send_ call: only send_clear_alarm_and_start may clear the alarm
ALARM_COMMAND = re.compile(r"send_\w+\(\s*\"D012\"")
API_ACTIONS = re.compile(r"^api:\s*$(?:\n(?:[ #].*)?$)*?\n  actions:", re.MULTILINE)
WEB_SERVER = re.compile(r"^web_server:", re.MULTILINE)

# The restore mode each entity domain must have
RESTORE_MODES = {"switch": "DISABLED", "climate": "NO_RESTORE"}


def restore_mode_problems(path: Path, text: str) -> list[str]:
    """Each entity of the domains in RESTORE_MODES without the restore mode it must have."""
    problems, domain, entity_line, restore_mode = [], None, None, None

    def close_entity() -> None:
        if domain in RESTORE_MODES and entity_line is not None and restore_mode != RESTORE_MODES[domain]:
            problems.append(f"{path.name}:{entity_line}: a {domain} without restore_mode: {RESTORE_MODES[domain]}")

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


def command_problems(path: Path, text: str) -> list[str]:
    problems = []
    for number, line in enumerate(text.splitlines(), start=1):
        if PLAIN_START.search(line):
            problems.append(f"{path.name}:{number}: F000 = 1 sent other than through send_start")
        if ALARM_COMMAND.search(line):
            problems.append(f"{path.name}:{number}: D012 sent other than through send_clear_alarm_and_start")
    return problems


def folder_yaml_files() -> list[Path]:
    return sorted(path for path in FOLDER.rglob("*.yaml")
                  if not SKIPPED_FOLDERS.intersection(path.relative_to(FOLDER).parts))


def problems() -> list[str]:
    found = []
    stove_files = sorted(STOVES.glob("*.yaml"))
    if not stove_files:
        sys.exit("no stove file found in stoves/: the check cannot run")
    for path in stove_files:
        text = path.read_text()
        found += restore_mode_problems(path, text)
    for path in folder_yaml_files():
        text = path.read_text()
        found += command_problems(path, text)
        relative = path.relative_to(FOLDER)
        if API_ACTIONS.search(text):
            found.append(f"{relative}: api: actions: lets a client send commands")
        if WEB_SERVER.search(text):
            found.append(f"{relative}: web_server: lets a browser send commands")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print(f"stove safety: {'every rule kept' if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)
