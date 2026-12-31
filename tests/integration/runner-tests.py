"""Tests of how integration-tests.py shares its tests out between lanes: the builds each device file gets, with a
name and a port of its own, and which tests run at once. They put stand-ins in place of the build and of the
tests, so they need no ESPHome.

Run with `python3 runner-tests.py`; `make checks` runs it after the tests of the scripts.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import asyncio
import contextlib
import importlib.util
import io
import sys
import tempfile
import unittest
from pathlib import Path


def load_runner():
    """Loads `integration-tests.py`, whose name is no module name."""
    spec = importlib.util.spec_from_file_location("integration_tests", Path(__file__).resolve().parent
                                                  / "integration-tests.py")
    module = importlib.util.module_from_spec(spec)
    # A dataclass looks its module up in sys.modules
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


RUNNER = load_runner()
FULL_NAME, FULL_PORT = RUNNER.BUILDS["full"][1:]
MINIMAL_NAME, MINIMAL_PORT = RUNNER.BUILDS["minimal"][1:]
CONTROL_REPORT = "control: the bug test fails on the component without the deferred publish"


async def no_test(program) -> None:
    """Stands for the function of a test; the stand-in for a run never calls it."""


def planted_cases(full: int, minimal: int) -> list:
    """That many tests of each device file, those of the minimal one after the third test."""
    cases = [RUNNER.TestCase(f"full {number}", "full", no_test) for number in range(full)]
    cases[3:3] = [RUNNER.TestCase(f"minimal {number}", "minimal", no_test) for number in range(minimal)]
    return cases


class PlantedRun:
    """A run of the runner with stand-ins: a build is only its name and port, and a test only waits."""

    def __init__(self, work: Path, lanes: int, failing: tuple[str, ...] = (), stopping: str | None = None):
        self.run = RUNNER.Run("esphome", work, work / "esphome", False, lanes)
        self.run.compile = self.compile
        self.run.unfixed_component = lambda: work / "components"
        self.run.run_case = self.run_case
        self.failing = failing
        self.stopping = stopping
        self.built: list[tuple[str, int]] = []
        # The builds a test runs on now, and the most there were at once
        self.busy: list[str] = []
        self.most_at_once = 0
        self.shared_builds: list[str] = []
        self.build_of: dict[str, str] = {}
        self.printed = ""

    def compile(self, device_file: Path, name: str, port: int, substitutions: dict[str, str]):
        self.built.append((name, port))
        return RUNNER.Build(name, Path(name), port)

    async def run_case(self, case, build) -> list[str]:
        if build.name in self.busy:
            self.shared_builds.append(build.name)
        self.busy.append(build.name)
        self.most_at_once = max(self.most_at_once, len(self.busy))
        self.build_of[case.name] = build.name
        # Tests of different lengths, so they end in another order than they start in
        for _ in range(1 + len(self.build_of) * 7 % 5):
            await asyncio.sleep(0)
        self.busy.remove(build.name)
        if case.name == self.stopping:
            raise RUNNER.CannotRun("planted")
        return ["planted failure"] if case.name in self.failing else []

    def run_all(self, cases: list, has_control: bool = True) -> list[str]:
        """Builds and runs `cases`; the name of each reported test, in the order of the reports."""
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.run.build_all(cases, has_control)
            try:
                asyncio.run(self.run.run_all(cases, has_control))
            finally:
                self.printed = output.getvalue()
        return [line.split(" ", 1)[1] for line in self.printed.splitlines() if line.startswith(("PASS ", "FAIL "))]


class RunnerTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.work = Path(folder.name) / "work"

    def planted_run(self, lanes: int, **options) -> PlantedRun:
        return PlantedRun(self.work, lanes, **options)


class LanesOfTest(unittest.TestCase):
    def test_gives_each_device_file_with_a_test_one_lane_then_shares_the_rest_by_test_count(self):
        cases = {"one lane": (1, {"full": 1, "minimal": 1}), "two lanes": (2, {"full": 1, "minimal": 1}),
                 "four lanes": (4, {"full": 3, "minimal": 1}), "eight lanes": (8, {"full": 6, "minimal": 2})}
        for name, (lanes, shares) in cases.items():
            with self.subTest(name):
                self.assertEqual(RUNNER.lanes_of({"full": 21, "minimal": 5}, lanes), shares)

    def test_gives_no_lane_to_a_device_file_without_a_test(self):
        self.assertEqual(RUNNER.lanes_of({"full": 3, "minimal": 0}, 4), {"full": 3})
        self.assertEqual(RUNNER.lanes_of({"full": 0, "minimal": 0}, 4), {})

    def test_gives_a_device_file_no_more_lanes_than_it_has_tests(self):
        self.assertEqual(RUNNER.lanes_of({"full": 2, "minimal": 1}, 8), {"full": 2, "minimal": 1})


class BuildsTest(RunnerTest):
    def test_builds_a_device_file_once_for_each_of_its_lanes_with_a_name_and_a_port_of_its_own(self):
        planted = self.planted_run(4)
        planted.run_all(planted_cases(21, 5))
        step = RUNNER.LANE_PORT_STEP
        self.assertEqual(planted.built, [(FULL_NAME, FULL_PORT), (f"{FULL_NAME}-2", FULL_PORT + step),
                                         (f"{FULL_NAME}-3", FULL_PORT + 2 * step), (MINIMAL_NAME, MINIMAL_PORT),
                                         RUNNER.CONTROL_BUILD])

    def test_gives_every_build_another_port_whatever_the_lanes(self):
        for lanes in range(1, 27):
            with self.subTest(lanes=lanes):
                planted = PlantedRun(self.work / str(lanes), lanes)
                planted.run_all(planted_cases(21, 5))
                ports = [port for _, port in planted.built]
                self.assertEqual(len(set(ports)), len(ports), planted.built)

    def test_builds_only_the_device_files_of_the_tests_it_runs(self):
        planted = self.planted_run(4)
        planted.run_all(planted_cases(0, 2), has_control=False)
        self.assertEqual(planted.built, [(MINIMAL_NAME, MINIMAL_PORT), (f"{MINIMAL_NAME}-2",
                                                                       MINIMAL_PORT + RUNNER.LANE_PORT_STEP)])


class LanesTest(RunnerTest):
    def test_runs_as_many_tests_at_once_as_lanes_and_never_two_on_one_build(self):
        for lanes in (1, 2, 4, 8):
            with self.subTest(lanes=lanes):
                planted = PlantedRun(self.work / str(lanes), lanes)
                planted.run_all(planted_cases(21, 5))
                self.assertEqual(planted.shared_builds, [])
                # With one lane for each device file, a second lane takes the other device file's test
                self.assertEqual(planted.most_at_once, lanes)

    def test_runs_each_test_on_a_build_of_its_device_file(self):
        planted = self.planted_run(4)
        cases = planted_cases(21, 5)
        planted.run_all(cases)
        names = {"full": FULL_NAME, "minimal": MINIMAL_NAME}
        for case in cases:
            self.assertRegex(planted.build_of[case.name], rf"^{names[case.build]}(-\d+)?$")
        self.assertEqual(planted.build_of[RUNNER.CONTROL], RUNNER.CONTROL_BUILD[0])

    def test_reports_every_test_once_and_the_control_last(self):
        planted = self.planted_run(4)
        cases = planted_cases(21, 5)
        reported = planted.run_all(cases)
        self.assertEqual(sorted(reported[:-1]), sorted(case.name for case in cases))
        self.assertEqual(reported[-1], CONTROL_REPORT)

    def test_runs_the_tests_one_after_another_in_the_order_of_the_file_with_one_lane(self):
        planted = self.planted_run(1)
        cases = planted_cases(4, 2)
        self.assertEqual(planted.run_all(cases), [*(case.name for case in cases), CONTROL_REPORT])
        self.assertEqual(planted.most_at_once, 1)

    def test_runs_no_control_test_without_it(self):
        planted = self.planted_run(4)
        cases = planted_cases(4, 2)
        self.assertEqual(sorted(planted.run_all(cases, has_control=False)), sorted(case.name for case in cases))
        self.assertNotIn(RUNNER.CONTROL_BUILD, planted.built)

    def test_names_each_test_that_failed_and_goes_on_with_the_others(self):
        planted = self.planted_run(4, failing=("full 2", "minimal 1"))
        reported = planted.run_all(planted_cases(6, 2))
        self.assertEqual(len(reported), 9)
        self.assertEqual(sorted(planted.run.failures), ["full 2", "minimal 1"])
        self.assertIn("FAIL full 2\n     planted failure\n", planted.printed)

    def test_stops_at_a_test_that_cannot_run(self):
        planted = self.planted_run(4, stopping="full 1")
        with self.assertRaises(RUNNER.CannotRun):
            planted.run_all(planted_cases(6, 2))


if __name__ == "__main__":
    unittest.main()
