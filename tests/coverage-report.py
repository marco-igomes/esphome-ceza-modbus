"""Prints the line and branch coverage of each header of the component, from the exports of llvm-cov.

Run with `make coverage`, which builds every test program with clang's source coverage, runs it and exports its
counts twice: `<program>.lcov` (lines) and `<program>.json` (branches). The counts of all programs are joined: a
line is run when any program ran it, and a branch side is taken when any program took it.

  - a branch is one condition (an `if`, each side of `&&` and `||`, a `?:`, a loop test, each `case` of a
    switch); it has two sides, true and false, and each side counts on its own
  - a line with no code (blank, or only a `//` comment) is left out
  - each line of the exclusions file, <header>:<line> `<condition>` <reason>, leaves the two sides of a
    condition that is never false out of the totals; they are printed apart. `#` starts a comment line. The report
    fails when the line no longer holds the condition's text once, when no branch or more than one starts there,
    when both its sides were taken, or when its true side was never taken
  - a header of the folder that no program includes is named at the end and not counted; the report fails unless
    it is named with --left-out

Usage: coverage-report.py --folder <component folder> [--exclusions <file>] [--left-out <header>]...
       [--min-lines <percent>] [--min-branches <percent>] <export file>...
Exit: 0 at or above both minimums with every exclusion in place, 1 below one of them, an exclusion out of place
or a header left out that --left-out does not name, 2 could not run.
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


class CannotRun(Exception):
    pass


def is_code(text: str) -> bool:
    stripped = text.strip()
    return bool(stripped) and not stripped.startswith(COMMENT_START)


def read_lines(export: Path, headers: dict[str, Path], lines: dict[tuple[str, int], int]) -> None:
    """Adds the line counts of one lcov export to `lines`, by (header name, line number)."""
    header = None
    for row in export.read_text().splitlines():
        if row.startswith("SF:"):
            path = Path(row[3:]).resolve()
            header = path.name if headers.get(path.name) == path else None
        elif row.startswith("DA:") and header:
            number, count = row[3:].split(",")[:2]
            key = (header, int(number))
            lines[key] = max(lines.get(key, 0), int(count))


def read_branches(export: Path, headers: dict[str, Path], branches: dict[tuple, list[bool]]) -> None:
    """Adds the branches of one JSON export to `branches`, by (header name, line, column, end line, end column):
    [true side taken, false side taken]."""
    for data in json.loads(export.read_text())["data"]:
        for exported_file in data["files"]:
            path = Path(exported_file["filename"]).resolve()
            if headers.get(path.name) != path:
                continue
            for line, column, end_line, end_column, true_count, false_count, *rest in exported_file["branches"]:
                if rest[-1] != BRANCH_REGION_KIND:
                    continue
                sides = branches.setdefault((path.name, line, column, end_line, end_column), [False, False])
                sides[0] = sides[0] or true_count > 0
                sides[1] = sides[1] or false_count > 0


def read_exclusions(path: Path | None, headers: dict[str, Path]) -> dict[tuple[str, int, str], str]:
    """The exclusions file as {(header name, line, condition text): reason}."""
    exclusions = {}
    if path is None:
        return exclusions
    for number, row in enumerate(path.read_text().splitlines(), start=1):
        if not row.strip() or row.startswith("#"):
            continue
        place, _, rest = row.partition(" ")
        header, _, line = place.partition(":")
        condition, closing, reason = rest[1:].partition("`")
        if (header not in headers or not line.isdigit() or not rest.startswith("`") or not closing
                or not condition.strip() or not reason.strip()):
            raise CannotRun(f"{path}:{number}: write <header>:<line> `<condition>` <reason>, with a header of the "
                            "folder")
        exclusions[(header, int(line), condition)] = reason.strip()
    return exclusions


def place_exclusions(exclusions: dict[tuple[str, int, str], str], source: dict[str, list[str]],
                     branches: dict[tuple, list[bool]]) -> tuple[dict[tuple[str, int, int], str], list[str]]:
    """Each exclusion's branch as {(header name, line, column): its line for the report}, and a line for each
    exclusion out of place: its text not once on its line, no branch or more than one where it starts, both sides
    taken, or its true side never taken."""
    placed, problems = {}, []
    for (header, line, condition), reason in sorted(exclusions.items()):
        lines = source[header]
        text = lines[line - 1] if line <= len(lines) else ""
        if text.count(condition) != 1:
            problems.append(f"EXCLUSION MOVED: {header}:{line} does not hold `{condition}` once")
            continue
        column = text.index(condition) + 1
        sides = [taken for key, taken in branches.items() if key[:3] == (header, line, column)]
        if not sides:
            problems.append(f"EXCLUSION MOVED: {header}:{line}:{column} `{condition}` is not a branch")
            continue
        if len(sides) > 1:
            problems.append(f"EXCLUSION MOVED: {header}:{line}:{column} `{condition}`: {len(sides)} branches start "
                            "there")
            continue
        true_taken, false_taken = sides[0]
        if true_taken and false_taken:
            problems.append(f"EXCLUSION NOT NEEDED: {header}:{line} `{condition}`: both sides taken")
            continue
        if not true_taken:
            problems.append(f"EXCLUSION WRONG SIDE: {header}:{line} `{condition}`: true side never taken, "
                            "only a false side never taken may be left out")
            continue
        placed[(header, line, column)] = f"  {header}:{line}:{column} `{condition}` (false side never taken) {reason}"
    return placed, problems


def percent(part: int, whole: int) -> str:
    return f"{100 * part / whole:.2f}" if whole else "-"


def report(folder: Path, exports: list[Path], exclusions_file: Path | None, min_lines: float | None,
           min_branches: float | None, left_out_on_purpose: list[str] | None = None) -> tuple[list[str], bool]:
    """The report's lines, and whether both totals are at or above their minimums with no header left out but
    `left_out_on_purpose`."""
    headers = {path.name: path.resolve() for path in sorted(folder.glob("*.h"))}
    if not headers:
        raise CannotRun(f"no header in {folder}")
    exclusions = read_exclusions(exclusions_file, headers)
    lines: dict[tuple[str, int], int] = {}
    branches: dict[tuple, list[bool]] = {}
    for export in exports:
        if export.suffix == ".lcov":
            read_lines(export, headers, lines)
        elif export.suffix == ".json":
            read_branches(export, headers, branches)
        else:
            raise CannotRun(f"{export}: not an .lcov or .json export")
    if not lines:
        raise CannotRun("no line of a header of the folder in the exports")
    if min_branches is not None and not branches:
        raise CannotRun("--min-branches with no branch of a header of the folder in the exports")
    source = {name: path.read_text().splitlines() for name, path in headers.items()}
    code_lines = {key: count for key, count in lines.items() if is_code(source[key[0]][key[1] - 1])}
    excluded, problems = place_exclusions(exclusions, source, branches)

    rows = [f"{'Header':<28}{'Lines':>7}{'Run':>7}{'Line %':>9}{'Branches':>10}{'Taken':>7}{'Branch %':>10}"]
    not_run, not_taken = [], []
    totals = [0, 0, 0, 0]
    included = sorted({key[0] for key in code_lines})
    for header in included:
        header_lines = sorted((key[1], count) for key, count in code_lines.items() if key[0] == header)
        header_branches = sorted((key[1:], sides) for key, sides in branches.items() if key[0] == header)
        counts = [0, 0, 0, 0]
        for line, count in header_lines:
            counts[0] += 1
            counts[1] += count > 0
            if count == 0:
                not_run.append(f"  {header}:{line}")
        for (line, column, *_), sides in header_branches:
            if (header, line, column) in excluded:
                continue
            counts[2] += 2
            counts[3] += sides[0] + sides[1]
            not_taken += [f"  {header}:{line}:{column} {side} side" for side, taken in zip(("true", "false"), sides)
                          if not taken]
        totals = [total + count for total, count in zip(totals, counts)]
        rows.append(f"{header:<28}{counts[0]:>7}{counts[1]:>7}{percent(counts[1], counts[0]):>9}"
                    f"{counts[2]:>10}{counts[3]:>7}{percent(counts[3], counts[2]):>10}")
    rows.append(f"{'Total':<28}{totals[0]:>7}{totals[1]:>7}{percent(totals[1], totals[0]):>9}"
                f"{totals[2]:>10}{totals[3]:>7}{percent(totals[3], totals[2]):>10}")
    rows += ["", f"Lines never run: {len(not_run)}", *not_run]
    rows += ["", f"Branch sides never taken: {len(not_taken)}", *not_taken]
    rows += ["", f"Excluded: {len(excluded)}", *[excluded[key] for key in sorted(excluded)]]
    not_included = [name for name in headers if name not in included]
    rows += ["", "Headers no test program includes, not counted: " + (", ".join(not_included) or "none")]
    problems += [f"HEADER NOT COUNTED: {name}: no test program includes it and --left-out does not name it"
                 for name in not_included if name not in (left_out_on_purpose or [])]

    rows += problems
    passed = not problems
    for name, minimum, run, total in (("lines", min_lines, totals[1], totals[0]),
                                      ("branches", min_branches, totals[3], totals[2])):
        if minimum is not None and 100 * run < minimum * total:
            rows.append(f"BELOW MINIMUM: {name} {percent(run, total)} percent, minimum {minimum}")
            passed = False
    return rows, passed


def main(arguments: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--folder", type=Path, required=True)
    parser.add_argument("--exclusions", type=Path)
    parser.add_argument("--left-out", action="append", default=[])
    parser.add_argument("--min-lines", type=float)
    parser.add_argument("--min-branches", type=float)
    parser.add_argument("exports", type=Path, nargs="+")
    options = parser.parse_args(arguments)
    try:
        rows, passed = report(options.folder, options.exports, options.exclusions, options.min_lines,
                              options.min_branches, options.left_out)
    except (CannotRun, OSError, ValueError, KeyError, IndexError) as problem:
        print(f"coverage report cannot run: {problem}", file=sys.stderr)
        return 2
    print("\n".join(rows))
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
