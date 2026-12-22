"""Fails when a line that names a release of this repository names another than the newest one of CHANGELOG.md.

Run with `python3 check-release-lines.py`. The newest release is the first `## v<x.y.z>` heading of CHANGELOG.md.
The lines are each `github://marco-igomes/esphome-ceza-modbus@<ref>` and each `ref: <ref>` in README.md, docs/*.md
and examples/*.yaml.
Exit: 0 every line names the newest release, 1 a line names another, 2 could not run.
"""

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
CHANGELOG = "CHANGELOG.md"
RELEASE_HEADING = re.compile(r"^## (v\d+\.\d+\.\d+)\b", re.MULTILINE)
# The two ways a device file names a release: the source line and the ref of a git source
RELEASE_LINE = re.compile(r"github://marco-igomes/esphome-ceza-modbus@(\S+)|^\s*ref: (\S+)")
RELEASE_FILES = ("README.md", "docs/*.md", "examples/*.yaml")


def problems(folder: Path = FOLDER) -> list[str]:
    changelog = folder / CHANGELOG
    if not changelog.is_file():
        sys.exit(f"no {CHANGELOG} found: the check cannot run")
    heading = RELEASE_HEADING.search(changelog.read_text(encoding="utf-8-sig"))
    if heading is None:
        sys.exit(f"no release heading in {CHANGELOG}: the check cannot run")
    newest = heading.group(1)
    found = []
    for pattern in RELEASE_FILES:
        for path in sorted(folder.glob(pattern)):
            for number, line in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), start=1):
                for match in RELEASE_LINE.finditer(line):
                    named = match.group(1) or match.group(2)
                    if named != newest:
                        found.append(f"{path.relative_to(folder)}:{number}: names {named}, not {newest}")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print("release lines: " + ("each names the newest release" if not found else f"{len(found)} to fix"))
    sys.exit(1 if found else 0)
