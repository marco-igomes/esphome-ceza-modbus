"""Fails when a line that names a release of this repository names another than the newest one of CHANGELOG.md.

Run with `python3 check-release-lines.py`. The newest release is the first `## v<x.y.z>` heading of CHANGELOG.md.
The lines are each `github://marco-igomes/esphome-ceza-modbus@<ref>`, and each `ref: <ref>` of a git source whose
`url:` is this repository, in README.md, docs/*.md and examples/*.yaml.
Exit: 0 every line names the newest release, 1 a line names another, 2 could not run.
"""

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
CHANGELOG = "CHANGELOG.md"
REPOSITORY = "marco-igomes/esphome-ceza-modbus"
RELEASE_HEADING = re.compile(r"^## (v\d+\.\d+\.\d+[\w.+-]*)", re.MULTILINE)
# A release in a source line ends at a space, a quote, a backtick or a closing bracket
SOURCE_LINE = re.compile(rf"github://{REPOSITORY}@([^\s\"'`)\]]+)")
# A key of a git source, its value without quotes
GIT_SOURCE_KEY = re.compile(r"^( *)(ref|url): [\"']?([^\s\"'`]+)")
RELEASE_FILES = ("README.md", "docs/*.md", "examples/*.yaml")


def cannot_run(reason: str):
    """Prints why the check cannot run and exits 2."""
    print(f"{reason}: the check cannot run", file=sys.stderr)
    sys.exit(2)


def indentation(line: str) -> int:
    """The spaces before a line's text; a blank line counts as none."""
    return len(line) - len(line.lstrip(" ")) if line.strip() else 0


def git_source_refs(lines: list[str]) -> list[tuple[int, str]]:
    """The line number and value of each `ref:` beside a `url:` of this repository in the same mapping."""
    keys = [GIT_SOURCE_KEY.match(line) for line in lines]
    refs = []
    for index, key in enumerate(keys):
        if key is None or key.group(2) != "ref":
            continue
        indent = len(key.group(1))
        siblings = []
        for step in (-1, 1):
            other = index + step
            while 0 <= other < len(lines) and indentation(lines[other]) >= indent > 0:
                siblings.append(keys[other])
                other += step
        if any(sibling is not None and len(sibling.group(1)) == indent and sibling.group(2) == "url"
               and REPOSITORY in sibling.group(3) for sibling in siblings):
            refs.append((index + 1, key.group(3)))
    return refs


def problems(folder: Path = FOLDER) -> list[str]:
    changelog = folder / CHANGELOG
    if not changelog.is_file():
        cannot_run(f"no {CHANGELOG} found")
    heading = RELEASE_HEADING.search(changelog.read_text(encoding="utf-8-sig"))
    if heading is None:
        cannot_run(f"no release heading in {CHANGELOG}")
    newest = heading.group(1)
    found = []
    for pattern in RELEASE_FILES:
        for path in sorted(folder.glob(pattern)):
            lines = path.read_text(encoding="utf-8-sig").splitlines()
            named = [(number, match.group(1)) for number, line in enumerate(lines, start=1)
                     for match in SOURCE_LINE.finditer(line)]
            for number, release in sorted(named + git_source_refs(lines)):
                if release != newest:
                    found.append(f"{path.relative_to(folder)}:{number}: names {release}, not {newest}")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print("release lines: " + ("each names the newest release" if not found else f"{len(found)} to fix"))
    sys.exit(1 if found else 0)
