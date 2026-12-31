"""Integration tests of the component on ESPHome's host platform: the component's ESPHome side with ESPHome itself,
against the fake stove of integration/components/fake_stove.

Run with `make integration-tests ESPHOME=<esphome> PYTHON=<python>`; PYTHON needs aioesphomeapi, which comes with
ESPHome. It builds each device file of integration/devices/ for the host platform, in ESPHome's folder
<BUILD>/integration-esphome/ (`--esphome-data`, kept from run to run), then starts a program for each test, connects
to it through the native API as Home Assistant does, and drives it with the API's entity commands and the device
file's actions on the fake stove. Each test starts its program anew, with the fake stove's settings of the test
(fake-stove.h lists them). Each program's log goes to <BUILD>/integration/logs/ (`--work`, which must not exist).
`--lanes <count>` runs that many tests at once. A program's API port is set when it is built, so two tests cannot
run on one build at once: the lanes are shared out between the device files by how many tests each has, at least
one each, and a device file is built once for each of its lanes, each build with a port of its own. The tests start
in the order of this file, each on a build of its device file that no test runs on. With `--lanes 1` they run
one after another.
The control test builds full.yaml again from a copy of the component with the deferred publish of the command
result taken out, and passes when the bug test fails on that build. It runs after the other tests, alone.
`--coverage` builds with clang's source coverage, but not the control build; each run leaves its counts in
<work>/profiles/<build>/.
Exit: 0 every test passed, 1 a test failed, 2 could not run.
"""

from __future__ import annotations

import argparse
import asyncio
import math
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Awaitable, Callable

TESTS = Path(__file__).resolve().parent.parent
REPOSITORY = TESTS.parent
COMPONENT = REPOSITORY / "components" / "ceza_modbus"
DEVICES = TESTS / "integration" / "devices"
DEFAULT_WORK_FOLDER = TESTS / "build" / "integration"
DEFAULT_ESPHOME_DATA = TESTS / "build" / "integration-esphome"
HOST = "localhost"
# The device files and the name and API port of each one's first build; the control build is full.yaml again
BUILDS = {"full": ("full.yaml", "ceza-full", 16061), "minimal": ("minimal.yaml", "ceza-minimal", 16062)}
CONTROL = "control"
CONTROL_BUILD = ("ceza-control", 16063)
# Each further build of a device file has the first one's name with its number, and a port this much above the
# port of the build before it
LANE_PORT_STEP = 10
# One program for each CPU of a GitHub runner
DEFAULT_LANES = 4

# The log's colour codes, taken out of each line, and the mark of a warning line
COLOUR_CODE = re.compile(r"\x1b\[[0-9;]*m")
WARNING = "[W]["
# The fake stove's settings at setup, and the hub's mark of a boot after a restart by software
FAKE_STOVE_VARIABLE = "FAKE_STOVE"
SOFTWARE_RESTART_VARIABLE = "CEZA_MODBUS_SOFTWARE_RESTART"
# The fix the control build takes out: the command result published in the next loop, not inside the call
FIXED_PUBLISH = ("    publish_result = [this, sensor](const std::string &result) {\n"
                 "      this->defer([sensor, result]() { sensor->publish_state(result); });\n"
                 "    };\n")
UNFIXED_PUBLISH = "    publish_result = [sensor](const std::string &result) { sensor->publish_state(result); };\n"

# How long a test waits: for the API once the program started (the hub's boot wait is 10 s), and for a value
CONNECT_TIMEOUT_S = 30.0
WAIT_TIMEOUT_S = 15.0
STOP_TIMEOUT_S = 10.0
POLL_S = 0.05
# The bug test: command results that each send a command from inside on_value
NEST_COUNT = 2000
# The check each test ends with
EXIT_CHECK = "the program ended with exit 0"

# The component's times the tests wait out, as ceza-bus.h, ceza-stove.h, ceza-stove-limits.h, ceza-bus-esphome.h and
# ceza-modbus.h set them
CONNECTION_TIMEOUT_S = 10.0  # Bus::connection_timeout_ms
START_AFTER_ANSWERING_S = 35.0  # Stove::start_after_answering_start_ms
START_AFTER_MOTOR_RUN_S = 10.0  # Stove::start_after_motor_run_start_ms
LIMITS_WAIT_S = 10.0  # LIMITS_WAIT_MS
STRAY_BYTES_WARNING_INTERVAL_S = 60.0  # STRAY_BYTES_WARNING_INTERVAL_MS
ON_TIME_LOOP_S = 1.0  # ON_TIME_LOOP_INTERVAL_MS
# More hours than a run of the fake stove lasts in a test (6 min); a run counted from no start time reads far more
ON_TIME_MAX_H = 0.1

# The fake stove's registers the tests change, as simulated-stove.h and the table name them
FIRMWARE_REGISTER = 0x0000  # D002's first input register: the fixture's 48 reads as "480611_06"
STATE_REGISTER = 0x0013  # D009, input
ALARM_REGISTER = 0x0014  # D012, input
FEEDER_TIME_ON_REGISTER = 0x001A  # D150, input
FEEDER_TIME_OFF_REGISTER = 0x001B  # D151, input
POWER_REGISTER = 0x0007  # F000, holding
TARGET_TEMPERATURE_REGISTER = 0x0008  # E001, holding
COMBUSTION_AIR_OFFSET_REGISTER = 0x0020  # E616, holding
STATE_OFF, STATE_IGNITING, STATE_ON, STATE_EXTINGUISHING = 1, 2, 3, 4
STATE_NOT_NAMED = 99
ALARM_FUMES_PRESSURE_SWITCH = 5
# The function codes of the requests a test leaves unanswered
READ_HOLDING_REGISTERS, READ_INPUT_REGISTERS, READ_LIMITS = 0x03, 0x04, 0x41

# The fixtures' stove: off at 21 °C, target 22 °C, manual at power level 1, the room fan automatic
FIRMWARE = "480611_06"
UNLISTED_FIRMWARE = "490611_06"
STOVE_LIMITS = ("power levels 1 to 5, room fan levels 1 to 5 and automatic, target 5 to 40 °C, combustion air offset "
                "-10 to 10, pellet recipe -10 to 10, service interval 0 to 50000 h")
# The board info's clock: 2026-01-01 00:00:00
BOARD_LOCAL_TIME = 1767225600
RESULT_SENSOR = "stove_last_command_result"
# The values of a full build's first poll round: the input block, the holding block and a refresh after both
POLLED = ("stove_firmware_code", "stove_state", "stove_mode", "target_temperature")


class CannotRun(Exception):
    pass


class TestFailed(Exception):
    """A check a test cannot go on after."""


@dataclass
class Build:
    """A device file built for the host platform: its program, its API port, and the folder each run of a build
    with coverage leaves its counts in."""
    name: str
    program: Path
    port: int
    profiles: Path | None = None


@dataclass
class Checks:
    failures: list[str] = field(default_factory=list)

    def check(self, what: str, is_kept: bool, detail: str = "") -> bool:
        if not is_kept:
            self.failures.append(what + (f": {detail}" if detail else ""))
        return is_kept


