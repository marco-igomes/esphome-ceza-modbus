"""Releases what the `## Unreleased` section of CHANGELOG.md holds.

Run in a clone with nothing to commit: `python3 script/release.py`. It needs git and the GitHub CLI `gh`, logged in
with the right to push.

On `main` it prepares the release:
  1. picks the version from the headings of `## Unreleased` (below);
  2. makes the branch `release-<version>` with one commit: the lines of `## Unreleased` under a new heading
     `## <version> (<date>)`, and the new version in each line that names a release.
On a branch `release-<version>`, where the first part ends, it publishes the release:
  3. pushes the branch, opens the pull request with a checklist in its text, and waits for its checks;
  4. stops while a box of the checklist is open. With each box ticked it asks once. On yes it tags the commit,
     merges the pull request with a merge commit, publishes the GitHub release with the version's changelog lines
     as notes, and goes back to an updated `main`.
A step that is already done is skipped: after a stop, run it again on the release branch.

It runs no test itself: CI does. The pull request of a branch that changes more than docs runs every test. The
release commit changes docs alone, so its pull request skips them (`script/what-changed.py`): its code is then
that of a commit of `main`, and the script goes on only when the tests passed on that code (`refuse_untested`).

The version: while the first number is 0, a line under `### Breaking` moves the second number, and any other line
the third. From 1.0.0 on, `### Breaking` moves the first number, `### New` the second and `### Fixed` the third.
The argument `major` moves the first number whatever the headings hold, after a question of its own.
`--dry-run` prints each command that would change something, and changes nothing.
Exit: 0 released, or stopped at a "no"; 1 a step refused or failed.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import argparse
import datetime
import importlib.util
import json
import re
import subprocess
import sys
import time
from collections.abc import Callable, Iterable
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parent
FOLDER = SCRIPTS.parent


def load_check(name: str):
    """Loads `script/<name>.py`, whose name is no module name."""
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), SCRIPTS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


CHANGELOG_CHECK = load_check("check-changelog")
RELEASE_LINES = load_check("check-release-lines")
WHAT_CHANGED = load_check("what-changed")
CHANGELOG = CHANGELOG_CHECK.CHANGELOG
UNRELEASED = CHANGELOG_CHECK.UNRELEASED
BREAKING, NEW, _ = CHANGELOG_CHECK.LEVELS
MAIN = "main"
PLAIN_RELEASE = re.compile(r"v(\d+)\.(\d+)\.(\d+)")
RELEASE_BRANCH = re.compile(rf"release-(?P<release>{PLAIN_RELEASE.pattern})")
# A heading, a list item or a table row: it never joins the line before it
NEW_NOTES_LINE = re.compile(r"\s*(#|[-*+] |\d+[.)] |\|)")
# A Markdown link to a file of the repository: no scheme, and not a place on the page itself
FILE_LINK = re.compile(r"\]\((?![a-z][a-z0-9+.-]*:|#|/)(?P<path>[^)\s]+)\)")
WORKFLOW, WORKFLOW_NAME = ".github/workflows/ci.yml", "Tests and checks"
# The job that ends the workflow: it passes only when every other job did, or was rightly skipped
CLOSING_CHECK = "Tests and checks passed"
# A job of the tests' workflow file with one name whatever the matrix: not in a run that left the tests out
TEST_JOB = "Coverage, 100% of lines and branches"
# What GitHub puts between the name of a job that calls a workflow file and the name of a job of that file
CALLED_JOB_MARK = " / "
RUNS_API = "repos/{owner}/{repo}/actions/runs"
CHECKLIST = ("Live tests run on the stove, on this commit", "Their rows are in docs/tested.md")
OPEN_BOX = re.compile(r"^\s*[-*+] \[ \]", re.MULTILINE)
TICKED_BOX = r"^\s*[-*+] \[[xX]\] "
CHECK_POLL_SECONDS = 30
# Longer than the longest job may run
CHECK_POLLS = 120
YES = ("y", "yes")


class Stop(Exception):
    """A step refused or failed; the text says why."""


class Tools:
    """Runs the commands in the clone. A dry run prints the ones that would change something."""

    def __init__(self, folder: Path = FOLDER, is_dry_run: bool = False, stream: int | None = None):
        self.folder = folder
        self.is_dry_run = is_dry_run
        # Where the output of a changing command goes; None is the terminal
        self.stream = stream

    def run(self, *command: str, text: str | None = None) -> subprocess.CompletedProcess:
        return subprocess.run(command, cwd=self.folder, capture_output=True, text=True, input=text)

    def read(self, *command: str) -> str:
        """What a command that changes nothing prints."""
        completed = self.run(*command)
        if completed.returncode != 0:
            raise Stop(f"`{' '.join(command)}` failed: {completed.stderr.strip()}")
        return completed.stdout.strip()

    def succeeds(self, *command: str) -> bool:
        return self.run(*command).returncode == 0

    def change(self, *command: str, text: str | None = None) -> None:
        """Runs a command that changes something, with its output shown as it comes."""
        if self.is_dry_run:
            print(f"would run: {' '.join(command)}")
            return
        print(f"$ {' '.join(command)}", flush=True)
        completed = subprocess.run(command, cwd=self.folder, text=True, input=text, stdout=self.stream,
                                   stderr=subprocess.STDOUT if self.stream is not None else None)
        if completed.returncode != 0:
            raise Stop(f"`{' '.join(command)}` failed")

    def write(self, relative: str, text: str) -> None:
        if self.is_dry_run:
            print(f"would write: {relative}")
            return
        (self.folder / relative).write_text(text, encoding="utf-8")


def is_yes(answer: str) -> bool:
    return answer.strip().lower() in YES


def next_version(newest: str, levels: Iterable[str], is_major: bool) -> str:
    """The version after `newest` for a release with lines under `levels`."""
    numbers = PLAIN_RELEASE.fullmatch(newest)
    if numbers is None:
        raise Stop(f"the newest release {newest} is not v<x>.<y>.<z>")
    first, second, third = (int(number) for number in numbers.groups())
    levels = set(levels)
    moves_second = BREAKING in levels if first == 0 else NEW in levels
    if is_major or (first > 0 and BREAKING in levels):
        return f"v{first + 1}.0.0"
    if moves_second:
        return f"v{first}.{second + 1}.0"
    return f"v{first}.{second}.{third + 1}"


def unreleased_lines(text: str) -> dict[str, str]:
    """The lines under each heading of `## Unreleased` that holds one. Stops when no heading does, or when the
    section breaks its form."""
    by_level, found = CHANGELOG_CHECK.read_unreleased(text)
    if found:
        raise Stop(f"{CHANGELOG}:{found[0]}")
    held = {level: "\n".join(lines).strip("\n") for level, lines in by_level.items()
            if any(line.strip() for line in lines)}
    if not held:
        raise Stop(f"`{UNRELEASED}` holds no line: nothing to release")
    return held


def released_changelog(text: str, version: str, date: str) -> str:
    """The changelog with the lines of `## Unreleased` under `## <version> (<date>)`, and `## Unreleased` left empty.
    A heading with no line is left out."""
    parts = [f"### {level}\n\n{held}\n" for level, held in unreleased_lines(text).items()]
    lines = text.splitlines(keepends=True)
    start = next(index for index, line in enumerate(lines) if line.strip() == UNRELEASED)
    end = next((index for index in range(start + 1, len(lines)) if lines[index].startswith("## ")), len(lines))
    section = f"{UNRELEASED}\n\n## {version} ({date})\n\n" + "\n".join(parts) + ("\n" if end < len(lines) else "")
    return "".join(lines[:start]) + section + "".join(lines[end:])


def release_notes(text: str, version: str) -> str:
    """The lines under the heading of `version`, up to the next release's heading, as GitHub shows a release: each
    paragraph and list item on one line, since GitHub breaks the line at each line end, and each link to a file of
    the repository as a link to that file at the release."""
    lines = text.splitlines()
    start = next(index for index, line in enumerate(lines) if line.startswith(f"## {version} "))
    end = next((index for index in range(start + 1, len(lines)) if lines[index].startswith("## ")), len(lines))
    notes: list[str] = []
    is_in_code = False
    for line in lines[start + 1:end]:
        is_fence = line.lstrip().startswith("```")
        starts_a_line = (is_in_code or is_fence or not line.strip() or not notes or not notes[-1].strip()
                         or notes[-1].lstrip().startswith(("#", "```")) or NEW_NOTES_LINE.match(line) is not None)
        if starts_a_line:
            notes.append(line)
        else:
            notes[-1] += " " + line.strip()
        is_in_code = is_in_code != is_fence
    files = f"https://github.com/{RELEASE_LINES.REPOSITORY}/blob/{version}/"
    return FILE_LINK.sub(lambda link: f"]({files}{link['path']})", "\n".join(notes).strip("\n")) + "\n"


def with_release(text: str, old: str, new: str) -> str:
    """The text of a release file with `new` in each line that names the release `old`."""
    return RELEASE_LINES.with_values(text, lambda value: new if value == old else value)


def refuse_uncommitted(tools: Tools) -> None:
    if tools.read("git", "status", "--porcelain"):
        raise Stop("the clone has changes that are not committed")


def fetch(tools: Tools) -> None:
    tools.read("git", "fetch", "--tags", "origin")


def refuse_main_ahead(tools: Tools) -> None:
    """Stops when `origin/main` holds a commit the release does not: the merge would then add code no check ran."""
    fetch(tools)
    if not tools.succeeds("git", "merge-base", "--is-ancestor", f"origin/{MAIN}", "HEAD"):
        raise Stop(f"origin/{MAIN} has commits this branch does not hold: merge it in, then run this again")


def commit_of(tools: Tools, ref: str) -> str | None:
    completed = tools.run("git", "rev-parse", "--quiet", "--verify", f"{ref}^{{commit}}")
    return completed.stdout.strip() if completed.returncode == 0 else None


def main_commit_under(tools: Tools, head: str) -> str:
    """The commit the branch of `head` left `main` at: the newest one of origin/main's own line that `head` holds."""
    for commit in tools.read("git", "rev-list", "--first-parent", f"origin/{MAIN}").split():
        if tools.succeeds("git", "merge-base", "--is-ancestor", commit, head):
            return commit
    raise Stop(f"this branch holds no commit of origin/{MAIN}")


