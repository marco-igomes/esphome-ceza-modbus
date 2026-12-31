"""Says whether a change holds more than docs: the tests and the firmware builds run only for such a change.

Run with `python3 what-changed.py <commit>`. It compares HEAD with the commit it left `<commit>` at, their merge
base, and prints `code=true` or `code=false`; on stderr, the changed files that are not docs. CI's job "What changed,
docs or code" runs it with the commit the change starts from, and `script/release.py` asks it whether a release
branch changes more than docs.
A changed file is docs when
  - its name ends in `.md`, it is `LICENSE`, or it is under `docs/` or `.github/ISSUE_TEMPLATE/`;
  - it is an example, `examples/*.yaml`, and its two sides differ only in the release their lines name, as
    `check-release-lines.py` reads it. No test builds what an example names: `example-source.py` writes the copies
    the tests build, with the component of the clone.
Every other changed file is code: also an example added or removed, and both names of a moved file. Everything
counts as code when there is no commit to compare with, such as an empty value or the zeros of a new branch, or
when git cannot compare the two.
Exit: 0 said, 2 could not run.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import importlib.util
import re
import subprocess
import sys
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parent
FOLDER = SCRIPTS.parent
DOCS = re.compile(r"\.md$|^docs/|^LICENSE$|^\.github/ISSUE_TEMPLATE/")
EXAMPLE = re.compile(r"^examples/[^/]+\.yaml$")
# What stands for each release an example names, when its two sides are compared
RELEASE_MARK = "<release>"


def load_release_lines():
    """Loads `script/check-release-lines.py`, whose name is no module name."""
    spec = importlib.util.spec_from_file_location("check_release_lines", SCRIPTS / "check-release-lines.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


RELEASE_LINES = load_release_lines()


def git(folder: Path, *arguments: str) -> str | None:
    """What a git command prints in `folder`, or None when it fails."""
    completed = subprocess.run(["git", "-C", str(folder), *arguments], capture_output=True)
    return completed.stdout.decode("utf-8", errors="surrogateescape") if completed.returncode == 0 else None


def without_release(text: str) -> str:
    """The text of an example with a mark in place of each release its lines name."""
    return RELEASE_LINES.with_values(text, lambda value: RELEASE_MARK)


def is_docs(folder: Path, name: str, before: str, after: str) -> bool:
    """Whether the change of the file `name` between the commits `before` and `after` is a change to the docs."""
    if DOCS.search(name):
        return True
    if not EXAMPLE.match(name):
        return False
    sides = [git(folder, "show", f"{commit}:{name}") for commit in (before, after)]
    # A side git cannot show: the example was added or removed
    return None not in sides and without_release(sides[0]) == without_release(sides[1])


def code_files(base: str, head: str = "HEAD", folder: Path = FOLDER) -> list[str] | None:
    """The changed files that are not docs, between `head` and the commit it left `base` at. None when git cannot
    compare the two: everything then counts as code."""
    commits = [git(folder, "rev-parse", "--verify", "--quiet", "--end-of-options", f"{ref}^{{commit}}")
               for ref in (base, head)]
    if None in commits:
        return None
    after = commits[1].strip()
    before = git(folder, "merge-base", commits[0].strip(), after)
    # Both names of a moved file: one moved into docs/ is a change to where it came from
    names = None if before is None else git(folder, "diff", "--name-only", "--no-renames", "-z", before.strip(), after)
    if names is None:
        return None
    return sorted(name for name in names.split("\0") if name and not is_docs(folder, name, before.strip(), after))


def main(arguments: list[str], folder: Path = FOLDER) -> int:
    if len(arguments) != 1:
        print("usage: what-changed.py <commit>", file=sys.stderr)
        return 2
    found = code_files(arguments[0], folder=folder)
    if found is None:
        print("no commit to compare with: everything counts as code", file=sys.stderr)
    elif found:
        print("changed, and not docs:\n" + "\n".join(f"  {name}" for name in found), file=sys.stderr)
    else:
        print("the docs alone changed", file=sys.stderr)
    print(f"code={'false' if found == [] else 'true'}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