def is_known(state) -> bool:
    """True for a state with a value: not missing, not NaN, not "unknown"."""
    if state is None or getattr(state, "missing_state", False):
        return False
    value = getattr(state, "state", None)
    return not (isinstance(value, float) and math.isnan(value)) and value != "unknown"


def is_port_taken(port: int) -> bool:
    """True when a program already listens on the port: the test's client would connect to that one."""
    try:
        socket.create_connection((HOST, port), timeout=1.0).close()
    except OSError:
        return False
    return True


class Program:
    """One run of a build: the program, its log lines, and an API client with the entities' states."""

    def __init__(self, build: Build, settings: str = "", is_software_restart: bool = False):
        self.build = build
        self.environment = dict(os.environ)
        self.environment.pop(SOFTWARE_RESTART_VARIABLE, None)
        if settings:
            self.environment[FAKE_STOVE_VARIABLE] = settings
        else:
            self.environment.pop(FAKE_STOVE_VARIABLE, None)
        if is_software_restart:
            self.environment[SOFTWARE_RESTART_VARIABLE] = "1"
        if build.profiles is not None:
            self.environment["LLVM_PROFILE_FILE"] = str(build.profiles / "%p.profraw")
        self.process: asyncio.subprocess.Process | None = None
        self.lines: list[str] = []
        # The time.monotonic() each line came at
        self.line_times: list[float] = []
        self.reader: asyncio.Task | None = None
        self.started_at = 0.0
        self.connected_at = 0.0
        self.client = None
        self.entities: dict[str, object] = {}
        self.actions: dict[str, object] = {}
        self.states: dict[int, object] = {}
        # Every state each entity sent, in order
        self.history: dict[int, list[object]] = {}

    # RUN

    async def start(self) -> None:
        if is_port_taken(self.build.port):
            raise TestFailed(f"port {self.build.port} is taken: another run of these tests may be going on")
        self.started_at = time.monotonic()
        self.process = await asyncio.create_subprocess_exec(
            str(self.build.program), stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT,
            env=self.environment)
        self.reader = asyncio.create_task(self._read_output())
        await self.connect()

    async def _read_output(self) -> None:
        while True:
            line = await self.process.stdout.readline()
            if not line:
                return
            self.lines.append(COLOUR_CODE.sub("", line.decode(errors="replace")).rstrip("\n"))
            self.line_times.append(time.monotonic())

    def is_running(self) -> bool:
        return self.process is not None and self.process.returncode is None

    async def connect(self) -> None:
        """Connects to the program's API once it is up: after the hub's boot wait."""
        import aioesphomeapi

        deadline = time.monotonic() + CONNECT_TIMEOUT_S
        while True:
            if not self.is_running():
                raise TestFailed(f"the program ended before its API was up, exit {self.process.returncode}")
            client = aioesphomeapi.APIClient(HOST, self.build.port, None)
            try:
                await client.connect(login=True, log_errors=False)
                break
            except aioesphomeapi.APIConnectionError:
                if time.monotonic() > deadline:
                    raise TestFailed("no API connection") from None
                await asyncio.sleep(0.2)
        self.connected_at = time.monotonic()
        self.client = client
        entities, actions = await client.list_entities_services()
        self.entities = {entity.object_id: entity for entity in entities}
        self.actions = {action.name: action for action in actions}
        client.subscribe_states(self._on_state)

    def _on_state(self, state) -> None:
        self.states[state.key] = state
        self.history.setdefault(state.key, []).append(state)

    async def stop(self) -> int | None:
        """Stops the program as a SIGTERM does, so it writes its coverage counts; its exit code."""
        if self.client is not None:
            try:
                await asyncio.wait_for(self.client.disconnect(), STOP_TIMEOUT_S)
            except (Exception, asyncio.TimeoutError):  # noqa: BLE001  # a program that ended has no connection
                pass
            self.client = None
        if self.is_running():
            self.process.send_signal(signal.SIGTERM)
        code = await self.wait_for_exit(STOP_TIMEOUT_S)
        if code is None:
            self.process.kill()
            code = await self.process.wait()
        if self.reader is not None:
            await self.reader
        return code

    async def wait_for_exit(self, timeout: float) -> int | None:
        """The program's exit code once it ends, or None when it still runs after `timeout`."""
        try:
            return await asyncio.wait_for(self.process.wait(), timeout)
        except asyncio.TimeoutError:
            return None

    # LOG

    def mark(self) -> int:
        """The place in the log a later wait or read starts from."""
        return len(self.lines)

    def lines_with(self, text: str, after: int = 0) -> list[str]:
        return [line for line in self.lines[after:] if text in line]

    async def wait_for_line(self, text: str, after: int = 0, timeout: float = WAIT_TIMEOUT_S) -> str:
        """The first log line from `after` on that holds `text`."""
        return self.lines[await self.wait_for_line_index(text, after, timeout)]

    async def wait_for_line_index(self, text: str, after: int = 0, timeout: float = WAIT_TIMEOUT_S) -> int:
        """The index of the first log line from `after` on that holds `text`."""
        deadline = time.monotonic() + timeout
        while True:
            for index in range(after, len(self.lines)):
                if text in self.lines[index]:
                    return index
            if time.monotonic() > deadline or (not self.is_running() and self.reader.done()):
                raise TestFailed(f"no log line with {text!r}")
            await asyncio.sleep(POLL_S)

    # ENTITIES

    def entity(self, object_id: str):
        if object_id not in self.entities:
            raise TestFailed(f"no entity {object_id}")
        return self.entities[object_id]

    def climate_info(self):
        """The thermostat's entity, or None when the program has none."""
        climates = [entity for entity in self.entities.values() if type(entity).__name__ == "ClimateInfo"]
        if len(climates) > 1:
            raise TestFailed(f"{len(climates)} thermostats")
        return climates[0] if climates else None

    def state(self, object_id: str):
        return self.states.get(self.entity(object_id).key)

    def climate_state(self):
        climate = self.climate_info()
        if climate is None:
            raise TestFailed("no thermostat")
        return self.states.get(climate.key)

    def history_of(self, object_id: str) -> list:
        return self.history.get(self.entity(object_id).key, [])

    async def wait_for(self, read: Callable[[], object], is_wanted: Callable[[object], bool], what: str,
                       timeout: float = WAIT_TIMEOUT_S):
        """The value `read` gives once `is_wanted` takes it."""
        deadline = time.monotonic() + timeout
        while True:
            value = read()
            if value is not None and is_wanted(value):
                return value
            if time.monotonic() > deadline:
                raise TestFailed(f"{what} never came; last {value}")
            await asyncio.sleep(POLL_S)

    async def wait_for_state(self, object_id: str, is_wanted: Callable[[object], bool], what: str,
                             timeout: float = WAIT_TIMEOUT_S):
        return await self.wait_for(lambda: self.state(object_id), is_wanted, f"{object_id} {what}", timeout)

    async def wait_for_climate(self, is_wanted: Callable[[object], bool], what: str, timeout: float = WAIT_TIMEOUT_S):
        return await self.wait_for(self.climate_state, is_wanted, f"thermostat {what}", timeout)

    async def wait_for_values(self, *object_ids: str) -> None:
        """Waits until each entity named has a value."""
        for object_id in object_ids:
            await self.wait_for_state(object_id, is_known, "had a value")

    async def command(self, send: Callable[[], object], result: str, timeout: float = WAIT_TIMEOUT_S) -> None:
        """Sends a command with `send`, then waits for the command result sensor to show a result that starts with
        `result`."""
        after = len(self.history_of(RESULT_SENSOR))
        send()
        await self.wait_for(lambda: [state.state for state in self.history_of(RESULT_SENSOR)[after:]],
                            lambda shown: any(text.startswith(result) for text in shown),
                            f"command result {result!r}", timeout)

    async def act(self, action: str, **data) -> None:
        """Runs one of the device file's actions."""
        if action not in self.actions:
            raise TestFailed(f"no action {action}")
        await self.client.execute_service(self.actions[action], data)

    def switch(self, object_id: str, is_on: bool) -> None:
        self.client.switch_command(self.entity(object_id).key, is_on)

    def number(self, object_id: str, value: float) -> None:
        self.client.number_command(self.entity(object_id).key, value)

    def select(self, object_id: str, option: str) -> None:
        self.client.select_command(self.entity(object_id).key, option)

    def press(self, object_id: str) -> None:
        self.client.button_command(self.entity(object_id).key)

    def climate(self, **change) -> None:
        climate = self.climate_info()
        if climate is None:
            raise TestFailed("no thermostat")
        self.client.climate_command(climate.key, **change)


