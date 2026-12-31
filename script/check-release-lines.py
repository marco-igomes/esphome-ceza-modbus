"""Fails when a line that names a release of this repository names another than the newest one of CHANGELOG.md.

Run with `python3 check-release-lines.py`. The newest release is the first `## v<x.y.z>` heading of CHANGELOG.md.
The lines are each `github://marco-igomes/esphome-ceza-modbus@<ref>`, and each `ref: <ref>` of a git source, in
README.md, docs/*.md and examples/*.yaml; a `ref:` is left out when its own mapping has a `url:` that does not read
as this repository's. The owner and the name are compared without case, as GitHub does.
The check finds `@<release>` and `ref:` by pattern. A ref written another way is not checked: the person reviewing
the change must catch it. A release followed by `/` or `=` reads as the release alone. A `ref:` is not counted when
its mapping's `url:` is a folded block or a substitution, or when the `ref` key is quoted, has a space before its
colon or has its value on the next line.
With `--tagged` it also fails when `origin` has no tag of the newest release: ESPHome cannot fetch a release that
has no tag. CI runs it so on `main`.
Exit: 0 every line names the newest release, 1 a line names another or the tag is missing, 2 could not run, also
when no line names a release.
"""

import re
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path
from typing import NoReturn

FOLDER = Path(__file__).resolve().parent.parent
CHANGELOG = "CHANGELOG.md"
REPOSITORY = "marco-igomes/esphome-ceza-modbus"
# A release by its shape; it never ends in a `.`, so a full stop after it is not part of it
RELEASE = r"v\d+\.\d+\.\d+(?:[\w.+-]*[\w+-])?"
RELEASE_HEADING = re.compile(rf"^## (?P<release>{RELEASE})", re.MULTILINE)
# A value a line names: a release, or else the text up to a space, a quote, a backtick, a comma or a closing bracket
NAMED_VALUE = rf"{RELEASE}|[^\s\"'`,)\]}}]+"
SOURCE_LINE = re.compile(rf"github://{REPOSITORY}@(?P<value>{NAMED_VALUE})", re.IGNORECASE)
# A `ref:` or `url:` key with its value without quotes: at the start of a line, after a `- `, or inside a flow mapping
GIT_SOURCE_KEY = re.compile(rf"(?:^[ \t]*(?:-[ \t]+)?|(?P<flow>[{{,])[ \t]*)(?P<key>ref|url):[ \t]+"
                            rf"[\"']?(?P<value>{NAMED_VALUE})")
# The start of a `ref:` up to its value
REF_KEY = r"ref:[ \t]+[\"']?"
THIS_REPOSITORY_URL = re.compile(rf"\b{REPOSITORY}(?:\.git)?(?![\w.-])", re.IGNORECASE)
# A line that ends a mapping of a code block in a docs page: its fence
CODE_FENCE = re.compile(r"^[ \t]*(?:```|~~~)")
RELEASE_FILES = ("README.md", "docs/*.md", "examples/*.yaml")


def cannot_run(reason: str) -> NoReturn:
    """Prints why the check cannot run and exits 2."""
    print(f"{reason}: the check cannot run", file=sys.stderr)
    sys.exit(2)


def text_column(line: str) -> int:
    """The column of a line's first character that is not white space."""
    return len(line) - len(line.lstrip())


def is_blank_or_comment(line: str) -> bool:
    return not line.strip() or line.lstrip().startswith("#")


def mapping_urls(lines: list[str], index: int, key_column: int) -> list[str]:
    """The `url:` values of the block mapping that holds the key at `key_column` on lines[index]: the lines above
    and below it up to one that starts left of the key, a list item's `- ` line being the mapping's first."""
    urls = []
    is_first_line = text_column(lines[index]) < key_column
    for direction in (1,) if is_first_line else (-1, 1):
        other_index = index + direction
        while 0 <= other_index < len(lines) and not CODE_FENCE.match(lines[other_index]):
            line = lines[other_index]
            other_index += direction
            if is_blank_or_comment(line) or text_column(line) > key_column:
                continue
            first_key = GIT_SOURCE_KEY.match(line)
            is_url = first_key is not None and first_key.start("key") == key_column and first_key["key"] == "url"
            starts_a_mapping = text_column(line) < key_column
            is_this_mappings_url = is_url and not (starts_a_mapping and direction == 1)
            if is_this_mappings_url:
                urls.append(first_key["value"])
            if starts_a_mapping:
                break
    return urls


