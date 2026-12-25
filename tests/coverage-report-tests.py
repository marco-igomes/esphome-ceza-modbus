"""Tests of coverage-report.py: it joins the counts of two programs, leaves out lines with no code, sets the
excluded conditions apart, fails on an exclusion out of place and fails below a minimum.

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

TESTS = Path(__file__).resolve().parent
SPEC = importlib.util.spec_from_file_location("coverage_report", TESTS / "coverage-report.py")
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

    def test_stops_on_an_exclusion_without_a_condition_or_a_reason_or_of_another_header(self):
        exports = self.exports({2: 1}, (1, 1), {}, (0, 0))
        for exclusions in (f"{HEADER_NAME}:2 `x`\n", f"{HEADER_NAME}:2 x a reason\n", f"{HEADER_NAME}:2 `x a reason\n",
                           f"{HEADER_NAME}:2 `` a reason\n", "other.h:2 `x` a reason\n",
                           f"{HEADER_NAME}:two `x` a reason\n"):
            with self.subTest(exclusions):
                code, output = self.run_report(exports, exclusions)
                self.assertEqual(code, 2, output)
                self.assertIn("exclusions.txt:1: write <header>:<line> `<condition>` <reason>", output)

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

    def test_fails_on_a_header_left_out_that_left_out_does_not_name(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0))
        code, output = self.run_report(exports, None, "--min-lines", "100", "--min-branches", "100", left_out=())
        self.assertEqual(code, 1, output)
        self.assertIn(f"HEADER NOT COUNTED: {OTHER_HEADER_NAME}: no test program includes it", output)
        code, output = self.run_report(exports, None, left_out=(HEADER_NAME,))
        self.assertEqual(code, 1, output)
        self.assertIn(f"HEADER NOT COUNTED: {OTHER_HEADER_NAME}", output)

    def test_stops_without_a_line_of_the_folder(self):
        (self.root / "empty.lcov").write_text("SF:/somewhere/else.h\nDA:1,1\nend_of_record\n")
        code, output = self.run_report([self.root / "empty.lcov"])
        self.assertEqual(code, 2, output)
        self.assertIn("no line of a header of the folder", output)

    def test_stops_on_a_branch_minimum_without_a_branch_of_the_folder(self):
        (self.root / "lines.lcov").write_text(lcov(self.folder, {2: 1, 3: 1, 5: 1, 6: 1}))
        code, output = self.run_report([self.root / "lines.lcov"], None, "--min-branches", "100")
        self.assertEqual(code, 2, output)
        self.assertIn("--min-branches with no branch of a header of the folder", output)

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

    def test_stops_on_a_folder_with_no_header(self):
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0))
        self.folder = self.root / "empty"
        self.folder.mkdir()
        code, output = self.run_report(exports)
        self.assertEqual(code, 2, output)
        self.assertIn("no header in", output)

    def test_stops_on_an_export_it_cannot_read(self):
        (self.root / "broken.json").write_text("{")
        exports = self.exports({2: 1, 3: 1, 5: 1, 6: 1}, (1, 1), {}, (0, 0)) + [self.root / "broken.json"]
        code, output = self.run_report(exports)
        self.assertEqual(code, 2, output)
        self.assertIn("coverage report cannot run", output)


if __name__ == "__main__":
    unittest.main()