# THE TESTS
# Each is an async function of a Program that runs, connected, and the Checks it adds failures to. The fake stove
# starts as the fixtures give it (see FIRMWARE and STOVE_LIMITS above).

Test = Callable[[Program, Checks], Awaitable[None]]


@dataclass
class TestCase:
    name: str
    build: str
    run: Test
    # The fake stove's settings at setup, and whether the program starts as after a restart by software
    settings: str = ""
    is_software_restart: bool = False


TEST_CASES: list[TestCase] = []


def integration_test(build: str, settings: str = "", is_software_restart: bool = False):
    def register(run: Test) -> Test:
        TEST_CASES.append(TestCase(run.__name__.replace("_", " "), build, run, settings, is_software_restart))
        return run
    return register


async def send_board_info(program: Program, after: int) -> None:
    """Gives the bus the board info of a board on Wi-Fi until its writes go out: the bus reads the hub's own board
    info again each second, with no Wi-Fi on the host platform."""
    for _ in range(10):
        await program.act("set_board_info", local_time=BOARD_LOCAL_TIME)
        try:
            await program.wait_for_line("board info write", after, timeout=0.5)
            return
        except TestFailed:
            pass
    raise TestFailed("the board info never went out")


async def nest_command_results(program: Program, checks: Checks) -> int:
    """The bug test: NEST_COUNT command results, each sending a command that ends at once from inside on_value.
    Gives the number of stack depths the results came from."""
    mark = program.mark()
    await program.act("start_nest", count=NEST_COUNT)
    try:
        await program.wait_for_line("nest done", mark)
    except TestFailed as failure:
        checks.check("every nested command ended", False, str(failure))
    depths = sorted({line.rsplit(" ", 1)[1] for line in program.lines_with("nest result at depth", mark)})
    checks.check(f"{NEST_COUNT} command results, each from the same depth of the stack",
                 len(program.lines_with("nest result at depth", mark)) == NEST_COUNT and len(depths) == 1,
                 f"{len(program.lines_with('nest result at depth', mark))} results at {len(depths)} depths")
    checks.check("the program still runs", await program.wait_for_exit(1.0) is None,
                 f"exit {program.process.returncode}")
    return len(depths)


@integration_test("full")
async def a_command_sent_from_a_command_results_on_value_starts_after_it_not_inside_it(program, checks):
    await nest_command_results(program, checks)


async def the_bug_test_fails_on_nested_command_results(program: Program, checks: Checks) -> None:
    """The control's test: on the component without the fix, the bug test fails, on results from many depths."""
    bug_test = Checks()
    depths = await nest_command_results(program, bug_test)
    checks.check("the bug test fails", bool(bug_test.failures))
    checks.check("the command results come from more than one depth of the stack", depths > 1, f"{depths} depths")


@integration_test("full")
async def the_entities_show_the_stove_values_and_take_their_ranges_and_lists_from_the_stove_limits(program, checks):
    from aioesphomeapi import ClimateAction, ClimateFanMode, ClimateMode

    await program.wait_for_values(*POLLED, "room_temperature")
    checks.check("room temperature 21 °C", program.state("room_temperature").state == 21.0,
                 str(program.state("room_temperature")))
    checks.check("stove state off", program.state("stove_state").state == "off", str(program.state("stove_state")))
    checks.check("stove connected", program.state("stove_connected").state is True)
    checks.check("limits from the stove", program.state("limits_from_stove").state is True)
    checks.check("the stove limits as text", program.state("stove_limits").state == STOVE_LIMITS,
                 program.state("stove_limits").state)
    climate = program.climate_info()
    checks.check("thermostat presets PL1 to PL5", climate.supported_custom_presets ==
                 ["PL1", "PL2", "PL3", "PL4", "PL5", "other level"], str(climate.supported_custom_presets))
    checks.check("thermostat fan modes 1 to 5", climate.supported_custom_fan_modes ==
                 ["1", "2", "3", "4", "5", "other level"], str(climate.supported_custom_fan_modes))
    checks.check("thermostat range 5 to 40 °C",
                 (climate.visual_min_temperature, climate.visual_max_temperature) == (5.0, 40.0),
                 f"{climate.visual_min_temperature} to {climate.visual_max_temperature}")
    ranges = {"target_temperature": (5, 40), "power_level": (1, 5), "room_fan_level": (1, 6),
              "combustion_air_offset": (-10, 10), "pellet_recipe": (-10, 10), "service_interval": (0, 50000)}
    for object_id, (minimum, maximum) in ranges.items():
        number = program.entity(object_id)
        checks.check(f"{object_id} range {minimum} to {maximum}", (number.min_value, number.max_value) ==
                     (minimum, maximum), f"{number.min_value} to {number.max_value}")
    state = await program.wait_for_climate(lambda state: state.target_temperature == 22.0 and
                                           not math.isnan(state.current_temperature), "showed 22 °C and the room's")
    checks.check("thermostat off, fan auto, PL1, at 21 °C",
                 state.mode == ClimateMode.OFF and state.action == ClimateAction.OFF and
                 state.fan_mode == ClimateFanMode.AUTO and state.custom_preset == "PL1" and
                 state.current_temperature == 21.0, str(state))
    mark = program.mark()
    await program.act("log_climate_traits")
    line = await program.wait_for_line("climate range", mark)
    checks.check("the thermostat's traits give the stove's range", line.endswith("climate range 5 to 40"), line)


