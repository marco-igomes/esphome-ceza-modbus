"""Prints the line and branch coverage of each source file of the component, from the exports of llvm-cov and of
coverage.py.

Run with `make coverage`, which builds every test program with clang's source coverage, runs it and exports its
counts twice: `<program>.lcov` (lines) and `<program>.json` (branches). With INTEGRATION=1 it also exports the counts
of the integration tests' builds, and coverage.py's counts of the Python that ESPHome ran in the integration tests
and the config tests (one JSON export). The counts of all exports are joined: a line is run when any program ran it,
and a branch side is taken when any program took it.

  - a file is named by its path in the folder, such as `ceza-bus.h` or `sensor/__init__.py`
  - each --copies <folder> holds copies of the folder, such as the one ESPHome compiles in its build folder: a file
    under a folder of the same name as the component folder counts as the component's file. The report cannot run
    when the copy differs from the component's file
  - a branch is one condition (an `if`, each side of `&&` and `||`, a `?:`, a loop test, each `case` of a
    switch); it has two sides, true and false, and each side counts on its own. In Python, a line that can go on to
    two lines has a side for each
  - a line with no code (blank, or only a `//` comment) is left out
  - the lines between `#ifdef USE_ESP32` and its `#else` or `#endif` are named apart and not counted: only an ESP32
    build compiles them, and no test build is one
  - each line of the exclusions file, <file>:<line> `<condition>` <reason>, leaves the two sides of a C++ condition
    that is never false out of the totals; they are printed apart. `#` starts a comment line. The report fails when
    the line no longer holds the condition's text once, when no branch or more than one starts there, when both its
    sides were taken, or when its true side was never taken
  - a file of the folder that no export names is named at the end and not counted; the report fails unless it is
    named with --left-out

Usage: coverage-report.py --folder <component folder> [--copies <folder>]... [--exclusions <file>]
       [--left-out <file>]... [--min-lines <percent>] [--min-branches <percent>] <export file>...
Exit: 0 at or above both minimums with every exclusion in place, 1 below one of them, an exclusion out of place
or a file left out that --left-out does not name, 2 could not run.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

# The kind number llvm-cov gives a branch region in its JSON export
BRANCH_REGION_KIND = 4
COMMENT_START = "//"
SOURCE_SUFFIXES = (".h", ".cpp", ".py")
C_SUFFIXES = (".h", ".cpp")
# Only an ESP32 build compiles the lines of this block
ESP32_ONLY = "#ifdef USE_ESP32"
MIN_NAME_WIDTH = 28


class CannotRun(Exception):
    pass


def is_code(text: str) -> bool:
    stripped = text.strip()
    return bool(stripped) and not stripped.startswith(COMMENT_START)


class Sources:
    """The folder's source files by name, their path in the folder, and the copies of them the exports name."""

    def __init__(self, folder: Path, copies: list[Path]):
        self.folder = folder.resolve()
        self.paths = {path.relative_to(folder).as_posix(): path.resolve() for path in sorted(folder.rglob("*"))
                      if path.suffix in SOURCE_SUFFIXES and "__pycache__" not in path.parts}
        self.names = {path: name for name, path in self.paths.items()}
        self.copies = [copy.resolve() for copy in copies]
        self.copied: dict[Path, str | None] = {}

    def name_of(self, exported: str) -> str | None:
        """The name of the folder's file an export's file is, or None for a file of neither the folder nor a copy."""
        path = Path(exported).resolve()
        if path in self.names:
            return self.names[path]
        if path not in self.copied:
            self.copied[path] = self.copied_name(path)
        return self.copied[path]

    def copied_name(self, path: Path) -> str | None:
        for copies in self.copies:
            if not path.is_relative_to(copies):
                continue
            # The nearest folder of the component folder's name is the copy
            copy = next((parent for parent in path.parents
                         if parent.name == self.folder.name and parent.is_relative_to(copies)), None)
            name = path.relative_to(copy).as_posix() if copy is not None else None
            if name not in self.paths:
                return None
            if path.read_bytes() != self.paths[name].read_bytes():
                raise CannotRun(f"{path} is a copy of {name} that differs from it: build it again")
            return name
        return None