def listed(tools: Tools, endpoint: str, fields: str, where: str) -> list[dict]:
    """The objects GitHub lists at `endpoint`, each cut down to `fields`, a jq expression."""
    listing = tools.run("gh", "api", "--paginate", endpoint, "--jq", fields)
    if listing.returncode != 0:
        raise Stop(f"cannot read the runs of {where}: {listing.stderr.strip()}")
    return [json.loads(line) for line in listing.stdout.splitlines() if line.strip()]


def workflow_runs(tools: Tools, commit: str, where: str) -> list[dict]:
    """The runs of the workflow on `commit`, the newest first. A run that has ended holds, in `jobs`, the result
    of each of its jobs by name; a job of a called workflow file by its own name, without that of the job that
    calls the file."""
    runs = listed(tools, f"{RUNS_API}?head_sha={commit}&per_page=100",
                  ".workflow_runs[] | {id, path, status, run_started_at, html_url}", where)
    runs = sorted((run for run in runs if run["path"] == WORKFLOW), key=lambda run: run["run_started_at"] or "",
                  reverse=True)
    for run in runs:
        if run["status"] == "completed":
            jobs = listed(tools, f"{RUNS_API}/{run['id']}/jobs?per_page=100", ".jobs[] | {name, conclusion}", where)
            run["jobs"] = {job["name"].rsplit(CALLED_JOB_MARK, 1)[-1]: job["conclusion"] for job in jobs}
    return runs