@integration_test("full")
async def each_entity_sends_its_command_and_shows_its_result(program, checks):
    from aioesphomeapi import ClimateFanMode, ClimateMode, ClimatePreset

    await program.wait_for_values(*POLLED)
    for send, result in (
            (lambda: program.number("target_temperature", 23), "E001=23 confirmed"),
            (lambda: program.number("combustion_air_offset", 5), "E615+E616=5 confirmed"),
            (lambda: program.select("stove_mode", "automatic"), "F001=1 confirmed"),
            (lambda: program.switch("eco_stop", True), "F004=1 confirmed"),
            (lambda: program.press("reset_service_time"), "D005=0 confirmed"),
            (lambda: program.climate(target_temperature=24), "E001=24 confirmed"),
            (lambda: program.climate(custom_fan_mode="3"), "E601=3 confirmed"),
            (lambda: program.climate(fan_mode=ClimateFanMode.AUTO), "E601=6 confirmed"),
            # In automatic, PL2 also sends F001=0, refused while the stove has answered for less than 35 s: the
            # preset none after it ends "confirmed" or "confirmed: already set"
            (lambda: program.climate(custom_preset="PL2"), "E600=2 confirmed"),
            (lambda: program.climate(preset=ClimatePreset.NONE), "F001=1 confirmed"),
            (lambda: program.climate(mode=ClimateMode.OFF), "F000=0 confirmed: already set")):
        try:
            await program.command(send, result)
        except TestFailed as failure:
            checks.check(f"the command ends {result!r}", False, str(failure))
    for object_id, value in (("target_temperature", 24.0), ("combustion_air_offset", 5.0), ("stove_mode", "automatic"),
                             ("eco_stop", True), ("hours_since_service", 0.0), ("room_fan_level", 6.0),
                             ("power_level", 2.0)):
        try:
            await program.wait_for_state(object_id, lambda state, value=value: state.state == value, f"showed {value}")
        except TestFailed as failure:
            checks.check(f"{object_id} shows {value}", False, str(failure))
    state = program.climate_state()
    checks.check("thermostat at 24 °C, fan auto, preset none (automatic)",
                 state.target_temperature == 24.0 and state.fan_mode == ClimateFanMode.AUTO and
                 state.preset == ClimatePreset.NONE and not state.custom_preset, str(state))


@integration_test("full")
async def the_commands_that_can_start_the_stove_go_once_it_has_answered_for_35_s(program, checks):
    from aioesphomeapi import ClimateMode

    answering_at = program.line_times[await program.wait_for_line_index("the stove answers")]
    await program.wait_for_values(*POLLED)
    mark = program.mark()
    await program.command(lambda: program.switch("stove", True), "F000=1 not sent: the stove just started answering")
    await program.command(lambda: program.climate(mode=ClimateMode.HEAT),
                          "F000=1 not sent: the stove just started answering")
    checks.check("the log says how long the stove has answered",
                 len(program.lines_with("not sent: the stove just started answering (answering for ", mark)) == 2)
    await program.act("set_register", kind="input", address=ALARM_REGISTER, value=ALARM_FUMES_PRESSURE_SWITCH)
    await program.wait_for_state("stove_alarm", lambda state: state.state is True, "showed the alarm")
    await program.wait_for_state("stove_alarm_message", lambda state: state.state == "Fumes pressure switch",
                                 "named the alarm")
    await asyncio.sleep(max(0.0, answering_at + START_AFTER_ANSWERING_S + 1.0 - time.monotonic()))

    await program.command(lambda: program.press("clear_alarm"), "D012=0 confirmed")
    await program.wait_for_state("stove_alarm", lambda state: state.state is False, "cleared")
    await program.command(lambda: program.switch("pellet_loading", True), "D100=1 confirmed")
    motor_run_at = time.monotonic()
    await program.wait_for_state("pellet_loading", lambda state: state.state is True, "showed on")
    await program.command(lambda: program.switch("pellet_loading", False), "D100=0 confirmed")
    await program.wait_for_state("pellet_loading", lambda state: state.state is False, "showed off")
    # Every start-type command also waits 10 s after a motor-run start
    await asyncio.sleep(max(0.0, motor_run_at + START_AFTER_MOTOR_RUN_S + 1.0 - time.monotonic()))
    await program.command(lambda: program.select("stove_mode", "manual"), "F001=0 confirmed: already set")
    await program.command(lambda: program.switch("stove", True), "F000=1 confirmed")
    await program.wait_for_climate(lambda state: state.mode == ClimateMode.HEAT, "showed heat")
    await program.command(lambda: program.climate(mode=ClimateMode.OFF), "F000=0 confirmed")
    await program.wait_for_state("stove", lambda state: state.state is False, "showed off")


@integration_test("full")
async def log_stove_values_logs_each_value_and_its_limits_but_no_private_value(program, checks):
    await program.wait_for_values(*POLLED)
    mark = program.mark()
    program.press("log_stove_values")
    await program.wait_for_line("values end", mark)
    first = program.lines_with("values of the Ph2 table", mark)
    match = re.search(r"values of the Ph2 table, (\d+) codes; controller firmware (\S+)$", first[0] if first else "")
    checks.check("the first line names the table, its size and the firmware",
                 match is not None and match.group(2) == FIRMWARE, str(first))
    values = [line for line in program.lines[mark:] if re.search(r"\]: value [A-Z]\d{3}[= ]", line)]
    checks.check("one line for each code", match is not None and len(values) == int(match.group(1)),
                 f"{len(values)} lines")
    checks.check("a private value is not logged", any(line.endswith("value C203 not logged: private")
                                                      for line in values))
    checks.check("a setting with its limits", any(line.endswith("value E001=22 limits 5 to 40 step 1")
                                                 for line in values))
    checks.check("a value with no limits", any(line.endswith(f"value D002={FIRMWARE}") for line in values))


@integration_test("full")
async def entities_with_no_code_or_a_kind_with_no_name_do_nothing(program, checks):
    await program.wait_for_values(*POLLED)
    mark = program.mark()
    await program.act("run_entities_with_no_code")
    await program.wait_for_line("entities with no code done", mark)
    await program.act("run_entities_with_unnamed_kinds")
    await program.wait_for_line("entities with unnamed kinds done", mark)
    await asyncio.sleep(1.0)
    commands = [line for line in program.lines_with("[ceza_stove", mark) if "]: command " in line]
    checks.check("no command taken or ended", not commands, str(commands[:3]))
    checks.check("the program still runs", program.is_running())
    for object_id, value in (("stove", False), ("stove_mode", "manual"), ("target_temperature", 22.0),
                             ("stove_state", "off"), ("stove_alarm", False)):
        await program.wait_for_state(object_id, lambda state, value=value: state.state == value, f"showed {value}")