class Counts:
    """The counts of every export, joined, by the name of the folder's file."""

    def __init__(self, sources: Sources):
        self.sources = sources
        self.lines: dict[tuple[str, int], int] = {}
        # C++: (name, line, column, end line, end column): [true side taken, false side taken]
        self.branches: dict[tuple, list[bool]] = {}
        # Python: (name, line, the line it goes to, below 0 for an exit): taken
        self.jumps: dict[tuple[str, int, int], bool] = {}

    def add_line(self, name: str, number: int, count: int) -> None:
        self.lines[(name, number)] = max(self.lines.get((name, number), 0), count)

    def read(self, export: Path) -> None:
        if export.suffix == ".lcov":
            self.read_lcov(export.read_text(encoding="utf-8"))
        elif export.suffix == ".json":
            data = json.loads(export.read_text(encoding="utf-8"))
            if "meta" in data:
                self.read_python(data)
            else:
                self.read_branches(data)
        else:
            raise CannotRun(f"{export}: not an .lcov or .json export")

    def read_lcov(self, text: str) -> None:
        """The line counts of an lcov export of llvm-cov."""
        name = None
        for row in text.splitlines():
            if row.startswith("SF:"):
                name = self.sources.name_of(row[3:])
            elif row.startswith("DA:") and name:
                number, count = row[3:].split(",")[:2]
                self.add_line(name, int(number), int(count))

    def read_branches(self, data: dict) -> None:
        """The branches of a JSON export of llvm-cov."""
        for program in data["data"]:
            for exported_file in program["files"]:
                name = self.sources.name_of(exported_file["filename"])
                if name is None:
                    continue
                for line, column, end_line, end_column, true_count, false_count, *rest in exported_file["branches"]:
                    if rest[-1] != BRANCH_REGION_KIND:
                        continue
                    sides = self.branches.setdefault((name, line, column, end_line, end_column), [False, False])
                    sides[0] = sides[0] or true_count > 0
                    sides[1] = sides[1] or false_count > 0

    def read_python(self, data: dict) -> None:
        """The lines and branches of a JSON export of coverage.py, measured with branch coverage."""
        for exported, measured in data["files"].items():
            name = self.sources.name_of(exported)
            if name is None:
                continue
            if "executed_branches" not in measured:
                raise CannotRun(f"{exported}: measured without branch coverage")
            for number in measured["executed_lines"]:
                self.add_line(name, number, 1)
            for number in measured["missing_lines"]:
                self.add_line(name, number, 0)
            for line, target in measured["executed_branches"]:
                self.jumps[(name, line, target)] = True
            for line, target in measured["missing_branches"]:
                self.jumps.setdefault((name, line, target), False)


def esp32_only_blocks(lines: list[str]) -> list[list[int]]:
    """The code lines of each block between `#ifdef USE_ESP32` and its `#else` or `#endif`, a list for each block."""
    blocks: list[list[int]] = []
    depth, block_depth = 0, None
    for number, text in enumerate(lines, start=1):
        directive = text.strip()
        if directive.startswith("#"):
            if directive.startswith("#if"):
                depth += 1
                if block_depth is None and directive == ESP32_ONLY:
                    block_depth = depth
                    blocks.append([])
            elif directive.startswith("#el") and depth == block_depth:
                block_depth = None
            elif directive.startswith("#endif"):
                block_depth = None if depth == block_depth else block_depth
                depth -= 1
        elif block_depth is not None and is_code(text):
            blocks[-1].append(number)
    return [block for block in blocks if block]