def refuse_untested(tools: Tools, head: str) -> None:
    """Stops unless CI ran the tests on the code of `head`. A branch that changes more than docs has them run in
    its own pull request. One that changes docs alone has them skipped there, and its code is that of the commit
    it left `main` at. So this goes back from `head`, then from that commit along main's own line, to the newest
    commit with a run of the workflow that ran the tests. That run must have passed, and each commit it went by
    must change docs alone."""
    under = main_commit_under(tools, head)
    if WHAT_CHANGED.code_files(under, head, tools.folder) != []:
        return
    why = "the release commit changes docs alone, so its tests are those CI ran on the code under it"
    by_hand = (f"start the workflow `{WORKFLOW_NAME}` by hand on the release branch, which runs every test, then "
               "run this again")
    for commit in [head, *tools.read("git", "rev-list", "--first-parent", under).split()]:
        where = f"the release commit {commit[:7]}" if commit == head else f"{MAIN}'s commit {commit[:7]}"
        runs = workflow_runs(tools, commit, where)
        # A run that left the tests out, such as the weekly one, says nothing about them
        tested = [run for run in runs
                  if run["status"] == "completed" and (run["jobs"].get(TEST_JOB) or "skipped") != "skipped"]
        if tested and tested[0]["jobs"].get(TEST_JOB) == tested[0]["jobs"].get(CLOSING_CHECK) == "success":
            return
        if any(run["status"] != "completed" for run in runs):
            raise Stop(f"{why}: a run of `{WORKFLOW_NAME}` has not ended on {where}. Run this again when it has")
        if tested:
            raise Stop(f"{why}: they did not pass on {where}, see {tested[0]['html_url']}. Run its failed jobs "
                       f"again there, or {by_hand}")
        if commit != head and WHAT_CHANGED.code_files(f"{commit}^", commit, tools.folder) != []:
            raise Stop(f"{why}: none ran on {where}, which changes more than docs. To run them, {by_hand}")
    raise Stop(f"{why}: no commit has a run of `{WORKFLOW_NAME}` that ran them. To run them, {by_hand}")