@integration_test("full")
async def the_on_time_and_the_thermostat_follow_the_stove_state(program, checks):
    from aioesphomeapi import ClimateAction, ClimateMode

    await program.wait_for_values(*POLLED)
    mark = program.mark()
    await program.act("set_register", kind="holding", address=POWER_REGISTER, value=1)
    await program.wait_for_climate(lambda state: state.mode == ClimateMode.HEAT, "showed heat")
    await program.wait_for_state("stove", lambda state: state.state is True, "showed on")
    await program.act("set_register", kind="input", address=STATE_REGISTER, value=STATE_IGNITING)
    await program.wait_for_climate(lambda state: state.action == ClimateAction.HEATING, "showed heating")
    await program.wait_for_line("on time started", mark)
    started = await program.wait_for_state("current_on_time", is_known, "showed a time")
    checks.check("the current on time is the hours of a run that just started",
                 0.0 <= started.state < ON_TIME_MAX_H, str(started))
    await program.act("set_register", kind="input", address=STATE_REGISTER, value=STATE_EXTINGUISHING)
    await program.wait_for_climate(lambda state: state.action == ClimateAction.FAN, "showed the fan")

    # A state the profile does not name changes nothing the thermostat shows: it publishes nothing
    climate_key = program.climate_info().key
    published = len(program.history.get(climate_key, []))
    await program.act("set_register", kind="input", address=STATE_REGISTER, value=STATE_NOT_NAMED)
    await program.wait_for_state("stove_state", lambda state: state.state == "unknown", "showed unknown")
    await asyncio.sleep(1.5)
    checks.check("the thermostat publishes nothing for a state with no name",
                 len(program.history.get(climate_key, [])) == published)

    await program.act("set_register", kind="input", address=STATE_REGISTER, value=STATE_OFF)
    await program.wait_for_line("on time ended", mark)
    await program.wait_for_climate(lambda state: state.action == ClimateAction.OFF, "showed off")
    ended = await program.wait_for_state("current_on_time", is_known, "kept the last run")
    checks.check("the current on time keeps the last run's hours",
                 started.state <= ended.state < ON_TIME_MAX_H, str(ended))
    await program.act("set_register", kind="holding", address=POWER_REGISTER, value=0)
    await program.wait_for_climate(lambda state: state.mode == ClimateMode.OFF, "showed off")


@integration_test("full")
async def a_board_with_no_time_records_no_on_time(program, checks):
    await program.wait_for_values(*POLLED)
    await program.act("set_has_time", has_time=False)
    mark = program.mark()
    await program.act("set_register", kind="input", address=STATE_REGISTER, value=STATE_ON)
    await program.wait_for_state("stove_state", lambda state: state.state == "on", "showed on")
    await asyncio.sleep(2.5 * ON_TIME_LOOP_S)
    checks.check("no on time starts while the board has no time", not program.lines_with("on time started", mark))
    checks.check("the current on time is unknown", math.isnan(program.state("current_on_time").state),
                 str(program.state("current_on_time")))
    await program.act("set_has_time", has_time=True)
    await program.wait_for_line("on time started", mark)


@integration_test("full")
async def a_feeder_cycle_of_no_time_gives_no_feeder_ratio(program, checks):
    await program.wait_for_state("pellet_feeder_ratio", is_known, "showed a ratio")
    await program.act("set_register", kind="input", address=FEEDER_TIME_ON_REGISTER, value=0)
    await program.act("set_register", kind="input", address=FEEDER_TIME_OFF_REGISTER, value=0)
    await program.wait_for_state("pellet_feeder_ratio", lambda state: math.isnan(state.state), "showed unknown")


@integration_test("full", settings=f"input={FIRMWARE_REGISTER}:0x0031")
async def a_firmware_the_table_does_not_list_stops_every_write(program, checks):
    await program.wait_for_state("stove_firmware_code", lambda state: state.state == UNLISTED_FIRMWARE,
                                 f"showed {UNLISTED_FIRMWARE}")
    line = await program.wait_for_line("is not in the Ph2 table's list")
    checks.check("a warning names the firmware and that every write is refused",
                 WARNING in line and line.endswith(f"controller firmware {UNLISTED_FIRMWARE} is not in the Ph2 "
                                                   "table's list: every write is refused"), line)
    await program.command(lambda: program.switch("eco_stop", True), "F004=1 not sent: unknown controller firmware")


@integration_test("full")
async def a_stove_that_stops_answering_shows_unknown_values_then_other_limits_are_reported(program, checks):
    from aioesphomeapi import ClimateMode

    await program.wait_for_values(*POLLED, "room_temperature", "stove_alarm")
    await program.act("set_limits", address=COMBUSTION_AIR_OFFSET_REGISTER, minimum=0, maximum=5)
    mark = program.mark()
    await program.act("break_stove", name="silent", is_broken=True)
    await program.wait_for_line("the stove stopped answering", mark, timeout=CONNECTION_TIMEOUT_S + WAIT_TIMEOUT_S)
    await program.wait_for_state("stove_connected", lambda state: state.state is False, "showed the link down")
    for object_id in ("stove_alarm", "room_temperature", "pellet_feeder_ratio", "stove_state", "target_temperature"):
        try:
            await program.wait_for_state(object_id, lambda state: not is_known(state), "showed unknown")
        except TestFailed as failure:
            checks.check(f"{object_id} is unknown while the link is down", False, str(failure))
    state = await program.wait_for_climate(lambda state: math.isnan(state.current_temperature),
                                           "showed no temperature")
    checks.check("the thermostat keeps its mode", state.mode == ClimateMode.OFF, str(state))
    checks.check("a switch keeps what it showed", program.state("stove").state is False and
                 not program.state("stove").missing_state, str(program.state("stove")))

    mark = program.mark()
    await program.act("break_stove", name="silent", is_broken=False)
    await program.wait_for_line("the stove answers", mark)
    line = await program.wait_for_line("the stove gives other limits than at boot", mark)
    checks.check("other limits than at boot are a warning", WARNING in line and line.endswith("restart the board"),
                 line)
    await program.wait_for_state("limits_from_stove", lambda state: state.state is False, "showed other limits")
    await program.wait_for_state("room_temperature", lambda state: state.state == 21.0, "showed 21 °C again")
    checks.check("the entities keep the boot's limits", program.state("stove_limits").state == STOVE_LIMITS,
                 program.state("stove_limits").state)


@integration_test("full")
async def the_board_info_and_the_clock_go_to_the_stove(program, checks):
    await program.wait_for_values(*POLLED)
    mark = program.mark()
    await send_board_info(program, mark)
    line = await program.wait_for_line("clock write", mark)
    checks.check("the stove confirms the clock, logged at INFO",
                 "[I][" in line and line.endswith("clock write 2026-01-01 00:00:00 confirmed"), line)
    await program.wait_for_line("registers polled after the clock write", mark)