def read_exclusions(path: Path | None, names: dict[str, Path]) -> dict[tuple[str, int, str], str]:
    """The exclusions file as {(file name, line, condition text): reason}."""
    exclusions = {}
    if path is None:
        return exclusions
    for number, row in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
        if not row.strip() or row.startswith("#"):
            continue
        place, _, rest = row.partition(" ")
        name, _, line = place.partition(":")
        condition, closing, reason = rest[1:].partition("`")
        if (name not in names or not line.isdigit() or not rest.startswith("`") or not closing
                or not condition.strip() or not reason.strip()):
            raise CannotRun(f"{path}:{number}: write <file>:<line> `<condition>` <reason>, with a file of the folder")
        exclusions[(name, int(line), condition)] = reason.strip()
    return exclusions


def place_exclusions(exclusions: dict[tuple[str, int, str], str], source: dict[str, list[str]],
                     branches: dict[tuple, list[bool]]) -> tuple[dict[tuple[str, int, int], str], list[str]]:
    """Each exclusion's branch as {(file name, line, column): its line for the report}, and a line for each
    exclusion out of place: its text not once on its line, no branch or more than one where it starts, both sides
    taken, or its true side never taken."""
    placed, problems = {}, []
    for (name, line, condition), reason in sorted(exclusions.items()):
        lines = source[name]
        text = lines[line - 1] if line <= len(lines) else ""
        if text.count(condition) != 1:
            problems.append(f"EXCLUSION MOVED: {name}:{line} does not hold `{condition}` once")
            continue
        column = text.index(condition) + 1
        sides = [taken for key, taken in branches.items() if key[:3] == (name, line, column)]
        if not sides:
            problems.append(f"EXCLUSION MOVED: {name}:{line}:{column} `{condition}` is not a branch")
            continue
        if len(sides) > 1:
            problems.append(f"EXCLUSION MOVED: {name}:{line}:{column} `{condition}`: {len(sides)} branches start "
                            "there")
            continue
        true_taken, false_taken = sides[0]
        if true_taken and false_taken:
            problems.append(f"EXCLUSION NOT NEEDED: {name}:{line} `{condition}`: both sides taken")
            continue
        if not true_taken:
            problems.append(f"EXCLUSION WRONG SIDE: {name}:{line} `{condition}`: true side never taken, "
                            "only a false side never taken may be left out")
            continue
        placed[(name, line, column)] = f"  {name}:{line}:{column} `{condition}` (false side never taken) {reason}"
    return placed, problems


def percent(part: int, whole: int) -> str:
    return f"{100 * part / whole:.2f}" if whole else "-"


def row(name: str, width: int, counts: list[int]) -> str:
    """A row of the table: lines, lines run, branch sides, sides taken."""
    return (f"{name:<{width}}{counts[0]:>7}{counts[1]:>7}{percent(counts[1], counts[0]):>9}"
            f"{counts[2]:>10}{counts[3]:>7}{percent(counts[3], counts[2]):>10}")


def jump_text(name: str, line: int, target: int) -> str:
    return f"  {name}:{line} to {f'line {target}' if target > 0 else 'the exit'}"