def refuse_open_checklist(tools: Tools, branch: str) -> None:
    """Stops while the text of the pull request has an open box, or lacks a ticked line of the checklist."""
    view = tools.run("gh", "pr", "view", branch, "--json", "body,url")
    if view.returncode != 0:
        raise Stop(f"cannot read the text of the pull request: {view.stderr.strip()}")
    shown = json.loads(view.stdout)
    text = shown["body"] or ""
    not_ticked = [item for item in CHECKLIST
                  if re.search(TICKED_BOX + re.escape(item), text, re.MULTILINE) is None]
    if OPEN_BOX.search(text) is None and not not_ticked:
        return
    lines = "".join(f"\n  - [ ] {item}" for item in not_ticked)
    raise Stop(f"the checklist of the pull request is not done, {shown['url']}: tick each box, then run this again"
               + (f". Not ticked, or not in its text:{lines}" if not_ticked else ""))


def prepare(tools: Tools, is_major: bool, ask: Callable[[str], str], today: str) -> str | None:
    """Makes the release branch with its one commit. Returns the version, or None after a "no"."""
    refuse_uncommitted(tools)
    refuse_main_ahead(tools)
    if commit_of(tools, "HEAD") != commit_of(tools, f"origin/{MAIN}"):
        raise Stop(f"{MAIN} holds commits that origin/{MAIN} does not: they need a pull request first")
    text = (tools.folder / CHANGELOG).read_text(encoding="utf-8")
    levels = list(unreleased_lines(text))
    newest = RELEASE_LINES.newest_release(tools.folder)
    not_newest = RELEASE_LINES.problems(tools.folder)
    if not_newest:
        raise Stop(f"a line names another release than {newest}: {not_newest[0]}")
    version = next_version(newest, levels, is_major)
    branch = f"release-{version}"
    if commit_of(tools, f"refs/tags/{version}") is not None:
        raise Stop(f"the tag {version} exists")
    if commit_of(tools, f"refs/heads/{branch}") or commit_of(tools, f"refs/remotes/origin/{branch}"):
        raise Stop(f"the branch {branch} exists: switch to it and run this again")
    print(f"{newest} -> {version} ({', '.join(levels)})")
    if is_major and not is_yes(ask(f"{version} moves the first number. Release it as {version}? [y/N] ")):
        return None
    tools.change("git", "switch", "--create", branch)
    tools.write(CHANGELOG, released_changelog(text, version, today))
    changed = [CHANGELOG]
    for pattern in RELEASE_LINES.RELEASE_FILES:
        for path in sorted(tools.folder.glob(pattern)):
            old_text = path.read_text(encoding="utf-8")
            new_text = with_release(old_text, newest, version)
            if new_text != old_text:
                relative = path.relative_to(tools.folder).as_posix()
                tools.write(relative, new_text)
                changed.append(relative)
    tools.change("git", "add", "--", *changed)
    try:
        tools.change("git", "commit", "--message", f"Release {version}")
    except Stop as stop:
        raise Stop(f"{stop}. The branch {branch} holds the changes, staged: fix what stopped the commit, run "
                   f"`git commit --message \"Release {version}\"`, then run this again") from None
    return version