@integration_test("full")
async def a_clock_the_stove_does_not_take_is_a_warning(program, checks):
    await program.wait_for_values(*POLLED)
    await program.act("break_stove", name="refuses_clock", is_broken=True)
    mark = program.mark()
    await send_board_info(program, mark)
    line = await program.wait_for_line("clock write", mark)
    checks.check("a clock not confirmed is a warning",
                 WARNING in line and "clock write 2026-01-01 00:00:00 not confirmed" in line, line)
    await asyncio.sleep(2.0)
    checks.check("no stove clock is reported after a clock not confirmed",
                 not program.lines_with("registers polled after the clock write", mark))


@integration_test("full")
async def bytes_on_the_line_with_no_request_out_are_warned_about_at_most_once_a_minute(program, checks):
    await program.wait_for_values(*POLLED)
    stray = "bytes on the line with no request out"
    mark = program.mark()
    await program.act("put_on_line", hex="aabbcc")
    first = await program.wait_for_line_index(stray, mark)
    checks.check("the first stray bytes are a warning",
                 WARNING in program.lines[first] and f"3 {stray}" in program.lines[first], program.lines[first])
    mark = program.mark()
    await program.act("put_on_line", hex="aabbccdd")
    await asyncio.sleep(3.0)
    checks.check("more stray bytes within the minute give no warning yet", not program.lines_with(stray, mark),
                 str(program.lines_with(stray, mark)))
    later = await program.wait_for_line_index(stray, mark, timeout=STRAY_BYTES_WARNING_INTERVAL_S + WAIT_TIMEOUT_S)
    waited_s = program.line_times[later] - program.line_times[first]
    checks.check("a minute after the first warning, the next one counts the bytes since it",
                 f"4 {stray}" in program.lines[later] and waited_s >= STRAY_BYTES_WARNING_INTERVAL_S - 1.0,
                 f"{program.lines[later]} after {waited_s:.1f} s")


@integration_test("full")
async def a_uart_read_that_fails_loses_no_answer(program, checks):
    await program.wait_for_values(*POLLED)
    mark = program.mark()
    for _ in range(5):
        await program.act("fail_next_read")
        await asyncio.sleep(0.3)
    await asyncio.sleep(1.0)
    exchanges = [line for line in program.lines_with("[ceza_bus", mark) if re.search(r"\]: [0-9A-F]{2}:", line)]
    checks.check("requests go on", len(exchanges) > 5, f"{len(exchanges)} exchanges")
    checks.check("every request has its answer", all(": answered" in line for line in exchanges),
                 str([line for line in exchanges if ": answered" not in line][:3]))


@integration_test("full", settings=f"silent_function={READ_HOLDING_REGISTERS}")
async def settings_the_stove_does_not_give_stay_unknown(program, checks):
    await program.wait_for_values("stove_state", "room_temperature")
    await asyncio.sleep(2.0)
    for object_id in ("stove_mode", "stove", "eco_stop", "target_temperature"):
        checks.check(f"{object_id} has no value", not is_known(program.state(object_id)), str(program.state(object_id)))
    state = program.climate_state()
    checks.check("the thermostat has no target", state is not None and math.isnan(state.target_temperature),
                 str(state))


@integration_test("full", settings=f"silent_function={READ_INPUT_REGISTERS}")
async def values_the_stove_does_not_give_stay_unknown(program, checks):
    await program.wait_for_values("stove_mode", "target_temperature")
    await asyncio.sleep(2.0)
    for object_id in ("stove_state", "room_temperature", "stove_firmware_code", "stove_alarm"):
        checks.check(f"{object_id} has no value", not is_known(program.state(object_id)), str(program.state(object_id)))
    mark = program.mark()
    program.press("log_stove_values")
    await program.wait_for_line("values end", mark)
    checks.check("the values start with the firmware not read",
                 bool(program.lines_with("codes; controller firmware not read", mark)))
    await program.command(lambda: program.switch("eco_stop", True),
                          "F004=1 not sent: the stove's state is not read yet")


@integration_test("full", settings=f"silent_function={READ_LIMITS}")
async def a_stove_that_gives_no_limits_at_boot_has_no_ranged_entity_until_the_board_restarts(program, checks):
    line = await program.wait_for_line("the stove gave no limits")
    checks.check("a warning after the boot wait", WARNING in line and "the stove gave no limits in 10 s" in line, line)
    checks.check("the API comes up after the boot wait", program.connected_at - program.started_at >= LIMITS_WAIT_S,
                 f"{program.connected_at - program.started_at:.1f} s")
    checks.check("no thermostat", program.climate_info() is None)
    ranged = ("target_temperature", "power_level", "room_fan_level", "combustion_air_offset", "pellet_recipe",
              "service_interval")
    shown = [object_id for object_id in ranged if object_id in program.entities]
    checks.check("no number with a stove range", not shown, str(shown))
    checks.check("a number with no stove range", "hours_since_service" in program.entities)
    await program.wait_for_state("limits_from_stove", lambda state: state.state is False, "showed no limits")
    await program.wait_for_state("stove_limits", lambda state: state.state == "none", "showed none")
    await program.wait_for_values("stove_mode", "stove_firmware_code")
    mark = program.mark()
    await program.act("log_climate_traits")
    line = await program.wait_for_line("climate range", mark)
    checks.check("the thermostat's traits give ESPHome's range", line.endswith("climate range 10 to 30"), line)
    program.press("log_stove_values")
    await program.wait_for_line("values end", mark)
    checks.check("a setting with no limits read", bool(program.lines_with("value E001=22", mark)) and
                 not program.lines_with("value E001=22 limits", mark))

    mark = program.mark()
    await program.act("set_silent_function", function=0)
    line = await program.wait_for_line("stove limits read after the boot wait", mark)
    checks.check("late limits restart the board once", WARNING in line and "restarting once" in line, line)
    code = await program.wait_for_exit(STOP_TIMEOUT_S)
    checks.check("the board restarts: the program ends with exit 0", code == 0, f"exit {code}")


@integration_test("full", settings=f"silent_function={READ_LIMITS}", is_software_restart=True)
async def after_a_restart_by_software_late_limits_ask_for_a_restart_by_hand(program, checks):
    await program.wait_for_line("the stove gave no limits")
    mark = program.mark()
    await program.act("set_silent_function", function=0)
    line = await program.wait_for_line("stove limits read after the boot wait", mark)
    checks.check("the warning asks for a restart", WARNING in line and
                 line.endswith("restart the board to get the thermostat and the numbers"), line)
    checks.check("the board does not restart again by itself", await program.wait_for_exit(2.0) is None,
                 f"exit {program.process.returncode}")


