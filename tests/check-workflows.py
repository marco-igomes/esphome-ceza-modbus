"""Fails when a checkout step of a GitHub workflow keeps the job's token in the checked-out repository.

Run with `python3 check-workflows.py`. Every `uses: actions/checkout@` step of .github/workflows/*.yml must set
`persist-credentials: false` under its `with:`.
"""

# Keeps the type hints as text, so `list[str] | None` also runs on Python 3.9
from __future__ import annotations

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
WORKFLOWS = Path(".github") / "workflows"
CHECKOUT = re.compile(r"^\s*(?:- )?uses: actions/checkout@")
PERSIST_CREDENTIALS_OFF = re.compile(r"^\s*persist-credentials: false\s*(?:#.*)?$")


def indent(line: str) -> int:
    return len(line) - len(line.lstrip())


def step_lines(lines: list[str], index: int) -> list[str]:
    """The lines of the step that holds line `index`: from its `- ` line to the next line at that indent or less."""
    start = index
    while start > 0 and not lines[start].lstrip().startswith("- "):
        start -= 1
    end = start + 1
    while end < len(lines) and (not lines[end].strip() or indent(lines[end]) > indent(lines[start])):
        end += 1
    return lines[start:end]


def problems(folder: Path = FOLDER) -> list[str]:
    workflows = sorted((folder / WORKFLOWS).glob("*.yml"))
    if not workflows:
        sys.exit(f"no workflow found in {WORKFLOWS}/: the check cannot run")
    found = []
    for path in workflows:
        lines = path.read_text(encoding="utf-8-sig").splitlines()
        for index, line in enumerate(lines):
            if CHECKOUT.match(line) and not any(PERSIST_CREDENTIALS_OFF.match(step_line)
                                                for step_line in step_lines(lines, index)):
                found.append(f"{path.relative_to(folder)}:{index + 1}: a checkout without persist-credentials: false")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print(f"workflows: {'every checkout sets persist-credentials: false' if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)