def wait_for_checks(tools: Tools, branch: str, head: str, sleep: Callable[[float], None]) -> None:
    """Waits until the pull request shows `head`, its closing check passed and no check is still running. Stops at
    the first check that failed."""
    for _ in range(CHECK_POLLS):
        # gh lists the checks of the commit the pull request shows: after a push that can still be the one before
        shown = tools.run("gh", "pr", "view", branch, "--json", "headRefOid")
        is_head_shown = shown.returncode == 0 and json.loads(shown.stdout)["headRefOid"] == head
        listing = tools.run("gh", "pr", "checks", branch, "--json", "name,bucket").stdout.strip()
        # Just after the pull request opens, gh has no check to list and prints no JSON
        checks = json.loads(listing) if is_head_shown and listing.startswith("[") else []
        failed = sorted({check["name"] for check in checks if check["bucket"] in ("fail", "cancel")})
        if failed:
            raise Stop(f"a check of the pull request failed: {', '.join(failed)}")
        # The name can be listed twice, once for each event that started the workflow
        closing = [check["bucket"] for check in checks if check["name"] == CLOSING_CHECK]
        is_running = any(check["bucket"] == "pending" for check in checks)
        if not is_running and closing and set(closing) == {"pass"}:
            return
        passed = sum(1 for check in checks if check["bucket"] == "pass")
        print(f"waiting for the checks: {passed} of {len(checks)} passed", flush=True)
        sleep(CHECK_POLL_SECONDS)
    raise Stop("the checks did not end in time: run this again")