def report(folder: Path, exports: list[Path], exclusions_file: Path | None, min_lines: float | None,
           min_branches: float | None, left_out_on_purpose: list[str] | None = None,
           copies: list[Path] | None = None) -> tuple[list[str], bool]:
    """The report's lines, and whether both totals are at or above their minimums with no file left out but
    `left_out_on_purpose`."""
    sources = Sources(folder, copies or [])
    if not sources.paths:
        raise CannotRun(f"no source file in {folder}")
    exclusions = read_exclusions(exclusions_file, sources.paths)
    counts = Counts(sources)
    for export in exports:
        counts.read(export)
    if not counts.lines:
        raise CannotRun("no line of a file of the folder in the exports")
    if min_branches is not None and not counts.branches and not counts.jumps:
        raise CannotRun("--min-branches with no branch of a file of the folder in the exports")
    source = {name: path.read_text(encoding="utf-8").splitlines() for name, path in sources.paths.items()}
    code_lines = {key: count for key, count in counts.lines.items() if is_code(source[key[0]][key[1] - 1])}
    excluded, problems = place_exclusions(exclusions, source, counts.branches)

    included = sorted({key[0] for key in code_lines})
    width = max([MIN_NAME_WIDTH, *(len(name) + 2 for name in included)])
    rows = [f"{'File':<{width}}{'Lines':>7}{'Run':>7}{'Line %':>9}{'Branches':>10}{'Taken':>7}{'Branch %':>10}"]
    not_run, not_taken, esp32_only = [], [], []
    totals = [0, 0, 0, 0]
    for name in included:
        file_lines = sorted((key[1], count) for key, count in code_lines.items() if key[0] == name)
        file_branches = sorted((key[1:], sides) for key, sides in counts.branches.items() if key[0] == name)
        file_jumps = sorted((key[1:], taken) for key, taken in counts.jumps.items() if key[0] == name)
        file_counts = [0, 0, 0, 0]
        for line, count in file_lines:
            file_counts[0] += 1
            file_counts[1] += count > 0
            if count == 0:
                not_run.append(f"  {name}:{line}")
        for (line, column, *_), sides in file_branches:
            if (name, line, column) in excluded:
                continue
            file_counts[2] += 2
            file_counts[3] += sides[0] + sides[1]
            not_taken += [f"  {name}:{line}:{column} {side} side" for side, taken in zip(("true", "false"), sides)
                          if not taken]
        for (line, target), taken in file_jumps:
            file_counts[2] += 1
            file_counts[3] += taken
            if not taken:
                not_taken.append(jump_text(name, line, target))
        if name.endswith(C_SUFFIXES):
            for block in esp32_only_blocks(source[name]):
                left = [line for line in block if (name, line) not in code_lines]
                if left:
                    esp32_only.append(f"  {name}:{left[0]}" + (f"-{left[-1]}" if len(left) > 1 else ""))
        totals = [total + count for total, count in zip(totals, file_counts)]
        rows.append(row(name, width, file_counts))
    rows.append(row("Total", width, totals))
    rows += ["", f"Lines never run: {len(not_run)}", *not_run]
    rows += ["", f"Branch sides never taken: {len(not_taken)}", *not_taken]
    rows += ["", f"Excluded: {len(excluded)}", *[excluded[key] for key in sorted(excluded)]]
    rows += ["", f"Blocks only an ESP32 build compiles, not counted: {len(esp32_only)}", *esp32_only]
    not_included = [name for name in sources.paths if name not in included]
    rows += ["", "Files no export names, not counted: " + (", ".join(not_included) or "none")]
    problems += [f"FILE NOT COUNTED: {name}: no export names it and --left-out does not name it"
                 for name in not_included if name not in (left_out_on_purpose or [])]

    rows += problems
    passed = not problems
    for kind, minimum, run, total in (("lines", min_lines, totals[1], totals[0]),
                                      ("branches", min_branches, totals[3], totals[2])):
        if minimum is not None and 100 * run < minimum * total:
            rows.append(f"BELOW MINIMUM: {kind} {percent(run, total)} percent, minimum {minimum}")
            passed = False
    return rows, passed


def main(arguments: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--folder", type=Path, required=True)
    parser.add_argument("--copies", type=Path, action="append", default=[])
    parser.add_argument("--exclusions", type=Path)
    parser.add_argument("--left-out", action="append", default=[])
    parser.add_argument("--min-lines", type=float)
    parser.add_argument("--min-branches", type=float)
    parser.add_argument("exports", type=Path, nargs="+")
    options = parser.parse_args(arguments)
    try:
        rows, passed = report(options.folder, options.exports, options.exclusions, options.min_lines,
                              options.min_branches, options.left_out, options.copies)
    except (CannotRun, OSError, ValueError, KeyError, IndexError) as problem:
        print(f"coverage report cannot run: {problem}", file=sys.stderr)
        return 2
    print("\n".join(rows))
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