@integration_test("full", settings=f"limits={TARGET_TEMPERATURE_REGISTER}:30:30")
async def a_limit_the_stove_gives_with_no_range_is_not_used(program, checks):
    line = await program.wait_for_line("stove limits of E001 not used")
    checks.check("a warning names the code and why", WARNING in line and
                 line.endswith("stove limits of E001 not used: the stove gave a minimum that is not below its maximum"),
                 line)
    line = await program.wait_for_line("the thermostat is not available")
    checks.check("a warning says the thermostat is left out", WARNING in line, line)
    checks.check("no thermostat", program.climate_info() is None)
    checks.check("no target temperature number", "target_temperature" not in program.entities)
    checks.check("the other ranged numbers", "power_level" in program.entities and "pellet_recipe" in program.entities)
    await program.wait_for_state("stove_limits", lambda state: "target none" in state.state, "showed no target")
    mark = program.mark()
    await program.act("log_climate_traits")
    line = await program.wait_for_line("climate range", mark)
    checks.check("the thermostat's traits give ESPHome's range", line.endswith("climate range 10 to 30"), line)


@integration_test("minimal", settings=f"silent_function={READ_LIMITS}")
async def a_build_with_no_ranged_entity_waits_for_no_limits(program, checks):
    checks.check("the API comes up before the boot wait ends",
                 program.connected_at - program.started_at < LIMITS_WAIT_S,
                 f"{program.connected_at - program.started_at:.1f} s")
    await program.wait_for_state("stove_state", lambda state: state.state == "off", "showed off")
    await program.wait_for_state("room_temperature", lambda state: state.state == 21.0, "showed 21 °C")
    await program.wait_for_state("stove_connected", lambda state: state.state is True, "showed the link up")
    line = await program.wait_for_line("writes allowed whatever the controller firmware is")
    checks.check("allow_unknown_firmware is a warning at boot", WARNING in line, line)
    checks.check("no limits are waited for", not program.lines_with("the stove gave no limits"))


@integration_test("minimal")
async def a_platform_that_lists_no_key_makes_no_entity(program, checks):
    selects = [object_id for object_id, entity in program.entities.items() if type(entity).__name__ == "SelectInfo"]
    checks.check("the select platform with no key makes no select", not selects, str(selects))


@integration_test("minimal")
async def a_read_only_board_sends_no_command(program, checks):
    await program.wait_for_state("stove_state", lambda state: state.state == "off", "showed off")
    await program.wait_for_state("eco_stop", lambda state: state.state is False, "showed off")
    mark = program.mark()
    program.switch("eco_stop", True)
    line = await program.wait_for_line("command F004=1 not sent: the board is set to read only", mark)
    checks.check("the result names the switch", line.endswith("(from switch Eco stop)"), line)
    checks.check("nothing is taken to send", not program.lines_with(": taken", mark))
    await asyncio.sleep(1.5)
    checks.check("the switch still shows off", program.state("eco_stop").state is False, str(program.state("eco_stop")))
    program.press("log_stove_values")
    await program.wait_for_line("values end", mark)


@integration_test("minimal", settings=f"input={FIRMWARE_REGISTER}:0x0031")
async def allow_unknown_firmware_names_a_firmware_the_table_does_not_list(program, checks):
    line = await program.wait_for_line("is not in the Ph2 table's list")
    checks.check("the warning says writes are allowed", WARNING in line and
                 line.endswith(f"controller firmware {UNLISTED_FIRMWARE} is not in the Ph2 table's list: writes "
                               "allowed by allow_unknown_firmware"), line)


@integration_test("full")
async def the_board_turns_stove_off_once_at_each_new_alarm(program, checks):
    from aioesphomeapi import ClimateMode

    await program.wait_for_values(*POLLED)
    checks.check("no warning at boot while allow_stove_to_stay_on_during_alarm is false",
                 not program.lines_with("stays on during an alarm"))
    await program.act("set_register", kind="holding", address=POWER_REGISTER, value=1)
    await program.wait_for_state("stove", lambda state: state.state is True, "showed on")
    for alarm in (1, 2):
        mark = program.mark()
        results = len(program.history_of(RESULT_SENSOR))
        await program.act("set_register", kind="input", address=ALARM_REGISTER, value=ALARM_FUMES_PRESSURE_SWITCH)
        line = await program.wait_for_line("command F000=0 confirmed", mark)
        checks.check(f"alarm {alarm}: the log names the alarm as the source", line.endswith("(from alarm)"), line)
        await program.wait_for_state("stove", lambda state: state.state is False, "showed off")
        await program.wait_for_climate(lambda state: state.mode == ClimateMode.OFF, "showed off")
        await program.wait_for_state("stove_alarm", lambda state: state.state is True, "showed the alarm")
        await program.wait_for(lambda: [state.state for state in program.history_of(RESULT_SENSOR)[results:]],
                               lambda shown: "F000=0 confirmed" in shown, "the stop's result")
        # "Stove" on again on the stove's panel during the same alarm stays on
        mark = program.mark()
        await program.act("set_register", kind="holding", address=POWER_REGISTER, value=1)
        await program.wait_for_state("stove", lambda state: state.state is True, "showed on again")
        await asyncio.sleep(3.0)
        checks.check(f"alarm {alarm}: no second stop in the same alarm",
                     not program.lines_with("command F000=0", mark), str(program.lines_with("command F000=0", mark)))
        # The alarm reset on the panel: the next one is new
        await program.act("set_register", kind="input", address=ALARM_REGISTER, value=0)
        await program.wait_for_state("stove_alarm", lambda state: state.state is False, "showed no alarm")


@integration_test("minimal")
async def allow_stove_to_stay_on_during_alarm_is_a_warning_at_boot_and_nothing_is_sent(program, checks):
    await program.wait_for_state("stove_state", lambda state: state.state == "off", "showed off")
    line = await program.wait_for_line('"Stove" stays on during an alarm')
    checks.check("allow_stove_to_stay_on_during_alarm is a warning at boot", WARNING in line, line)
    mark = program.mark()
    await program.act("set_register", kind="holding", address=POWER_REGISTER, value=1)
    await program.act("set_register", kind="input", address=ALARM_REGISTER, value=ALARM_FUMES_PRESSURE_SWITCH)
    await asyncio.sleep(4.0)
    checks.check("nothing is sent or refused at the alarm", not program.lines_with("F000=0", mark),
                 str(program.lines_with("F000=0", mark)))


# RUNNER

def lanes_of(test_counts: dict[str, int], lanes: int) -> dict[str, int]:
    """How many of `lanes` each device file gets, from the number of tests it has: none without a test, else one,
    then each lane that is left to the device file with the most tests for each lane it has."""
    shares = {key: 1 for key, count in test_counts.items() if count > 0}
    while shares and sum(shares.values()) < lanes:
        key = max(shares, key=lambda key: test_counts[key] / shares[key])
        if test_counts[key] <= shares[key]:
            break
        shares[key] += 1
    return shares


