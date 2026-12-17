"""Fails when a YAML file of this folder breaks a safety rule the C++ cannot keep.

  - a switch without `restore_mode: DISABLED`, or a climate without `restore_mode: NO_RESTORE`, in any YAML of
    the folder: a reboot of the board would send a command
  - a lambda that starts the stove (F000 = 1) other than through send_start, or sends D012 other than through
    send_clear_alarm; the code as text or as codes::STOVE_POWER and codes::ALARM
  - a lambda that calls a write of the bus (write_registers, write_register_bits, clear_alarm, run_motor,
    write_chrono_program) or stove().send: each skips every check of the stove
  - a lambda that names the master's write check, read only, transmit, allow_unknown_firmware, a wait or limit
    of the bus or the stove, or a hook of its log, or calls setup_bus or setup_stove other than once in
    its own package of core/: each would undo a check of the board or its log
  - a pellet loading or burner cleaning switch without `entity_category: config`; the code as text (D100, D104) or
    as codes::PELLET_LOADING and codes::BURNER_CLEANING
  - `actions:` (or the older `services:`) under `api:`, a `web_server:` or an `mqtt:`, in any YAML of the folder:
    a way in that sends commands
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import re
import sys
from collections.abc import Iterator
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
# D012 in any send_ call: only send_clear_alarm may clear the alarm
ALARM_COMMAND = re.compile(r"send_\w+\(\s*(?:\"D012\"|(?:\w+::)*codes::ALARM\b)")
# A write of the bus, called on bus() or on a variable that holds it
BUS_WRITE = re.compile(r"\b(?:write_registers|write_register_bits|clear_alarm|run_motor|write_chrono_program)\s*\(")
STOVE_SEND = re.compile(r"\bstove\(\)\s*(?:\.|->)\s*send\s*\(")
# Members of the bus and the stove that hold a check of the board, one of its waits and limits, or a hook of its log
BOARD_CHECK_MEMBERS = (
    "is_write_allowed", "read_only", "transmit", "sends_board_info", "answer_timeout_ms", "request_gap_ms",
    "silent_interval_ms", "late_answer_wait_ms", "frame_gap_ms", "poll_interval_ms", "stale_block_ms",
    "input_block_max_age_ms", "connection_timeout_ms", "command_max_age_ms", "max_waiting_writes",
    "board_info_interval_ms", "allow_unknown_firmware", "confirmation_timeout_ms", "start_rate_limit_ms",
    "motor_run_after_stove_start_ms", "start_after_motor_run_start_ms", "start_state_max_age_ms",
    "feeder_off_before_motor_run_end_ms", "on_command_taken", "on_command_result", "on_exchange", "on_clock_result",
    "on_stove_clock_read",
)
# One of those members, named in a lambda
WRITE_CONTROL = re.compile(rf"(?:\.|->)(?:{'|'.join(BOARD_CHECK_MEMBERS)})\b")
SETUP_CALL = re.compile(r"\b(setup_bus|setup_stove)\s*\(")
# The one file that may call each setup function, once
SETUP_PACKAGES = {"setup_bus": Path("core/bus/ceza-bus.yaml"), "setup_stove": Path("core/stove/ceza-stove.yaml")}
# The two motor-run codes, as text or as their names in codes::
MOTOR_RUN_CODE = re.compile(r"send_\w+\(\s*(?:\"D10[04]\"|(?:\w+::)*codes::(?:PELLET_LOADING|BURNER_CLEANING)\b)")
ENTITY_CATEGORY = re.compile(r"^    entity_category: (\w+)")
# At any indent under `api:`, also with a comment after `api:`
API_ACTIONS = re.compile(r"^api:[ \t]*(?:#.*)?$(?:\n(?:[ #].*)?$)*?\n[ \t]+(?:actions|services):", re.MULTILINE)
WEB_SERVER = re.compile(r"^web_server:", re.MULTILINE)
MQTT = re.compile(r"^mqtt:", re.MULTILINE)

# The restore mode each entity domain must have
RESTORE_MODES = {"switch": "DISABLED", "climate": "NO_RESTORE"}


def entities(text: str) -> Iterator[tuple[str | None, int, list[str]]]:
    """Each list item of a top-level key: its domain, the number of its first line, and its lines."""
    domain, entity_line, lines = None, None, []
    for number, line in enumerate(text.splitlines(), start=1):
        top_level = TOP_LEVEL_KEY.match(line)
        entity_start = ENTITY_START.match(line)
        if top_level or entity_start:
            if entity_line is not None:
                yield domain, entity_line, lines
            entity_line, lines = None, []
        if top_level:
            domain = top_level.group(1)
        elif entity_start:
            entity_line = number
        lines.append(line)
    if entity_line is not None:
        yield domain, entity_line, lines


def last_value(pattern: re.Pattern, lines: list[str]) -> str | None:
    """The first group of the last line the pattern matches, or None."""
    values = [found.group(1) for found in map(pattern.match, lines) if found]
    return values[-1] if values else None


def restore_mode_problems(relative: Path, text: str) -> list[str]:
    """Each entity of the domains in RESTORE_MODES without the restore mode it must have."""
    return [f"{relative}:{entity_line}: a {domain} without restore_mode: {RESTORE_MODES[domain]}"
            for domain, entity_line, lines in entities(text)
            if domain in RESTORE_MODES and last_value(RESTORE_MODE, lines) != RESTORE_MODES[domain]]


def motor_run_category_problems(relative: Path, text: str) -> list[str]:
    """Each switch that sends D100 or D104 without `entity_category: config`."""
    return [f"{relative}:{entity_line}: a motor-run switch without entity_category: config"
            for domain, entity_line, lines in entities(text)
            if domain == "switch" and any(MOTOR_RUN_CODE.search(line) for line in lines)
            and last_value(ENTITY_CATEGORY, lines) != "config"]


def command_problems(relative: Path, text: str) -> list[str]:
    """Each line that sends F000 = 1 or D012 other than through its own helper, writes past the stove's checks, or
    names a check of the board.

    A `#` line counts for every rule but the last: inside a `|-` lambda it is C++ text, such as `#define`.
    """
    problems = []
    for number, line in enumerate(text.splitlines(), start=1):
        if PLAIN_START.search(line):
            problems.append(f"{relative}:{number}: F000 = 1 sent other than through send_start")
        if ALARM_COMMAND.search(line):
            problems.append(f"{relative}:{number}: D012 sent other than through send_clear_alarm")
        if BUS_WRITE.search(line) or STOVE_SEND.search(line):
            problems.append(f"{relative}:{number}: a lambda writes to the stove past its checks; "
                            "only the send_ helpers may")
        if not line.lstrip().startswith("#") and WRITE_CONTROL.search(line):
            problems.append(f"{relative}:{number}: a lambda names a check of the board; "
                            "only setup_bus and setup_stove may")
    return problems


def setup_call_problems(relative: Path, text: str) -> list[str]:
    """Each call of setup_bus or setup_stove other than the first one in its own package of core/."""
    problems, called = [], set()
    for number, line in enumerate(text.splitlines(), start=1):
        for found in SETUP_CALL.finditer(line):
            name = found.group(1)
            if relative != SETUP_PACKAGES[name] or name in called:
                problems.append(f"{relative}:{number}: {name} called other than once in {SETUP_PACKAGES[name]}")
            called.add(name)
    return problems


def folder_yaml_files(folder: Path) -> list[Path]:
    return sorted(path for path in folder.rglob("*.yaml")
                  if not SKIPPED_FOLDERS.intersection(path.relative_to(folder).parts))


def problems(folder: Path = FOLDER) -> list[str]:
    found = []
    if not sorted((folder / "stoves").glob("*.yaml")):
        sys.exit("no stove file found in stoves/: the check cannot run")
    for path in folder_yaml_files(folder):
        text = path.read_text(encoding="utf-8-sig")
        relative = path.relative_to(folder)
        found += restore_mode_problems(relative, text)
        found += motor_run_category_problems(relative, text)
        found += command_problems(relative, text)
        found += setup_call_problems(relative, text)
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
