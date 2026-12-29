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
    build compiles them, and no test build is one. A block under another condition must be compiled by a build
    that was measured: the report fails when no export names a line under that condition in the block's file
  - the report cannot run on a Python export with lines that a pragma of coverage.py leaves out
  - each line of the exclusions file, <file>:<line> `<condition>` <reason>, leaves the two sides of a C++ condition
    that is never false out of the totals; they are printed apart. `#` starts a comment line. The report fails when
    the line no longer holds the condition's text once, when no branch or more than one starts there, when both its
    sides were taken, or when its true side was never taken. An exclusion of a file named with --left-out that no
    export names is not checked, and named apart
  - a file of the folder that no export names is named at the end and not counted; the report fails unless it is
    named with --left-out

Usage: coverage-report.py --folder <component folder> [--copies <folder>]... [--exclusions <file>]
       [--left-out <file>]... [--min-lines <percent>] [--min-branches <percent>] <export file>...
Exit: 0 at or above both minimums with every exclusion in place, 1 below one of them, an exclusion out of place,
a block that no measured build compiles or a file left out that --left-out does not name, 2 could not run.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

# The kind number llvm-cov gives a branch region in its JSON export
BRANCH_REGION_KIND = 4
COMMENT_START = "//"
SOURCE_SUFFIXES = (".h", ".cpp", ".py")
C_SUFFIXES = (".h", ".cpp")
# Only an ESP32 build compiles the lines of a block with this condition, as conditional_blocks gives it
ESP32_ONLY = "defined(USE_ESP32)"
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
            if measured.get("excluded_lines"):
                raise CannotRun(f"{exported}: a pragma of coverage.py leaves out lines "
                                f"{measured['excluded_lines']}: the report counts every line")
            for number in measured["executed_lines"]:
                self.add_line(name, number, 1)
            for number in measured["missing_lines"]:
                self.add_line(name, number, 0)
            for line, target in measured["executed_branches"]:
                self.jumps[(name, line, target)] = True
            for line, target in measured["missing_branches"]:
                self.jumps.setdefault((name, line, target), False)


def condition_of(directive: str) -> str:
    """The condition of an `#if`, `#ifdef`, `#ifndef` or `#elif` line; `#ifdef X` reads `defined(X)`."""
    keyword, _, condition = directive[1:].strip().partition(" ")
    condition = condition.split(COMMENT_START)[0].strip()
    if keyword == "ifdef":
        return f"defined({condition})"
    return f"!defined({condition})" if keyword == "ifndef" else condition


def condition_of_else(conditions: list[str]) -> str:
    """The condition of the `#else` block that follows the blocks of these conditions."""
    if len(conditions) > 1:
        return f"!({' || '.join(conditions)})"
    if re.fullmatch(r"!?defined\(\w+\)", conditions[0]):
        return conditions[0][1:] if conditions[0].startswith("!") else f"!{conditions[0]}"
    return f"!({conditions[0]})"


def conditional_blocks(lines: list[str]) -> list[tuple[str, list[int]]]:
    """Each block between an `#if…`, `#elif` or `#else` line and the next line of its level that ends it, as its
    condition and its code lines. A block inside an ESP32-only block is left to that block."""
    blocks: list[tuple[str, list[int]]] = []
    # For each open `#if…`: the conditions of its blocks so far, and the lines of its open block
    open_ifs: list[tuple[list[str], list[list[int] | None]]] = []

    def start_block(conditions: list[str], enclosing) -> list[int] | None:
        if any(outer[-1] == ESP32_ONLY for outer, _ in enclosing):
            return None
        blocks.append((conditions[-1], []))
        return blocks[-1][1]

    for number, text in enumerate(lines, start=1):
        directive = text.strip()
        if directive.startswith("#"):
            keyword = directive[1:].strip()
            if keyword.startswith("if"):
                conditions = [condition_of(directive)]
                open_ifs.append((conditions, [start_block(conditions, open_ifs)]))
            elif keyword.startswith("el") and open_ifs:
                conditions, open_block = open_ifs[-1]
                conditions.append(condition_of(directive) if keyword.startswith("elif")
                                  else condition_of_else(conditions))
                open_block[0] = start_block(conditions, open_ifs[:-1])
            elif keyword.startswith("endif") and open_ifs:
                open_ifs.pop()
        elif is_code(text):
            for _, open_block in open_ifs:
                if open_block[0] is not None:
                    open_block[0].append(number)
    return [block for block in blocks if block[1]]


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
    included = sorted({key[0] for key in code_lines})
    # An exclusion of a file left out with --left-out has no branch in this run
    not_checked = sorted(key for key in exclusions
                         if key[0] not in included and key[0] in (left_out_on_purpose or []))
    excluded, problems = place_exclusions({key: reason for key, reason in exclusions.items()
                                           if key not in not_checked}, source, counts.branches)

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
            # For each other condition: its first block's line, and whether an export names a line under it
            other_conditions: dict[str, list] = {}
            for condition, block in conditional_blocks(source[name]):
                left = [line for line in block if (name, line) not in code_lines]
                if condition != ESP32_ONLY:
                    found = other_conditions.setdefault(condition, [block[0], False])
                    found[1] = found[1] or len(left) < len(block)
                elif left:
                    esp32_only.append(f"  {name}:{left[0]}" + (f"-{left[-1]}" if len(left) > 1 else ""))
            problems += [f"BLOCK NOT COUNTED: {name}:{line} `{condition}`: no export names a line under it in this "
                         f"file, so no build that was measured compiles it"
                         for condition, (line, is_counted) in other_conditions.items() if not is_counted]
        totals = [total + count for total, count in zip(totals, file_counts)]
        rows.append(row(name, width, file_counts))
    rows.append(row("Total", width, totals))
    rows += ["", f"Lines never run: {len(not_run)}", *not_run]
    rows += ["", f"Branch sides never taken: {len(not_taken)}", *not_taken]
    rows += ["", f"Excluded: {len(excluded)}", *[excluded[key] for key in sorted(excluded)]]
    rows += ["", f"Exclusions of files left out, not checked: {len(not_checked)}",
             *[f"  {name}:{line} `{condition}`" for name, line, condition in not_checked]]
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