class Run:
    def __init__(self, esphome: str, work: Path, esphome_data: Path, coverage: bool, lanes: int):
        self.esphome = esphome
        self.work = work
        self.esphome_data = esphome_data
        self.coverage = coverage
        self.lanes = lanes
        self.failures: list[str] = []
        # The builds of each device file, and the control build, that no test runs on
        self.free: dict[str, list[Build]] = {}
        # The name the logs of each device file's tests start with: that of its first build
        self.log_names: dict[str, str] = {}

    def compile(self, device_file: Path, name: str, port: int, substitutions: dict[str, str]) -> Build:
        """Builds `device_file` for the host platform as `name`; its program."""
        is_measured = self.coverage and "coverage" not in substitutions
        arguments = [self.esphome]
        for key, value in {"name": name, "api_port": str(port), "coverage": str(self.coverage).lower(),
                           **substitutions}.items():
            arguments += ["-s", key, value]
        arguments += ["compile", str(device_file)]
        environment = {**os.environ, "ESPHOME_DATA_DIR": str(self.esphome_data)}
        print(f"building {name}", flush=True)
        try:
            run = subprocess.run(arguments, capture_output=True, text=True, env=environment)
        except OSError as error:
            raise CannotRun(f"cannot run {self.esphome}: {error}") from error
        log = self.work / "logs" / f"{name}-build.log"
        log.write_text(run.stdout + run.stderr, encoding="utf-8")
        program = self.esphome_data / "build" / name / ".pioenvs" / name / "program"
        if run.returncode != 0 or not program.is_file():
            raise CannotRun(f"{device_file.name} does not build as {name}: see {log}")
        profiles = self.work / "profiles" / name if is_measured else None
        if profiles is not None:
            profiles.mkdir(parents=True)
        return Build(name, program, port, profiles)

    def build_all(self, cases: list[TestCase], has_control: bool) -> None:
        """Builds each device file of `cases` once for each lane it gets and, with `has_control`, the control build."""
        (self.work / "logs").mkdir(parents=True)
        test_counts = {key: sum(1 for case in cases if case.build == key) for key in BUILDS}
        for key, lanes in lanes_of(test_counts, self.lanes).items():
            device_file, name, port = BUILDS[key]
            self.log_names[key] = name
            self.free[key] = [self.compile(DEVICES / device_file, name if lane == 0 else f"{name}-{lane + 1}",
                                           port + lane * LANE_PORT_STEP, {}) for lane in range(lanes)]
        if has_control:
            name, port = CONTROL_BUILD
            self.log_names[CONTROL] = name
            self.free[CONTROL] = [self.compile(DEVICES / "full.yaml", name, port,
                                               {"component_folder": str(self.unfixed_component()),
                                                "coverage": "false"})]

    def unfixed_component(self) -> Path:
        """A copy of the component with the fix the control build takes out; its components folder."""
        folder = self.work / "control" / "components"
        shutil.copytree(COMPONENT, folder / "ceza_modbus", ignore=shutil.ignore_patterns("__pycache__"))
        source = folder / "ceza_modbus" / "ceza-modbus.cpp"
        text = source.read_text(encoding="utf-8")
        if text.count(FIXED_PUBLISH) != 1:
            raise CannotRun(f"{source.name} does not hold the deferred publish of the command result once: "
                            "update FIXED_PUBLISH in integration-tests.py")
        source.write_text(text.replace(FIXED_PUBLISH, UNFIXED_PUBLISH), encoding="utf-8")
        return folder

    async def run_case(self, case: TestCase, build: Build) -> list[str]:
        """The failures of one test on one build."""
        program = Program(build, case.settings, case.is_software_restart)
        checks = Checks()
        try:
            await program.start()
            await case.run(program, checks)
        except TestFailed as failure:
            checks.check("the test ran to its end", False, str(failure))
        finally:
            if program.process is not None:
                code = await program.stop()
                checks.check(EXIT_CHECK, code == 0, f"exit {code}")
            log = self.work / "logs" / f"{self.log_names[case.build]}-{case.run.__name__}.log"
            log.write_text("\n".join(program.lines), encoding="utf-8")
        return checks.failures

    def report(self, name: str, failures: list[str]) -> None:
        print(f"{'PASS' if not failures else 'FAIL'} {name}", flush=True)
        for failure in failures:
            print(f"     {failure}")
        if failures:
            self.failures.append(name)

    async def run_all(self, cases: list[TestCase], has_control: bool) -> None:
        """Runs `cases`, `self.lanes` of them at once, each reported when it ends; then, with `has_control`, the
        control test."""
        waiting = list(cases)
        running: dict[asyncio.Task, tuple[TestCase, Build]] = {}
        while waiting or running:
            # In the order of the file, each test that has a lane and a build of its device file to run on
            for case in list(waiting):
                if len(running) == self.lanes:
                    break
                if self.free[case.build]:
                    waiting.remove(case)
                    build = self.free[case.build].pop(0)
                    running[asyncio.create_task(self.run_case(case, build))] = (case, build)
            done, _ = await asyncio.wait(running, return_when=asyncio.FIRST_COMPLETED)
            for task in sorted(done, key=lambda task: cases.index(running[task][0])):
                case, build = running.pop(task)
                self.free[case.build].append(build)
                self.report(case.name, task.result())
        if has_control:
            # The control: the bug test must fail on the component without the fix. A program that the nested
            # calls end also shows the bug, so its exit code does not count
            control = TestCase(CONTROL, CONTROL, the_bug_test_fails_on_nested_command_results)
            failures = await self.run_case(control, self.free[CONTROL][0])
            self.report("control: the bug test fails on the component without the deferred publish",
                        [failure for failure in failures if not failure.startswith(EXIT_CHECK)])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--esphome", default="esphome")
    parser.add_argument("--work", type=Path, default=DEFAULT_WORK_FOLDER)
    parser.add_argument("--esphome-data", type=Path, default=DEFAULT_ESPHOME_DATA)
    parser.add_argument("--coverage", action="store_true")
    parser.add_argument("--only", help="run only the tests whose name holds this text")
    parser.add_argument("--lanes", type=int, default=DEFAULT_LANES, help="how many tests run at once")
    arguments = parser.parse_args()
    if arguments.lanes < 1:
        parser.error("--lanes takes 1 or more")
    cases = [case for case in TEST_CASES if arguments.only is None or arguments.only in case.name]
    has_control = arguments.only is None or CONTROL in arguments.only
    if not cases and not has_control:
        print(f"no test's name holds {arguments.only!r}", file=sys.stderr)
        return 2
    try:
        import aioesphomeapi  # noqa: F401  # the API client of the tests
    except ImportError:
        print(f"{sys.executable} has no aioesphomeapi: run with the Python that has ESPHome", file=sys.stderr)
        return 2
    work = arguments.work.resolve()
    if work.exists():
        print(f"{work} exists: run `make integration-tests`, which removes it first", file=sys.stderr)
        return 2
    run = Run(arguments.esphome, work, arguments.esphome_data.resolve(), arguments.coverage, arguments.lanes)
    try:
        run.build_all(cases, has_control)
        asyncio.run(run.run_all(cases, has_control))
    except CannotRun as error:
        print(error, file=sys.stderr)
        return 2
    print(f"integration tests: {len(run.failures)} failing" + (f" ({', '.join(run.failures)})" if run.failures else ""))
    return 1 if run.failures else 0


if __name__ == "__main__":
    sys.exit(main())
