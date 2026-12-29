"""Fails when a line of the `## Unreleased` section of CHANGELOG.md is not under `### Breaking`, `### New` or
`### Fixed`.

Run with `python3 check-changelog.py`. The heading a line is under says how far the next release moves the version:
`script/release.py` reads it. `## Unreleased` must be the first section, and every other `## ` heading the heading
of a release, `## v<x.y.z> (<date>)`: another one would end the section early. A changelog without `## Unreleased`
passes.
Exit: 0 every line is under one of the three headings, 1 a line is not, 2 could not run.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
CHANGELOG = "CHANGELOG.md"
UNRELEASED = "## Unreleased"
LEVELS = ("Breaking", "New", "Fixed")
LEVEL_NAMES = ", ".join(f"`### {level}`" for level in LEVELS[:-1]) + f" or `### {LEVELS[-1]}`"
SECTION_HEADING = re.compile(r"^## ")
RELEASE_HEADING = re.compile(r"^## v\d+\.\d+\.\d+ \(.+\)\s*$")
LEVEL_HEADING = re.compile(r"^### (?P<name>.*\S)\s*$")


def read_unreleased(text: str) -> tuple[dict[str, list[str]], list[str]]:
    """The lines of `## Unreleased` under each of its headings, blank ones too, and what breaks the form: each
    `<line number>: <what>`."""
    by_level: dict[str, list[str]] = {}
    found = []
    is_inside, section_count = False, 0
    # None before the first heading and under a heading that is not a level
    level: str | None = None
    is_outside_reported = False
    for number, line in enumerate(text.splitlines(), start=1):
        if SECTION_HEADING.match(line):
            is_inside = line.strip() == UNRELEASED
            if is_inside and section_count > 0:
                found.append(f"{number}: `{UNRELEASED}` is not the first section")
            if not is_inside and RELEASE_HEADING.match(line) is None:
                found.append(f"{number}: `{line.strip()}` is not `{UNRELEASED}` or `## v<x.y.z> (<date>)`")
            section_count += 1
            level, is_outside_reported = None, False
            continue
        if not is_inside:
            continue
        heading = LEVEL_HEADING.match(line)
        if heading is not None:
            is_level = heading["name"] in LEVELS
            if not is_level:
                found.append(f"{number}: `{line.strip()}` is not {LEVEL_NAMES}")
            elif heading["name"] in by_level:
                found.append(f"{number}: a second `### {heading['name']}`")
            level = heading["name"] if is_level else None
            # The lines under a heading that is not a level are reported with it
            is_outside_reported = not is_level
            if is_level:
                by_level.setdefault(level, [])
        elif level is not None:
            by_level[level].append(line)
        elif line.strip() and not is_outside_reported:
            found.append(f"{number}: a line that is not under {LEVEL_NAMES}")
            is_outside_reported = True
    return by_level, found


def problems(folder: Path = FOLDER) -> list[str]:
    changelog = folder / CHANGELOG
    if not changelog.is_file():
        print(f"no {CHANGELOG} found: the check cannot run", file=sys.stderr)
        sys.exit(2)
    return [f"{CHANGELOG}:{problem}" for problem in read_unreleased(changelog.read_text(encoding="utf-8-sig"))[1]]


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print("changelog: " + (f"each line of {UNRELEASED} is under a heading" if not found else f"{len(found)} to fix"))
    sys.exit(1 if found else 0)