def publish(tools: Tools, version: str, ask: Callable[[str], str], sleep: Callable[[float], None]) -> None:
    """Takes the release branch to a tagged, merged and published release, skipping each step already done."""
    branch = f"release-{version}"
    refuse_uncommitted(tools)
    text = (tools.folder / CHANGELOG).read_text(encoding="utf-8")
    newest = RELEASE_LINES.newest_release(tools.folder)
    if newest != version:
        raise Stop(f"the newest release of {CHANGELOG} is {newest}, not {version}")
    if re.search(rf"^## {re.escape(version)} \(\d{{4}}-\d{{2}}-\d{{2}}\)\s*$", text, re.MULTILINE) is None:
        raise Stop(f"put the date in the heading: `## {version} (<yyyy-mm-dd>)`")
    fetch(tools)
    head = commit_of(tools, "HEAD")
    tagged = commit_of(tools, f"refs/tags/{version}")
    if tagged not in (None, head):
        raise Stop(f"the tag {version} is on another commit")
    is_tag_on_origin = tools.succeeds("git", "ls-remote", "--exit-code", "--tags", "origin", f"refs/tags/{version}")
    pull_request = tools.run("gh", "pr", "view", branch, "--json", "state")
    state = json.loads(pull_request.stdout)["state"] if pull_request.returncode == 0 else None
    if state == "CLOSED":
        raise Stop(f"the pull request of {branch} was closed without a merge")
    is_merged = state == "MERGED"
    if is_merged:
        if not tools.succeeds("git", "merge-base", "--is-ancestor", head, f"origin/{MAIN}"):
            raise Stop(f"the pull request is merged, but origin/{MAIN} does not hold this branch's commit: it was "
                       "not merged with a merge commit, so there is no commit to tag")
        if not is_tag_on_origin:
            # Merged on GitHub's page before this script tagged
            refuse_untested(tools, head)
            refuse_open_checklist(tools, branch)
            if not tools.is_dry_run and not is_yes(
                    ask(f"The pull request is merged. Tag {version} and publish the release? [y/N] ")):
                print(f"stopped: {MAIN} names {version}, which has no tag. Run this again to go on.")
                return
    else:
        refuse_main_ahead(tools)
        if commit_of(tools, f"refs/remotes/origin/{branch}") != head:
            tools.change("git", "push", "--set-upstream", "origin", branch)
        if state is None:
            # Only a new pull request gets this text: one that is open keeps the text and the ticks it has
            tools.change("gh", "pr", "create", "--base", MAIN, "--head", branch, "--title", f"Release {version}",
                         "--body", f"Release {version}\n\n" + "".join(f"- [ ] {item}\n" for item in CHECKLIST))
        if tools.is_dry_run:
            if not is_tag_on_origin:
                refuse_untested(tools, head)
            print(f"would wait for the check {CLOSING_CHECK}, stop while a box of the checklist is open, then ask "
                  "before the tag")
        else:
            if state is None:
                print("Tick each box of the checklist in the pull request while its checks run.", flush=True)
            wait_for_checks(tools, branch, head, sleep)
            if not is_tag_on_origin:
                # After the checks, so no run of the workflow is left running on this commit
                refuse_untested(tools, head)
                refuse_open_checklist(tools, branch)
            if not is_yes(ask(f"Tag {version}, merge and publish the release? [y/N] ")):
                print("stopped: the pull request stays open. Run this again to go on.")
                return
            refuse_main_ahead(tools)
    if tagged is None:
        tools.change("git", "tag", version, head)
    if not is_tag_on_origin:
        tools.change("git", "push", "origin", f"refs/tags/{version}")
    if not is_merged:
        tools.change("gh", "pr", "merge", branch, "--merge", "--match-head-commit", head)
    if not tools.succeeds("gh", "release", "view", version):
        tools.change("gh", "release", "create", version, "--verify-tag", "--title", version, "--notes-file", "-",
                     text=release_notes(text, version))
    if not tools.is_dry_run:
        print(f"released {version}")
    try:
        tools.change("git", "switch", MAIN)
        tools.change("git", "pull", "--ff-only", "origin", MAIN)
        if tools.succeeds("git", "ls-remote", "--exit-code", "--heads", "origin", branch):
            tools.change("git", "push", "origin", "--delete", branch)
        tools.change("git", "branch", "--delete", branch)
    except Stop as stop:
        raise Stop(f"{version} is released. Only the tidy-up of the release branch is left: {stop}") from None


def main(arguments: list[str], tools: Tools | None = None, ask: Callable[[str], str] = input,
         today: str | None = None, sleep: Callable[[float], None] = time.sleep) -> int:
    parser = argparse.ArgumentParser(description="Releases what `## Unreleased` of CHANGELOG.md holds.")
    parser.add_argument("level", nargs="?", choices=["major"], help="move the first number")
    parser.add_argument("--dry-run", action="store_true", help="print what would change, and change nothing")
    options = parser.parse_args(arguments)
    tools = tools or Tools(is_dry_run=options.dry_run)
    try:
        branch = tools.read("git", "branch", "--show-current")
        on_release_branch = RELEASE_BRANCH.fullmatch(branch)
        if branch == MAIN:
            version = prepare(tools, options.level is not None, ask, today or datetime.date.today().isoformat())
            if version is None:
                return 0
            if tools.is_dry_run:
                print(f"then, on release-{version}: the push, the pull request, its checklist and checks, one "
                      "question, the tag, the merge and the GitHub release")
                return 0
        elif on_release_branch is not None and options.level is None:
            version = on_release_branch["release"]
        elif on_release_branch is not None:
            raise Stop(f"`{options.level}` is for the first run, on {MAIN}")
        else:
            raise Stop(f"on the branch `{branch}`: run this on {MAIN}, or on a release-<version> branch")
        publish(tools, version, ask, sleep)
    except Stop as stop:
        print(f"stopped: {stop}", file=sys.stderr)
        return 1
    except FileNotFoundError as missing:
        print(f"stopped: `{missing.filename}` is not installed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