def git_source_refs(lines: list[str]) -> list[tuple[int, str]]:
    """The line number and value of each `ref:` whose mapping has no `url:`, or one that reads as this repository's."""
    refs = []
    for index, line in enumerate(lines):
        keys = list(GIT_SOURCE_KEY.finditer(line))
        for key in keys:
            if key["key"] != "ref":
                continue
            if key["flow"] is None:
                urls = mapping_urls(lines, index, key.start("key"))
            else:
                urls = [other["value"] for other in keys if other["flow"] is not None and other["key"] == "url"]
            if not urls or any(THIS_REPOSITORY_URL.search(url) for url in urls):
                refs.append((index + 1, key["value"]))
    return refs


def with_values(text: str, new_value: Callable[[str], str]) -> str:
    """The text with `new_value(<value>)` in place of each value a line names: after the `@` of a source line, and in
    each `ref:` that git_source_refs counts."""
    def source_line(named: re.Match) -> str:
        # The value ends the text the pattern finds
        return named[0][:-len(named["value"])] + new_value(named["value"])

    lines = text.splitlines(keepends=True)
    refs: dict[int, list[str]] = {}
    for number, value in git_source_refs(text.splitlines()):
        refs.setdefault(number, []).append(value)
    for index, line in enumerate(lines):
        line = SOURCE_LINE.sub(source_line, line)
        for value in refs.get(index + 1, []):
            line = re.sub(rf"({REF_KEY}){re.escape(value)}", lambda key, value=value: key[1] + new_value(value), line,
                          count=1)
        lines[index] = line
    return "".join(lines)


def newest_release(folder: Path = FOLDER) -> str:
    """The release of the first `## v<x.y.z>` heading of CHANGELOG.md."""
    changelog = folder / CHANGELOG
    if not changelog.is_file():
        cannot_run(f"no {CHANGELOG} found")
    heading = RELEASE_HEADING.search(changelog.read_text(encoding="utf-8-sig"))
    if heading is None:
        cannot_run(f"no release heading in {CHANGELOG}")
    return heading["release"]


def is_tagged(release: str, folder: Path = FOLDER) -> bool:
    """Whether `origin` has the tag `release`."""
    # With --exit-code, git ls-remote exits 2 when origin has no such ref
    listing = subprocess.run(["git", "-C", str(folder), "ls-remote", "--exit-code", "--tags", "origin",
                              f"refs/tags/{release}"], capture_output=True, text=True)
    if listing.returncode not in (0, 2):
        cannot_run(f"git could not list the tags of origin ({listing.stderr.strip()})")
    return listing.returncode == 0


def problems(folder: Path = FOLDER, is_tag_needed: bool = False) -> list[str]:
    newest = newest_release(folder)
    found, named_count = [], 0
    for pattern in RELEASE_FILES:
        for path in sorted(folder.glob(pattern)):
            lines = path.read_text(encoding="utf-8-sig").splitlines()
            named = [(number, match["value"]) for number, line in enumerate(lines, start=1)
                     for match in SOURCE_LINE.finditer(line)]
            named += git_source_refs(lines)
            named_count += len(named)
            found += [f"{path.relative_to(folder)}:{number}: names {release}, not {newest}"
                      for number, release in sorted(named) if release != newest]
    if named_count == 0:
        cannot_run(f"no line names a release of {REPOSITORY}")
    if is_tag_needed and not is_tagged(newest, folder):
        found.append(f"{CHANGELOG}: {newest} has no tag on origin")
    return found


if __name__ == "__main__":
    found = problems(is_tag_needed="--tagged" in sys.argv[1:])
    for problem in found:
        print(problem)
    print("release lines: " + ("each names the newest release" if not found else f"{len(found)} to fix"))
    sys.exit(1 if found else 0)
