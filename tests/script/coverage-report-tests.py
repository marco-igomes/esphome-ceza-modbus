"""Tests of coverage-report.py: it joins the counts of two programs, leaves out lines with no code, sets the
excluded conditions apart, fails on an exclusion out of place and fails below a minimum. It names a file of a
subfolder by its path, counts a build's copy of the folder as the folder, joins coverage.py's counts of the Python
files, and names the blocks only an ESP32 build compiles apart.

Run with `python3 coverage-report-tests.py`; `make coverage` runs it first.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import contextlib
import importlib.util
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[2] / "script"
SPEC = importlib.util.spec_from_file_location("coverage_report", SCRIPTS / "coverage-report.py")
COVERAGE_REPORT = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = COVERAGE_REPORT
SPEC.loader.exec_module(COVERAGE_REPORT)

# A header of 6 lines: 1 a comment, 2 an `if`, 3 its true side, 4 a blank line, 5 its false side, 6 the end
HEADER = "// one function\nif (x) {\n  a();\n\n} else { b(); }\n}\n"
HEADER_NAME = "made-up.h"
OTHER_HEADER_NAME = "never-included.h"
# The branch of line 2 as llvm-cov exports it: line, column, end line, end column, true count, false count, file,
# expanded file, kind
BRANCH_LINE = 2
# A Python file of 5 lines: 1, 3, 4 and 5 run; line 3 goes on to line 4 or line 5
PYTHON_NAME = "sensor/__init__.py"
PYTHON_SOURCE = "import x\n\nif x.y:\n    z = 1\nz = 2\n"


def lcov(folder: Path, counts: dict[int, int]) -> str:
    rows = [f"SF:{folder / HEADER_NAME}", *[f"DA:{line},{count}" for line, count in counts.items()],
            "end_of_record", "SF:/somewhere/else.h", "DA:1,0", "end_of_record"]
    return "\n".join(rows) + "\n"


def branches_json(folder: Path, true_count: int, false_count: int) -> str:
    branch = [BRANCH_LINE, 5, BRANCH_LINE, 6, true_count, false_count, 0, 0, COVERAGE_REPORT.BRANCH_REGION_KIND]
    return json.dumps({"data": [{"files": [{"filename": str(folder / HEADER_NAME), "branches": [branch]}]}]})


class CoverageReportTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.folder = self.root / "component"
        self.folder.mkdir()
        (self.folder / HEADER_NAME).write_text(HEADER)
        (self.folder / OTHER_HEADER_NAME).write_text("int y;\n")

    def copy(self, text: str = HEADER) -> Path:
        """A build's copy of the folder, with the header in it; the copy."""
        copy = self.root / "build" / "src" / self.folder.name
        copy.mkdir(parents=True)
        (copy / HEADER_NAME).write_text(text)
        return copy

    def python_export(self, name: str, executed, missing, executed_branches, missing_branches) -> Path:
        """A coverage.py export of the Python file: its lines run and not, its branches taken and not."""
        (self.folder / PYTHON_NAME).parent.mkdir(exist_ok=True)
        (self.folder / PYTHON_NAME).write_text(PYTHON_SOURCE)
        measured = {"executed_lines": executed, "missing_lines": missing, "executed_branches": executed_branches,
                    "missing_branches": missing_branches}
        path = self.root / f"{name}.json"
        path.write_text(json.dumps({"meta": {"format": 3}, "files": {str(self.folder / PYTHON_NAME): measured}}))
        return path

    def exports(self, first_lines, first_branch, second_lines, second_branch) -> list[Path]:
        """Two programs' exports: lines as {line: count}, the branch as (true count, false count)."""
        paths = []
        for name, lines, branch in (("first", first_lines, first_branch), ("second", second_lines, second_branch)):
            (self.root / f"{name}.lcov").write_text(lcov(self.folder, lines))
            (self.root / f"{name}.json").write_text(branches_json(self.folder, *branch))
            paths += [self.root / f"{name}.lcov", self.root / f"{name}.json"]
        return paths

    def run_report(self, exports, exclusions: str | None = None, *minimums: str,
                   left_out: tuple[str, ...] = (OTHER_HEADER_NAME,)) -> tuple[int, str]:
        arguments = ["--folder", str(self.folder), *minimums, *map(str, exports)]
        for name in left_out:
            arguments += ["--left-out", name]
        if exclusions is not None:
            (self.root / "exclusions.txt").write_text(exclusions)
            arguments += ["--exclusions", str(self.root / "exclusions.txt")]
        output = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
            code = COVERAGE_REPORT.main(arguments)
        return code, output.getvalue()

    def test_joins_two_programs_line_by_line_and_side_by_side(self):
        exports = self.exports({1: 0, 2: 1, 3: 1, 5: 0, 6: 1}, (1, 0), {2: 1, 3: 0, 5: 1, 6: 1}, (0, 1))
        code, output = self.run_report(exports, None, "--min-lines", "100", "--min-branches", "100")
        self.assertEqual(code, 0, output)
        self.assertIn(f"{HEADER_NAME:<28}      4      4   100.00         2      2    100.00", output)
        self.assertIn("Lines never run: 0", output)
        self.assertIn("Branch sides never taken: 0", output)
        self.assertIn(f"not counted: {OTHER_HEADER_NAME}", output)

    def test_names_each_line_never_run_and_each_side_never_taken(self):
        exports = self.exports({2: 1, 3: 1, 5: 0, 6: 1}, (1, 0), {2: 1, 3: 1, 5: 0, 6: 1}, (2, 0))
        code, output = self.run_report(exports)
        self.assertEqual(code, 0, output)
        self.assertIn(f"Lines never run: 1\n  {HEADER_NAME}:5\n", output)
        self.assertIn(f"Branch sides never taken: 1\n  {HEADER_NAME}:2:5 false side\n", output)
        self.assertIn(f"{'Total':<28}      4      3    75.00         2      1     50.00", output)

    def test_fails_below_either_minimum(self):
        exports = self.exports({2: 1, 3: 1, 5: 0, 6: 1}, (1, 1), {}, (0, 0))
        code, output = self.run_report(exports, None, "--min-lines", "75.01")
        self.assertEqual(code, 1, output)
        self.assertIn("BELOW MINIMUM: lines 75.00 percent, minimum 75.01", output)
        code, output = self.run_report(exports, None, "--min-lines", "75", "--min-branches", "100")
        self.assertEqual(code, 0, output)
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 0), {}, (0, 0))
        code, output = self.run_report(exports, None, "--min-lines", "100", "--min-branches", "100")
        self.assertEqual(code, 1, output)
        self.assertIn("BELOW MINIMUM: branches 50.00 percent, minimum 100.0", output)

    def test_sets_the_sides_of_an_excluded_condition_apart(self):
        exports = self.exports({2: 1, 3: 1, 5: 0, 6: 1}, (1, 0), {}, (0, 0))
        code, output = self.run_report(exports, f"# made up\n{HEADER_NAME}:2 `x` no input reaches it\n",
                                       "--min-branches", "100")
        self.assertEqual(code, 0, output)
        self.assertIn(f"Excluded: 1\n  {HEADER_NAME}:2:5 `x` (false side never taken) no input reaches it\n", output)
        self.assertIn(f"{HEADER_NAME:<28}      4      3    75.00         0      0         -", output)

    def test_fails_on_an_excluded_condition_whose_sides_are_both_taken(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0))
        code, output = self.run_report(exports, f"{HEADER_NAME}:2 `x` a reason\n")
        self.assertEqual(code, 1, output)
        self.assertIn(f"EXCLUSION NOT NEEDED: {HEADER_NAME}:2 `x`: both sides taken", output)
        self.assertIn(f"{HEADER_NAME:<28}      4      4   100.00         2      2    100.00", output)

    def test_fails_on_an_excluded_condition_whose_true_side_is_never_taken(self):
        for branch in ((0, 1), (0, 0)):
            with self.subTest(branch):
                exports = self.exports({2: 1, 3: 0, 5: 1, 6: 1}, branch, {}, (0, 0))
                code, output = self.run_report(exports, f"{HEADER_NAME}:2 `x` a reason\n")
                self.assertEqual(code, 1, output)
                self.assertIn(f"EXCLUSION WRONG SIDE: {HEADER_NAME}:2 `x`: true side never taken, only a false side "
                              "never taken may be left out", output)
                self.assertIn("Excluded: 0\n", output)

    def test_fails_on_an_excluded_condition_its_line_no_longer_holds(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 0), {}, (0, 0))
        for exclusions, problem in ((f"{HEADER_NAME}:3 `x` a reason\n", f"{HEADER_NAME}:3 does not hold `x` once"),
                                    (f"{HEADER_NAME}:9 `x` a reason\n", f"{HEADER_NAME}:9 does not hold `x` once"),
                                    (f"{HEADER_NAME}:5 `e` a reason\n", f"{HEADER_NAME}:5 does not hold `e` once"),
                                    (f"{HEADER_NAME}:2 `if` a reason\n", f"{HEADER_NAME}:2:1 `if` is not a branch")):
            with self.subTest(exclusions):
                code, output = self.run_report(exports, exclusions)
                self.assertEqual(code, 1, output)
                self.assertIn(f"EXCLUSION MOVED: {problem}", output)
                self.assertIn("Excluded: 0\n", output)

    def test_stops_on_an_exclusion_without_a_condition_or_a_reason_or_of_another_file(self):
        exports = self.exports({2: 1}, (1, 1), {}, (0, 0))
        for exclusions in (f"{HEADER_NAME}:2 `x`\n", f"{HEADER_NAME}:2 x a reason\n", f"{HEADER_NAME}:2 `x a reason\n",
                           f"{HEADER_NAME}:2 `` a reason\n", "other.h:2 `x` a reason\n",
                           f"{HEADER_NAME}:two `x` a reason\n"):
            with self.subTest(exclusions):
                code, output = self.run_report(exports, exclusions)
                self.assertEqual(code, 2, output)
                self.assertIn("exclusions.txt:1: write <file>:<line> `<condition>` <reason>", output)

    def test_fails_on_an_excluded_condition_where_more_than_one_branch_starts(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 0), {}, (0, 0))
        second_region = [BRANCH_LINE, 5, BRANCH_LINE, 9, 1, 1, 0, 0, COVERAGE_REPORT.BRANCH_REGION_KIND]
        data = json.loads((self.root / "first.json").read_text())
        data["data"][0]["files"][0]["branches"].append(second_region)
        (self.root / "first.json").write_text(json.dumps(data))
        code, output = self.run_report(exports, f"{HEADER_NAME}:2 `x` a reason\n")
        self.assertEqual(code, 1, output)
        self.assertIn(f"EXCLUSION MOVED: {HEADER_NAME}:2:5 `x`: 2 branches start there", output)
        self.assertIn("Excluded: 0\n", output)

    def test_counts_a_line_that_starts_with_a_star(self):
        (self.folder / "star.h").write_text("*x = 1;\n")
        (self.root / "star.lcov").write_text(f"SF:{self.folder / 'star.h'}\nDA:1,0\nend_of_record\n")
        code, output = self.run_report([self.root / "star.lcov"], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 0, output)
        self.assertIn("Lines never run: 1\n  star.h:1\n", output)

    def test_counts_only_branch_regions(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0))
        other_kind = [BRANCH_LINE, 7, BRANCH_LINE, 8, 0, 0, 0, 0, COVERAGE_REPORT.BRANCH_REGION_KIND + 2]
        data = json.loads((self.root / "first.json").read_text())
        data["data"][0]["files"][0]["branches"].append(other_kind)
        (self.root / "first.json").write_text(json.dumps(data))
        code, output = self.run_report(exports, None, "--min-branches", "100")
        self.assertEqual(code, 0, output)
        self.assertIn(f"{HEADER_NAME:<28}      4      4   100.00         2      2    100.00", output)

    def test_leaves_out_a_header_of_the_same_name_in_another_folder(self):
        stub = self.root / "stub"
        stub.mkdir()
        (stub / HEADER_NAME).write_text(HEADER)
        exports = self.exports({2: 1, 3: 1, 5: 0, 6: 1}, (1, 0), {}, (0, 0))
        (self.root / "stub.lcov").write_text(lcov(stub, {5: 1}))
        (self.root / "stub.json").write_text(branches_json(stub, 0, 1))
        exports += [self.root / "stub.lcov", self.root / "stub.json"]
        code, output = self.run_report(exports)
        self.assertEqual(code, 0, output)
        self.assertIn(f"Lines never run: 1\n  {HEADER_NAME}:5\n", output)
        self.assertIn(f"Branch sides never taken: 1\n  {HEADER_NAME}:2:5 false side\n", output)

    def test_does_not_check_an_exclusion_of_a_file_left_out_on_purpose(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0))
        exclusions = f"{OTHER_HEADER_NAME}:1 `y` a reason\n"
        code, output = self.run_report(exports, exclusions, "--min-lines", "100", "--min-branches", "100")
        self.assertEqual(code, 0, output)
        self.assertIn(f"Exclusions of files left out, not checked: 1\n  {OTHER_HEADER_NAME}:1 `y`\n", output)
        self.assertIn("Excluded: 0\n", output)
        code, output = self.run_report(exports, exclusions, left_out=())
        self.assertEqual(code, 1, output)
        self.assertIn(f"EXCLUSION MOVED: {OTHER_HEADER_NAME}:1:5 `y` is not a branch", output)

    def test_fails_on_a_file_left_out_that_left_out_does_not_name(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0))
        code, output = self.run_report(exports, None, "--min-lines", "100", "--min-branches", "100", left_out=())
        self.assertEqual(code, 1, output)
        self.assertIn(f"FILE NOT COUNTED: {OTHER_HEADER_NAME}: no export names it", output)
        code, output = self.run_report(exports, None, left_out=(HEADER_NAME,))
        self.assertEqual(code, 1, output)
        self.assertIn(f"FILE NOT COUNTED: {OTHER_HEADER_NAME}", output)

    def test_names_a_file_of_a_subfolder_by_its_path(self):
        (self.folder / "sensor").mkdir()
        (self.folder / "sensor" / "made-up.cpp").write_text(HEADER)
        (self.root / "sub.lcov").write_text(f"SF:{self.folder / 'sensor' / 'made-up.cpp'}\nDA:2,1\nDA:3,0\n")
        code, output = self.run_report([self.root / "sub.lcov"], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 0, output)
        self.assertIn("Lines never run: 1\n  sensor/made-up.cpp:3\n", output)

    def test_counts_a_copy_of_the_folder_as_the_folder(self):
        copy = self.copy()
        (copy / "only-in-the-copy.h").write_text("int z;\n")
        exports = self.exports({2: 1, 3: 1, 5: 0, 6: 1}, (1, 0), {}, (0, 0))
        (self.root / "copy.lcov").write_text(lcov(copy, {5: 1}) + f"SF:{copy / 'only-in-the-copy.h'}\nDA:1,0\n")
        (self.root / "copy.json").write_text(branches_json(copy, 0, 1))
        code, output = self.run_report([*exports, self.root / "copy.lcov", self.root / "copy.json"], None,
                                       "--min-lines", "100", "--min-branches", "100", "--copies",
                                       str(self.root / "build"))
        self.assertEqual(code, 0, output)
        self.assertIn(f"{HEADER_NAME:<28}      4      4   100.00         2      2    100.00", output)
        self.assertNotIn("only-in-the-copy.h", output)

    def test_leaves_out_a_copy_outside_the_copies_folders(self):
        copy = self.copy()
        exports = self.exports({2: 1, 3: 1, 5: 0, 6: 1}, (1, 0), {}, (0, 0))
        (self.root / "copy.lcov").write_text(lcov(copy, {5: 1}))
        code, output = self.run_report([*exports, self.root / "copy.lcov"])
        self.assertEqual(code, 0, output)
        self.assertIn(f"Lines never run: 1\n  {HEADER_NAME}:5\n", output)

    def test_stops_on_a_copy_that_differs_from_the_folder(self):
        copy = self.copy(HEADER + "int changed;\n")
        (self.root / "copy.lcov").write_text(lcov(copy, {5: 1}))
        code, output = self.run_report([self.root / "copy.lcov"], None, "--copies", str(self.root / "build"))
        self.assertEqual(code, 2, output)
        self.assertIn(f"is a copy of {HEADER_NAME} that differs from it", output)

    def test_joins_the_lines_and_branches_of_two_python_exports(self):
        first = self.python_export("first-python", [1, 3, 5], [4], [[3, 5]], [[3, 4]])
        second = self.python_export("second-python", [1, 3, 4, 5], [], [[3, 4]], [])
        code, output = self.run_report([first, second], None, "--min-lines", "100", "--min-branches", "100",
                                       left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 0, output)
        self.assertIn(f"{PYTHON_NAME:<28}      4      4   100.00         2      2    100.00", output)

    def test_names_each_python_line_never_run_and_each_side_never_taken(self):
        export = self.python_export("python", [1, 3, 5], [4], [[3, 5]], [[3, 4], [5, -1]])
        code, output = self.run_report([export], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 0, output)
        self.assertIn(f"Lines never run: 1\n  {PYTHON_NAME}:4\n", output)
        self.assertIn(f"Branch sides never taken: 2\n  {PYTHON_NAME}:3 to line 4\n  {PYTHON_NAME}:5 to the exit\n",
                      output)

    def test_stops_on_a_python_export_without_branch_coverage(self):
        export = self.python_export("python", [1, 3, 5], [4], [], [])
        data = json.loads(export.read_text())
        del data["files"][str(self.folder / PYTHON_NAME)]["executed_branches"]
        export.write_text(json.dumps(data))
        code, output = self.run_report([export], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 2, output)
        self.assertIn("measured without branch coverage", output)

    def test_names_the_blocks_only_an_esp32_build_compiles_apart(self):
        (self.folder / "board.cpp").write_text(
            "#ifdef USE_ESP32\n#include \"esp.h\"\n#endif\nint f() {\n#ifdef USE_ESP32\n  return 1;\n  // why\n"
            "  int x = 2;\n#if 0\n  y();\n#endif\n#else\n  return 0;\n#endif\n}\n")
        (self.root / "board.lcov").write_text(f"SF:{self.folder / 'board.cpp'}\nDA:4,1\nDA:13,1\nDA:15,1\n")
        code, output = self.run_report([self.root / "board.lcov"], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 0, output)
        self.assertIn(f"{'board.cpp':<28}      3      3   100.00", output)
        self.assertIn("Blocks only an ESP32 build compiles, not counted: 1\n  board.cpp:6-10\n", output)

    def test_takes_if_defined_use_esp32_as_a_block_only_an_esp32_build_compiles(self):
        (self.folder / "board.cpp").write_text("int f() {\n#if defined(USE_ESP32)  // a board\n  return 1;\n#else\n"
                                               "  return 0;\n#endif\n}\n")
        (self.root / "board.lcov").write_text(f"SF:{self.folder / 'board.cpp'}\nDA:1,1\nDA:5,1\nDA:7,1\n")
        code, output = self.run_report([self.root / "board.lcov"], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 0, output)
        self.assertIn("Blocks only an ESP32 build compiles, not counted: 1\n  board.cpp:3\n", output)

    def test_fails_on_a_block_under_another_condition_that_no_export_names(self):
        (self.folder / "board.cpp").write_text("int f() {\n#ifdef HAS_EXTRA\n  return 1;\n#elif HAS_OTHER\n"
                                               "  return 2;\n#else\n  return 0;\n#endif\n}\n")
        (self.root / "board.lcov").write_text(f"SF:{self.folder / 'board.cpp'}\nDA:1,1\nDA:7,1\nDA:9,1\n")
        code, output = self.run_report([self.root / "board.lcov"], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 1, output)
        self.assertIn("BLOCK NOT COUNTED: board.cpp:3 `defined(HAS_EXTRA)`", output)
        self.assertIn("BLOCK NOT COUNTED: board.cpp:5 `HAS_OTHER`", output)
        self.assertNotIn("board.cpp:7 `", output)

    def test_takes_a_block_with_no_counted_line_when_its_condition_holds_one_elsewhere_in_the_file(self):
        (self.folder / "board.cpp").write_text("#ifndef USE_ESP32\nstatic int x = 1;\n#endif\nint f() {\n"
                                               "#ifdef USE_ESP32\n  return 1;\n#else\n  return x;\n#endif\n}\n")
        (self.root / "board.lcov").write_text(f"SF:{self.folder / 'board.cpp'}\nDA:4,1\nDA:8,1\nDA:10,1\n")
        code, output = self.run_report([self.root / "board.lcov"], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 0, output)
        self.assertNotIn("BLOCK NOT COUNTED", output)

    def test_fails_on_a_block_that_only_another_file_holds_counted(self):
        text = "int {name}() {{\n#ifdef HAS_EXTRA\n  return 1;\n#endif\n  return 0;\n}}\n"
        (self.folder / "first.cpp").write_text(text.format(name="f"))
        (self.folder / "second.cpp").write_text(text.format(name="g"))
        (self.root / "both.lcov").write_text(f"SF:{self.folder / 'first.cpp'}\nDA:1,1\nDA:3,1\nDA:5,0\nDA:6,1\n"
                                             f"SF:{self.folder / 'second.cpp'}\nDA:1,1\nDA:5,1\nDA:6,1\n")
        code, output = self.run_report([self.root / "both.lcov"], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 1, output)
        self.assertIn("BLOCK NOT COUNTED: second.cpp:3 `defined(HAS_EXTRA)`", output)
        self.assertNotIn("BLOCK NOT COUNTED: first.cpp", output)

    def test_stops_on_a_python_export_with_lines_a_pragma_leaves_out(self):
        export = self.python_export("python", [1, 3, 5], [], [[3, 5]], [[3, 4]])
        data = json.loads(export.read_text())
        data["files"][str(self.folder / PYTHON_NAME)]["excluded_lines"] = [4]
        export.write_text(json.dumps(data))
        code, output = self.run_report([export], left_out=(HEADER_NAME, OTHER_HEADER_NAME))
        self.assertEqual(code, 2, output)
        self.assertIn("a pragma of coverage.py leaves out lines [4]", output)

    def test_stops_without_a_line_of_the_folder(self):
        (self.root / "empty.lcov").write_text("SF:/somewhere/else.h\nDA:1,1\nend_of_record\n")
        code, output = self.run_report([self.root / "empty.lcov"])
        self.assertEqual(code, 2, output)
        self.assertIn("no line of a file of the folder", output)

    def test_stops_on_a_branch_minimum_without_a_branch_of_the_folder(self):
        (self.root / "lines.lcov").write_text(lcov(self.folder, {2: 1, 3: 1, 5: 1, 6: 1}))
        code, output = self.run_report([self.root / "lines.lcov"], None, "--min-branches", "100")
        self.assertEqual(code, 2, output)
        self.assertIn("--min-branches with no branch of a file of the folder", output)

    def test_stops_on_an_export_of_another_kind(self):
        (self.root / "counts.txt").write_text("")
        code, output = self.run_report([self.root / "counts.txt"])
        self.assertEqual(code, 2, output)
        self.assertIn("not an .lcov or .json export", output)

    def test_leaves_out_a_blank_line_and_a_comment_line(self):
        (self.root / "all.lcov").write_text(lcov(self.folder, {1: 0, 2: 1, 3: 1, 4: 0, 5: 1, 6: 1}))
        code, output = self.run_report([self.root / "all.lcov"])
        self.assertEqual(code, 0, output)
        self.assertIn(f"{HEADER_NAME:<28}      4      4   100.00", output)
        self.assertIn("Lines never run: 0\n", output)

    def test_stops_on_a_folder_with_no_source_file(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0))
        self.folder = self.root / "empty"
        self.folder.mkdir()
        code, output = self.run_report(exports)
        self.assertEqual(code, 2, output)
        self.assertIn("no source file in", output)

    def test_stops_on_an_export_it_cannot_read(self):
        (self.root / "broken.json").write_text("{")
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0)) + [self.root / "broken.json"]
        code, output = self.run_report(exports)
        self.assertEqual(code, 2, output)
        self.assertIn("coverage report cannot run", output)


if __name__ == "__main__":
    unittest.main()
