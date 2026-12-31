"""Tests of script/release.py: the version it picks, what it writes, and each step of a release in a planted clone
with its own origin. Git runs for real; `gh` is stood in for.

Run with `python3 release-tests.py`; `make checks` runs it after the checks' tests.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import contextlib
import importlib.util
import io
import json
import re
import subprocess
import sys
import unittest
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]


def load_file(path: Path):
    spec = importlib.util.spec_from_file_location(path.stem.replace("-", "_"), path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


CHECKS_TESTS = load_file(Path(__file__).resolve().parent / "checks-tests.py")
RELEASE = load_file(REPOSITORY / "script" / "release.py")
files_folder, git = CHECKS_TESTS.files_folder, CHECKS_TESTS.git

SOURCE_LINE = "  - source: github://marco-igomes/esphome-ceza-modbus@{}\n"
GIT_SOURCE = "  - source:\n      type: git\n      url: https://github.com/{}\n      ref: {}\n"
OLDER = "## v0.3.1 (2026-01-01)\n\n- An older line.\n"
UNRELEASED = ("## Unreleased\n\n### New\n\n- A new entity.\n\n### Breaking\n\n### Fixed\n\n- A fault.\n"
              "  Its second line.\n\n")
CHANGELOG = "# Changelog\n\n" + UNRELEASED + OLDER
RELEASED = ("# Changelog\n\n## Unreleased\n\n## v0.3.2 (2026-02-03)\n\n### New\n\n- A new entity.\n\n### Fixed\n\n"
            "- A fault.\n  Its second line.\n\n" + OLDER)
NOTES = "### New\n\n- A new entity.\n\n### Fixed\n\n- A fault. Its second line.\n"
FILES = "https://github.com/marco-igomes/esphome-ceza-modbus/blob/v0.3.2/"
TODAY = "2026-02-03"
PASSED = [{"name": RELEASE.CLOSING_CHECK, "bucket": "pass"}]
PENDING = [{"name": RELEASE.CLOSING_CHECK, "bucket": "pending"}, {"name": "Lint", "bucket": "pass"}]
PULL_REQUEST_URL = "https://github.com/marco-igomes/esphome-ceza-modbus/pull/1"
BODY = ("Release v0.3.2\n\n- [ ] Live tests run on the stove, on this commit\n"
        "- [ ] Their rows are in docs/tested.md\n")
RUN_URL = "https://github.com/marco-igomes/esphome-ceza-modbus/actions/runs/"
SKIPPED = "skipped"


def workflow_run(tests: str = "success", closing: str | None = "success", started_at: str = "2026-02-03T10:00:00Z",
                 path: str = RELEASE.WORKFLOW) -> dict:
    """A run of the workflow as the stand-in keeps it: the result of its test jobs and of its closing job. With
    no closing result, one that still runs. Its jobs have the names GitHub lists: a job of a called workflow file
    after the name of the job that calls the file, and only that calling job when the tests were skipped."""
    test_jobs = ({"Tests and builds": SKIPPED} if tests == SKIPPED
                 else {f"Tests and builds / {RELEASE.TEST_JOB}": tests})
    return {"path": path, "status": "completed" if closing else "in_progress", "run_started_at": started_at,
            "jobs": {"Lint and file checks / Private data check": "success", **test_jobs,
                     RELEASE.CLOSING_CHECK: closing}}


def planted_files(changelog: str = CHANGELOG, release: str = "v0.3.1") -> dict[str, str]:
    return {"CHANGELOG.md": changelog, "README.md": SOURCE_LINE.format(release),
            "docs/setup.md": GIT_SOURCE.format("marco-igomes/esphome-ceza-modbus", release)
            + GIT_SOURCE.format("someone/other", release),
            "examples/device.yaml": SOURCE_LINE.format(release)}


def git_text(folder: Path, *command: str) -> str:
    """What a git command prints in `folder`."""
    return subprocess.run(["git", "-C", str(folder), *command], capture_output=True, text=True).stdout.strip()


class StandInTools(RELEASE.Tools):
    """Runs git for real, and stands in for `gh`: it keeps the pull request, its text and checks, the runs of the
    workflow on each commit, and the release."""

    def __init__(self, folder: Path, is_dry_run: bool = False):
        super().__init__(folder, is_dry_run, stream=subprocess.DEVNULL)
        self.changes: list[str] = []
        self.pull_request_state: str | None = None
        # The text the pull request was opened with, and whether its boxes still show open
        self.body: str | None = None
        self.is_checklist_open = False
        # How many times `gh pr view` still shows the commit before the push
        self.views_of_the_commit_before = 0
        # What `gh pr checks` lists at each call; the last one stays
        self.check_listings: list[list[dict]] = [PASSED]
        # The runs of the workflow on a commit. A commit that is not listed has the one run CI gives it: with the
        # tests skipped when it changes docs alone, else with every job passed
        self.runs: dict[str, list[dict]] = {}
        # Whether `gh api` fails; the commits whose runs it was asked for; the jobs of each run it listed, by id
        self.is_api_failing = False
        self.commits_read: list[str] = []
        self.jobs: dict[int, dict] = {}
        self.notes: str | None = None

    def listed(self, endpoint: str) -> str:
        """What `gh api` lists at `endpoint`: the runs on a commit, or the jobs of a run."""
        of_commit = re.search(r"\?head_sha=(\w+)", endpoint)
        if of_commit is None:
            jobs = self.jobs[int(re.search(r"/runs/(\d+)/jobs", endpoint)[1])]
            return "".join(json.dumps({"name": name, "conclusion": conclusion}) + "\n"
                           for name, conclusion in jobs.items())
        commit = of_commit[1]
        self.commits_read.append(commit)
        runs = self.runs.get(commit)
        if runs is None:
            is_docs_alone = RELEASE.WHAT_CHANGED.code_files(f"{commit}^", commit, self.folder) == []
            runs = [workflow_run(tests=SKIPPED if is_docs_alone else "success")]
        lines = []
        for run in runs:
            number = len(self.jobs) + 1
            self.jobs[number] = run["jobs"]
            lines.append({"id": number, "html_url": f"{RUN_URL}{number}", "path": run["path"],
                          "status": run["status"], "run_started_at": run["run_started_at"]})
        return "".join(json.dumps(line) + "\n" for line in lines)

    def run(self, *command: str, text: str | None = None) -> subprocess.CompletedProcess:
        if command[0] != "gh":
            return super().run(*command, text=text)
        answer = None
        if command[1:3] == ("pr", "view") and self.pull_request_state is not None:
            fields = command[command.index("--json") + 1].split(",")
            head = git_text(self.folder, "rev-parse", f"refs/remotes/origin/{command[3]}")
            if "headRefOid" in fields and self.views_of_the_commit_before > 0:
                self.views_of_the_commit_before -= 1
                head = "0" * 40
            body = self.body or ""
            if not self.is_checklist_open:
                body = body.replace("- [ ]", "- [x]")
            answer = json.dumps({"state": self.pull_request_state, "headRefOid": head, "body": body,
                                 "url": PULL_REQUEST_URL})
        elif command[1:3] == ("pr", "checks"):
            listing = self.check_listings.pop(0) if len(self.check_listings) > 1 else self.check_listings[0]
            answer = json.dumps(listing) if listing else ""
        elif command[1] == "api" and not self.is_api_failing:
            answer = self.listed(command[command.index("--paginate") + 1])
        elif command[1:3] == ("release", "view") and self.notes is not None:
            answer = "{}"
        return subprocess.CompletedProcess(command, 0 if answer is not None else 1, answer or "",
                                           "" if answer is not None else "gh: not found")

    def change(self, *command: str, text: str | None = None) -> None:
        if command[0] != "gh" or self.is_dry_run:
            super().change(*command, text=text)
            return
        self.changes.append(" ".join(command[:3]))
        if command[1:3] == ("pr", "create"):
            self.pull_request_state = "OPEN"
            self.body = command[command.index("--body") + 1]
        elif command[1:3] == ("pr", "merge"):
            head = command[command.index("--match-head-commit") + 1]
            git(self.folder, "push", "origin", f"{head}:refs/heads/{RELEASE.MAIN}")
            self.pull_request_state = "MERGED"
        elif command[1:3] == ("release", "create"):
            self.notes = text


class ReleaseTest(CHECKS_TESTS.CheckTest):
    def git_variables(self) -> dict[str, str]:
        identity = {f"GIT_{who}_{what}": "planted" for who in ("AUTHOR", "COMMITTER") for what in ("NAME", "EMAIL")}
        return {**super().git_variables(), **identity}

    def setUp(self):
        super().setUp()
        self.clone = self.planted_clone("clone")
        self.tools = StandInTools(self.clone)
        self.questions: list[str] = []
        self.sleeps: list[float] = []

    def planted_clone(self, name: str) -> Path:
        """A clone on `main` with the planted files in one commit, tagged v0.3.1 and pushed to an origin of its own."""
        origin = self.folder(f"{name}-origin")
        git(origin, "init", "--quiet", "--bare", f"--initial-branch={RELEASE.MAIN}")
        clone = files_folder(self.folder(name), planted_files())
        git(clone, "init", "--quiet", f"--initial-branch={RELEASE.MAIN}")
        self.commit(clone, "First")
        git(clone, "tag", "v0.3.1")
        git(clone, "remote", "add", "origin", str(origin))
        git(clone, "push", "--quiet", "origin", RELEASE.MAIN, "v0.3.1")
        git(clone, "fetch", "--quiet", "origin")
        return clone

    def commit(self, clone: Path, message: str) -> None:
        git(clone, "add", "--all")
        git(clone, "commit", "--quiet", "--message", message)

    def text(self, *command: str, folder: Path | None = None) -> str:
        """What a git command prints in the clone, or in `folder`."""
        return git_text(folder or self.clone, *command)

    def release(self, *arguments: str, answer: str = "y") -> tuple[int, str]:
        """Runs the script in the clone, answering each question with `answer`. Returns the exit code and what it
        printed, stderr too."""
        def ask(question: str) -> str:
            self.questions.append(question)
            return answer

        printed = io.StringIO()
        with contextlib.redirect_stdout(printed), contextlib.redirect_stderr(printed):
            code = RELEASE.main(list(arguments), tools=self.tools, ask=ask, today=TODAY, sleep=self.sleeps.append)
        return code, printed.getvalue()

    def prepared(self) -> str:
        """Leaves the clone on its release branch with the release commit. Returns that commit."""
        with contextlib.redirect_stdout(io.StringIO()):
            RELEASE.prepare(self.tools, False, input, TODAY)
        return self.text("rev-parse", "HEAD")


class VersionTest(unittest.TestCase):
    def test_picks_the_version_from_the_headings(self):
        cases = [("v0.2.1", ["Fixed"], False, "v0.2.2"), ("v0.2.1", ["New"], False, "v0.2.2"),
                 ("v0.2.1", ["New", "Breaking", "Fixed"], False, "v0.3.0"), ("v0.2.1", ["Fixed"], True, "v1.0.0"),
                 ("v1.2.3", ["Fixed"], False, "v1.2.4"), ("v1.2.3", ["Fixed", "New"], False, "v1.3.0"),
                 ("v1.2.3", ["Breaking", "New"], False, "v2.0.0"), ("v1.2.3", ["Fixed"], True, "v2.0.0")]
        for newest, levels, is_major, expected in cases:
            with self.subTest(newest=newest, levels=levels, is_major=is_major):
                self.assertEqual(RELEASE.next_version(newest, levels, is_major), expected)

    def test_refuses_a_newest_release_with_more_than_three_numbers(self):
        with self.assertRaisesRegex(RELEASE.Stop, "is not v<x>.<y>.<z>"):
            RELEASE.next_version("v1.2.0-rc1", ["Fixed"], False)


class WrittenTextTest(unittest.TestCase):
    def test_moves_the_lines_under_the_new_heading_and_leaves_out_an_empty_one(self):
        self.assertEqual(RELEASE.released_changelog(CHANGELOG, "v0.3.2", TODAY), RELEASED)

    def test_writes_a_changelog_whose_only_section_is_unreleased(self):
        self.assertEqual(RELEASE.released_changelog("## Unreleased\n\n### Fixed\n- A fault.\n", "v0.0.1", TODAY),
                         f"## Unreleased\n\n## v0.0.1 ({TODAY})\n\n### Fixed\n\n- A fault.\n")

    def test_refuses_a_section_with_nothing_to_release(self):
        texts = {"no_section": "# Changelog\n\n" + OLDER, "no_line": "## Unreleased\n\n### Fixed\n\n" + OLDER}
        for name, text in texts.items():
            with self.subTest(name), self.assertRaisesRegex(RELEASE.Stop, "nothing to release"):
                RELEASE.released_changelog(text, "v0.3.2", TODAY)

    def test_refuses_a_line_outside_the_headings(self):
        with self.assertRaisesRegex(RELEASE.Stop, "CHANGELOG.md:3: a line that is not under"):
            RELEASE.released_changelog("## Unreleased\n\n- A fault.\n", "v0.3.2", TODAY)

    def test_reads_the_notes_of_one_release(self):
        self.assertEqual(RELEASE.release_notes(RELEASED, "v0.3.2"), NOTES)
        self.assertEqual(RELEASE.release_notes(RELEASED, "v0.3.1"), "- An older line.\n")

    def test_writes_the_notes_as_github_shows_a_release(self):
        changelog = ("## v0.3.2 (2026-02-03)\n\nA paragraph\nof two lines.\n\n### New\n- One, see\n"
                     "  [Options](docs/options.md#the-hub) and\n  [the site](https://example.com/a).\n"
                     "  - A nested item\n    of two lines.\n- Two, see [above](#new).\n\n```yaml\nkey:\n  value\n```\n"
                     "After the code.\n\n| A | B |\n| --- | --- |\n| 1 | 2 |\n\n1. First\n   step.\n2. Second.\n\n"
                     + OLDER)
        self.assertEqual(RELEASE.release_notes(changelog, "v0.3.2"),
                         "A paragraph of two lines.\n\n### New\n"
                         f"- One, see [Options]({FILES}docs/options.md#the-hub) and "
                         "[the site](https://example.com/a).\n"
                         "  - A nested item of two lines.\n- Two, see [above](#new).\n\n```yaml\nkey:\n  value\n```\n"
                         "After the code.\n\n| A | B |\n| --- | --- |\n| 1 | 2 |\n\n1. First step.\n2. Second.\n")

    def test_names_the_new_release_only_where_the_old_one_was_named(self):
        files = planted_files()
        self.assertEqual(RELEASE.with_release(files["README.md"], "v0.3.1", "v0.3.2"), SOURCE_LINE.format("v0.3.2"))
        self.assertEqual(RELEASE.with_release(files["docs/setup.md"], "v0.3.1", "v0.3.2"),
                         GIT_SOURCE.format("marco-igomes/esphome-ceza-modbus", "v0.3.2")
                         + GIT_SOURCE.format("someone/other", "v0.3.1"))
        two_releases = SOURCE_LINE.format("v0.3.1") + SOURCE_LINE.format("v0.1.0")
        self.assertEqual(RELEASE.with_release(two_releases, "v0.3.1", "v0.3.2"),
                         SOURCE_LINE.format("v0.3.2") + SOURCE_LINE.format("v0.1.0"))


class PrepareTest(ReleaseTest):
    def test_makes_the_release_branch_with_one_commit(self):
        main_commit = self.text("rev-parse", "HEAD")
        self.prepared()
        self.assertEqual(self.text("branch", "--show-current"), "release-v0.3.2")
        self.assertEqual(self.text("rev-parse", "HEAD~1"), main_commit)
        self.assertEqual(self.text("log", "-1", "--format=%s"), "Release v0.3.2")
        self.assertEqual(self.text("status", "--porcelain"), "")
        self.assertEqual((self.clone / "CHANGELOG.md").read_text(encoding="utf-8"), RELEASED)
        self.assertEqual(sorted(self.text("diff", "--name-only", "HEAD~1").splitlines()),
                         ["CHANGELOG.md", "README.md", "docs/setup.md", "examples/device.yaml"])
        self.assertEqual(RELEASE.RELEASE_LINES.problems(self.clone), [])
        self.assertEqual(self.text("ls-remote", "--heads", "origin", "release-v0.3.2"), "")

    def test_refuses_each_state_it_cannot_start_from(self):
        def another_release_named(clone: Path) -> None:
            files_folder(clone, {"examples/device.yaml": SOURCE_LINE.format("v0.1.0")})
            self.commit(clone, "Another release")
            git(clone, "push", "--quiet", "origin", RELEASE.MAIN)

        def uncommitted(clone: Path) -> None:
            files_folder(clone, {"README.md": "changed\n"})

        def commit_not_on_origin(clone: Path) -> None:
            files_folder(clone, {"other.md": "x\n"})
            self.commit(clone, "Not pushed")

        def origin_ahead(clone: Path) -> None:
            commit_not_on_origin(clone)
            git(clone, "push", "--quiet", "origin", RELEASE.MAIN)
            git(clone, "reset", "--quiet", "--hard", "HEAD~1")

        def nothing_unreleased(clone: Path) -> None:
            files_folder(clone, {"CHANGELOG.md": "# Changelog\n\n## Unreleased\n\n" + OLDER})
            self.commit(clone, "Empty section")
            git(clone, "push", "--quiet", "origin", RELEASE.MAIN)

        cases = {"uncommitted": (uncommitted, "changes that are not committed"),
                 "commit_not_on_origin": (commit_not_on_origin, "they need a pull request first"),
                 "origin_ahead": (origin_ahead, "has commits this branch does not hold"),
                 "nothing_unreleased": (nothing_unreleased, "nothing to release"),
                 "another_release_named": (another_release_named,
                                           "a line names another release than v0.3.1: examples/device.yaml:1"),
                 "tag_exists": (lambda clone: git(clone, "tag", "v0.3.2"), "the tag v0.3.2 exists"),
                 "branch_exists": (lambda clone: git(clone, "branch", "release-v0.3.2"),
                                   "the branch release-v0.3.2 exists")}
        for name, (change, reason) in cases.items():
            with self.subTest(name):
                self.tools = StandInTools(self.planted_clone(name))
                change(self.tools.folder)
                code, printed = self.release()
                self.assertEqual(code, 1)
                self.assertRegex(printed, f"^stopped: .*{re.escape(reason)}")
                self.assertEqual(self.text("branch", "--show-current", folder=self.tools.folder), RELEASE.MAIN)
                self.assertEqual(self.tools.changes, [])

    def test_says_how_to_go_on_when_the_commit_fails(self):
        hook = self.clone / ".git" / "hooks" / "pre-commit"
        hook.parent.mkdir(exist_ok=True)
        hook.write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
        hook.chmod(0o755)
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn("The branch release-v0.3.2 holds the changes, staged", printed)
        self.assertIn('run `git commit --message "Release v0.3.2"`, then run this again', printed)
        self.assertEqual(self.tools.changes, [])
        git(self.clone, "commit", "--quiet", "--no-verify", "--message", "Release v0.3.2")
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertIn("released v0.3.2", printed)

    def test_major_asks_first_and_a_no_changes_nothing(self):
        code, _ = self.release("major", answer="n")
        self.assertEqual(code, 0)
        self.assertEqual(self.questions, ["v1.0.0 moves the first number. Release it as v1.0.0? [y/N] "])
        self.assertEqual(self.text("branch", "--list"), f"* {RELEASE.MAIN}")
        self.assertEqual(self.text("status", "--porcelain"), "")

    def test_a_dry_run_changes_nothing(self):
        self.tools = StandInTools(self.clone, is_dry_run=True)
        code, printed = self.release()
        self.assertEqual(code, 0)
        self.assertIn("v0.3.1 -> v0.3.2 (New, Fixed)", printed)
        self.assertIn("would run: git switch --create release-v0.3.2", printed)
        self.assertIn("would write: CHANGELOG.md", printed)
        self.assertEqual(self.text("branch", "--list"), f"* {RELEASE.MAIN}")
        self.assertEqual(self.text("status", "--porcelain"), "")
        self.assertEqual(self.questions, [])


class PublishTest(ReleaseTest):
    def origin_commit(self, ref: str) -> str:
        return self.text("ls-remote", "origin", ref).split("\t")[0]

    def test_releases_from_main_after_one_yes(self):
        main_commit = self.text("rev-parse", "HEAD")
        self.tools.check_listings = [[], PENDING, PASSED]
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.tools.changes, ["gh pr create", "gh pr merge", "gh release create"])
        self.assertEqual(self.tools.body, BODY)
        self.assertEqual(self.questions, ["Tag v0.3.2, merge and publish the release? [y/N] "])
        self.assertEqual(self.sleeps, [RELEASE.CHECK_POLL_SECONDS] * 2)
        self.assertIn("waiting for the checks: 1 of 2 passed", printed)
        self.assertEqual(self.tools.notes, NOTES)
        self.assertIn("released v0.3.2", printed)
        released = self.text("rev-parse", "v0.3.2")
        self.assertEqual(self.tools.commits_read, [released, main_commit])
        self.assertEqual(self.text("log", "-1", "--format=%s", released), "Release v0.3.2")
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), released)
        self.assertEqual(self.origin_commit(f"refs/heads/{RELEASE.MAIN}"), released)
        self.assertEqual(self.text("branch", "--list"), f"* {RELEASE.MAIN}")
        self.assertEqual(self.text("rev-parse", "HEAD"), released)
        self.assertEqual(self.origin_commit("refs/heads/release-v0.3.2"), "")

    def test_a_no_leaves_the_pull_request_open_and_a_second_run_goes_on(self):
        head = self.prepared()
        code, printed = self.release(answer="n")
        self.assertEqual(code, 0)
        self.assertIn("stopped: the pull request stays open", printed)
        self.assertEqual(self.tools.pull_request_state, "OPEN")
        self.assertEqual(self.text("tag", "--list", "v0.3.2"), "")
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")
        self.assertEqual(self.origin_commit("refs/heads/release-v0.3.2"), head)
        code, _ = self.release()
        self.assertEqual(code, 0)
        # The pull request that is open keeps its text: nothing opens or edits one
        self.assertEqual(self.tools.changes, ["gh pr create", "gh pr merge", "gh release create"])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), head)

    def test_stops_before_the_question_when_a_check_failed(self):
        self.prepared()
        self.tools.check_listings = [PENDING, [*PASSED, {"name": "Lint", "bucket": "fail"}]]
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn("a check of the pull request failed: Lint", printed)
        self.assertEqual(self.questions, [])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")

    def test_waits_while_a_closing_check_is_listed_twice_and_one_is_pending(self):
        self.prepared()
        self.tools.check_listings = [[*PASSED, PENDING[0]], PASSED]
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.sleeps, [RELEASE.CHECK_POLL_SECONDS])
        self.assertIn("waiting for the checks: 1 of 2 passed", printed)

    def test_waits_while_a_check_outside_the_workflow_runs(self):
        self.prepared()
        other = {"name": "CodeQL", "bucket": "pending"}
        self.tools.check_listings = [[*PASSED, other], [*PASSED, {**other, "bucket": "pass"}]]
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.sleeps, [RELEASE.CHECK_POLL_SECONDS])

    def test_waits_while_the_pull_request_shows_the_commit_before(self):
        self.prepared()
        self.tools.views_of_the_commit_before = 2
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.sleeps, [RELEASE.CHECK_POLL_SECONDS] * 2)
        self.assertIn("waiting for the checks: 0 of 0 passed", printed)

    def test_stops_while_the_checklist_has_an_open_box_and_goes_on_once_each_is_ticked(self):
        head = self.prepared()
        self.tools.is_checklist_open = True
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn(f"stopped: the checklist of the pull request is not done, {PULL_REQUEST_URL}: tick each box, "
                      "then run this again", printed)
        for item in RELEASE.CHECKLIST:
            self.assertIn(f"\n  - [ ] {item}", printed)
        self.assertEqual(self.questions, [])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")
        self.assertEqual(self.tools.pull_request_state, "OPEN")
        self.tools.is_checklist_open = False
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        # The pull request that is open keeps its text: nothing opens or edits one
        self.assertEqual(self.tools.changes, ["gh pr create", "gh pr merge", "gh release create"])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), head)

    def test_reads_the_checklist_in_the_text_of_a_pull_request_it_did_not_open(self):
        first, second = RELEASE.CHECKLIST
        # For each text: the lines of the checklist it lacks as ticked, or None when the release goes on
        cases = {"one_open": (f"- [x] {first}\n- [ ] {second}\n", [second]),
                 "no_checklist": ("Release v0.3.2\n", [first, second]),
                 "empty": ("", [first, second]),
                 "one_line_missing": (f"* [X] {first}\n", [second]),
                 "another_open_box": (f"- [x] {first}\n- [x] {second}\n- [ ] One more\n", []),
                 "ticked_with_more_words": (f"Release\n\n- [x] {first}: tests 1 to 8\n  - [X] {second}\n", None)}
        for name, (body, not_ticked) in cases.items():
            with self.subTest(name):
                clone = self.planted_clone(name)
                self.tools = StandInTools(clone)
                with contextlib.redirect_stdout(io.StringIO()):
                    RELEASE.prepare(self.tools, False, input, TODAY)
                self.tools.pull_request_state, self.tools.body, self.tools.is_checklist_open = "OPEN", body, True
                self.questions = []
                code, printed = self.release()
                self.assertEqual(self.tools.changes, [] if not_ticked is not None else ["gh pr merge",
                                                                                         "gh release create"])
                if not_ticked is None:
                    self.assertEqual(code, 0, printed)
                    continue
                self.assertEqual(code, 1)
                self.assertIn("tick each box, then run this again", printed)
                self.assertEqual(re.findall(r"^  - \[ \] (.*)$", printed, re.MULTILINE), not_ticked)
                self.assertEqual(self.questions, [])
                self.assertEqual(self.text("ls-remote", "--tags", "origin", "v0.3.2", folder=clone), "")

    def test_stops_when_the_tests_of_a_release_of_docs_alone_did_not_pass_on_main(self):
        later = "2026-02-03T11:00:00Z"
        # The stand-in numbers the runs as it lists them: the first is the one of the release commit
        see_run = "they did not pass on main's commit \\w+, see " + re.escape(RUN_URL) + "{}\\. .*by hand"
        cases = {
            "failed": ([workflow_run("failure", "failure")], see_run.format(2)),
            "cancelled": ([workflow_run("cancelled", "failure")], see_run.format(2)),
            "a_file_check_failed": ([workflow_run("success", "failure")], see_run.format(2)),
            "newest_run_of_the_tests_failed": ([workflow_run(), workflow_run("failure", "failure", later),
                                                workflow_run(SKIPPED, started_at="2026-02-03T12:00:00Z")],
                                               see_run.format(3)),
            "still_running": ([workflow_run(closing=None)], "has not ended on main's commit"),
            "no_run": ([], "none ran on main's commit"),
            "only_a_run_without_the_tests": ([workflow_run(SKIPPED)], "none ran on main's commit"),
            "only_a_run_of_another_workflow": ([workflow_run(path="dynamic/github-code-scanning/codeql")],
                                               "none ran on main's commit"),
        }
        for name, (runs, reason) in cases.items():
            with self.subTest(name):
                clone = self.planted_clone(name)
                self.tools = StandInTools(clone)
                main_commit = self.text("rev-parse", "HEAD", folder=clone)
                self.tools.runs[main_commit] = runs
                self.questions = []
                code, printed = self.release()
                self.assertEqual(code, 1)
                self.assertRegex(printed, f"stopped: the release commit changes docs alone, .*{reason}")
                self.assertIn(f"main's commit {main_commit[:7]}", printed)
                self.assertEqual(self.tools.commits_read[-1], main_commit)
                self.assertEqual(self.tools.changes, ["gh pr create"])
                self.assertEqual(self.questions, [])
                self.assertEqual(self.text("ls-remote", "--tags", "origin", "v0.3.2", folder=clone), "")

    def test_stops_when_it_cannot_read_the_runs(self):
        self.tools.is_api_failing = True
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn("stopped: cannot read the runs of the release commit", printed)
        self.assertEqual(self.questions, [])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")

    def test_takes_the_newest_run_that_ran_the_tests(self):
        main_commit = self.text("rev-parse", "HEAD")
        # Newer than the run that passed: the weekly run, with no test, and one that has not ended
        self.tools.runs[main_commit] = [workflow_run("failure", "failure", "2026-02-03T08:00:00Z"), workflow_run(),
                                        workflow_run(SKIPPED, started_at="2026-02-03T12:00:00Z"),
                                        workflow_run(closing=None, started_at="2026-02-03T13:00:00Z")]
        code, printed = self.release()
        self.assertEqual(code, 0, printed)

    def main_commit(self, files: dict[str, str]) -> str:
        """Adds a commit with `files` to `main` and to its origin. Returns the commit."""
        files_folder(self.clone, files)
        self.commit(self.clone, "On main")
        git(self.clone, "push", "--quiet", "origin", RELEASE.MAIN)
        return self.text("rev-parse", "HEAD")

    def test_goes_back_past_the_commits_of_main_that_change_docs_alone(self):
        code_commit = self.main_commit({"components/code.h": "// changed\n"})
        docs_commits = [self.main_commit({"docs/page.md": f"{text}\n"}) for text in ("one", "two")]
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        released = self.text("rev-parse", "v0.3.2")
        self.assertEqual(self.tools.commits_read, [released, *reversed(docs_commits), code_commit])

    def test_stops_at_a_commit_of_main_that_changes_code_and_has_no_run_of_the_tests(self):
        code_commit = self.main_commit({"components/code.h": "// changed\n"})
        docs_commit = self.main_commit({"docs/page.md": "one\n"})
        cases = {"no_run": ([], "none ran on"), "the_weekly_run": ([workflow_run(SKIPPED)], "none ran on"),
                 "failed": ([workflow_run("failure", "failure")], "they did not pass on")}
        for name, (runs, reason) in cases.items():
            with self.subTest(name):
                self.tools.runs[code_commit] = runs
                self.tools.commits_read = []
                code, printed = self.release()
                self.assertEqual(code, 1)
                self.assertIn(f"{reason} main's commit {code_commit[:7]}", printed)
                # It never reaches the commit under it, whose run passed
                self.assertEqual(self.tools.commits_read[1:], [docs_commit, code_commit])
                self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")

    def test_takes_a_run_started_by_hand_on_the_release_commit(self):
        main_commit = self.text("rev-parse", "HEAD")
        head = self.prepared()
        self.tools.runs = {main_commit: [workflow_run("failure", "failure")],
                           head: [workflow_run(SKIPPED), workflow_run(started_at="2026-02-03T11:00:00Z")]}
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.tools.commits_read, [head])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), head)

    def test_waits_for_a_run_on_the_release_commit_that_has_not_ended(self):
        head = self.prepared()
        self.tools.runs[head] = [workflow_run(SKIPPED), workflow_run(closing=None, started_at="2026-02-03T11:00:00Z")]
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn(f"has not ended on the release commit {head[:7]}. Run this again when it has", printed)
        self.assertEqual(self.tools.commits_read, [head])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")

    def test_leaves_the_tests_of_a_release_branch_that_changes_code_to_its_pull_request(self):
        self.prepared()
        files_folder(self.clone, {"components/code.h": "// changed\n"})
        self.commit(self.clone, "Code")
        self.tools.is_api_failing = True
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.tools.commits_read, [])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), self.text("rev-parse", "HEAD"))

    def test_reads_the_runs_of_the_commit_a_release_branch_that_merged_main_in_left_main_at(self):
        self.prepared()
        other = self.folder("other")
        git(other, "clone", "--quiet", self.text("remote", "get-url", "origin"), ".")
        files_folder(other, {"components/code.h": "// merged meanwhile\n"})
        self.commit(other, "Merged meanwhile")
        git(other, "push", "--quiet", "origin", RELEASE.MAIN)
        git(self.clone, "fetch", "--quiet", "origin")
        git(self.clone, "merge", "--quiet", "--no-edit", f"origin/{RELEASE.MAIN}")
        head = self.text("rev-parse", "HEAD")
        # The run of its pull request, whose change is docs alone
        self.tools.runs[head] = [workflow_run(SKIPPED)]
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.tools.commits_read, [head, self.text("rev-parse", "HEAD", folder=other)])

    def test_tags_after_a_merge_made_on_github_and_one_yes(self):
        main_commit = self.text("rev-parse", "HEAD")
        head = self.prepared()
        git(self.clone, "push", "--quiet", "origin", "release-v0.3.2")
        other = self.folder("other")
        git(other, "clone", "--quiet", self.text("remote", "get-url", "origin"), ".")
        git(other, "merge", "--quiet", "--no-ff", "--message", "Merge", "origin/release-v0.3.2")
        git(other, "push", "--quiet", "origin", RELEASE.MAIN)
        self.tools.pull_request_state, self.tools.body, self.tools.is_checklist_open = "MERGED", BODY, True
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn("tick each box, then run this again", printed)
        self.assertEqual(self.questions, [])
        self.assertEqual(self.tools.commits_read, [head, main_commit])
        self.tools.is_checklist_open = False
        code, printed = self.release(answer="n")
        self.assertEqual(code, 0)
        self.assertEqual(self.questions, ["The pull request is merged. Tag v0.3.2 and publish the release? [y/N] "])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.tools.changes, ["gh release create"])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), head)
        self.assertEqual(self.text("branch", "--list"), f"* {RELEASE.MAIN}")

    def test_does_not_tag_after_a_merge_that_left_the_commit_out(self):
        self.prepared()
        git(self.clone, "push", "--quiet", "origin", "release-v0.3.2")
        self.tools.pull_request_state = "MERGED"
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn("it was not merged with a merge commit, so there is no commit to tag", printed)
        self.assertEqual(self.questions, [])
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")

    def test_says_the_release_is_out_when_only_the_tidy_up_fails(self):
        head = self.prepared()
        # A commit only the clone's main holds: the pull at the end cannot fast-forward
        git(self.clone, "switch", "--quiet", RELEASE.MAIN)
        files_folder(self.clone, {"other.md": "x\n"})
        self.commit(self.clone, "Not pushed")
        git(self.clone, "switch", "--quiet", "release-v0.3.2")
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn("released v0.3.2", printed)
        self.assertIn("stopped: v0.3.2 is released. Only the tidy-up of the release branch is left: "
                      f"`git pull --ff-only origin {RELEASE.MAIN}` failed", printed)
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), head)
        self.assertEqual(self.tools.notes, NOTES)

    def test_stops_when_the_checks_do_not_end(self):
        self.prepared()
        self.tools.check_listings = [PENDING]
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn("the checks did not end in time", printed)
        self.assertEqual(len(self.sleeps), RELEASE.CHECK_POLLS)
        self.assertEqual(self.questions, [])

    def test_does_not_tag_when_main_moved_while_it_waited(self):
        self.prepared()
        other = self.folder("other")
        git(other, "clone", "--quiet", self.text("remote", "get-url", "origin"), ".")
        files_folder(other, {"other.md": "x\n"})
        self.commit(other, "Merged meanwhile")
        self.tools.check_listings = [PENDING, PASSED]
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed), contextlib.redirect_stderr(printed):
            code = RELEASE.main([], tools=self.tools, ask=lambda question: "y", today=TODAY,
                                sleep=lambda seconds: git(other, "push", "--quiet", "origin", RELEASE.MAIN))
        self.assertEqual(code, 1)
        self.assertIn("has commits this branch does not hold", printed.getvalue())
        self.assertEqual(self.origin_commit("refs/tags/v0.3.2"), "")
        self.assertEqual(self.tools.pull_request_state, "OPEN")

    def test_goes_on_after_a_merge_that_was_not_followed_by_the_release(self):
        head = self.prepared()
        git(self.clone, "tag", "v0.3.2")
        git(self.clone, "push", "--quiet", "origin", "release-v0.3.2", "v0.3.2", f"{head}:refs/heads/{RELEASE.MAIN}")
        self.tools.pull_request_state = "MERGED"
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.tools.changes, ["gh release create"])
        self.assertEqual(self.questions, [])
        self.assertEqual(self.text("branch", "--list"), f"* {RELEASE.MAIN}")
        self.assertEqual(self.origin_commit("refs/heads/release-v0.3.2"), "")

    def test_publishes_a_release_branch_made_by_hand(self):
        git(self.clone, "switch", "--quiet", "--create", "release-v0.4.0")
        files_folder(self.clone, planted_files("# Changelog\n\n## v0.4.0 (2026-02-03)\n\n- By hand.\n\n" + OLDER,
                                               "v0.4.0"))
        self.commit(self.clone, "Work")
        code, printed = self.release()
        self.assertEqual(code, 0, printed)
        self.assertEqual(self.tools.notes, "- By hand.\n")
        self.assertEqual(self.origin_commit("refs/tags/v0.4.0"), self.text("rev-parse", "HEAD"))

    def test_refuses_each_release_branch_it_cannot_publish(self):
        def undated(clone: Path) -> None:
            text = (clone / "CHANGELOG.md").read_text(encoding="utf-8").replace(f"({TODAY})", "(date of the tag)")
            files_folder(clone, {"CHANGELOG.md": text})
            self.commit(clone, "No date")

        def other_version(clone: Path) -> None:
            git(clone, "branch", "--move", "release-v0.9.0")

        def tag_elsewhere(clone: Path) -> None:
            git(clone, "tag", "v0.3.2", "HEAD~1")

        def closed(clone: Path) -> None:
            self.tools.pull_request_state = "CLOSED"

        cases = {"undated": (undated, "put the date in the heading: `## v0.3.2 (<yyyy-mm-dd>)`"),
                 "other_version": (other_version, "the newest release of CHANGELOG.md is v0.3.2, not v0.9.0"),
                 "tag_elsewhere": (tag_elsewhere, "the tag v0.3.2 is on another commit"),
                 "closed": (closed, "was closed without a merge"),
                 "uncommitted": (lambda clone: files_folder(clone, {"README.md": "changed\n"}),
                                 "changes that are not committed")}
        for name, (change, reason) in cases.items():
            with self.subTest(name):
                clone = self.planted_clone(name)
                self.tools = StandInTools(clone)
                with contextlib.redirect_stdout(io.StringIO()):
                    RELEASE.prepare(self.tools, False, input, TODAY)
                change(clone)
                code, printed = self.release()
                self.assertEqual(code, 1)
                self.assertRegex(printed, f"^stopped: .*{re.escape(reason)}")
                self.assertEqual(self.tools.changes, [])

    def test_refuses_another_branch_and_major_on_a_release_branch(self):
        self.prepared()
        code, printed = self.release("major")
        self.assertEqual(code, 1)
        self.assertIn(f"`major` is for the first run, on {RELEASE.MAIN}", printed)
        git(self.clone, "switch", "--quiet", "--create", "feature")
        code, printed = self.release()
        self.assertEqual(code, 1)
        self.assertIn("on the branch `feature`", printed)

    def test_a_dry_run_on_the_release_branch_changes_nothing(self):
        head = self.prepared()
        self.tools = StandInTools(self.clone, is_dry_run=True)
        code, printed = self.release()
        self.assertEqual(code, 0)
        for command in ("git push --set-upstream origin release-v0.3.2", "gh pr create",
                        f"git tag v0.3.2 {head}", "gh pr merge", "gh release create", "git branch --delete"):
            self.assertIn(f"would run: {command}", printed)
        self.assertNotIn("released", printed)
        self.assertEqual(self.questions, [])
        self.assertEqual(self.text("branch", "--show-current"), "release-v0.3.2")
        self.assertEqual(self.text("tag", "--list", "v0.3.2"), "")
        self.assertEqual(self.origin_commit("refs/heads/release-v0.3.2"), "")


class WorkflowNamesTest(unittest.TestCase):
    def test_names_the_workflow_and_its_jobs_as_the_workflow_file_does(self):
        lines = (REPOSITORY / RELEASE.WORKFLOW).read_text(encoding="utf-8").splitlines()
        self.assertEqual(lines[0], f"name: {RELEASE.WORKFLOW_NAME}")
        jobs = CHECKS_TESTS.WORKFLOWS.jobs_of(lines)
        self.assertEqual(len([job for job, job_lines in jobs.items()
                              if f"    name: {RELEASE.CLOSING_CHECK}" in job_lines]), 1)
        # The test job is a job of a file that a test job of the closing job's rule calls
        called_names = []
        for job in CHECKS_TESTS.JOBS_PASSED.TEST_JOBS:
            called = [line.split("uses: ./", 1)[1] for line in jobs[job] if line.startswith("    uses: ./")]
            self.assertEqual(len(called), 1, job)
            called_lines = (REPOSITORY / called[0]).read_text(encoding="utf-8").splitlines()
            called_names += [line for job_lines in CHECKS_TESTS.WORKFLOWS.jobs_of(called_lines).values()
                             for line in job_lines if line.startswith("    name: ")]
        self.assertEqual(called_names.count(f"    name: {RELEASE.TEST_JOB}"), 1)

    def test_no_job_name_holds_the_mark_between_a_calling_job_and_a_called_one(self):
        for path in sorted((REPOSITORY / RELEASE.WORKFLOW).parent.glob("*.yml")):
            for line in path.read_text(encoding="utf-8").splitlines():
                if line.startswith("    name: "):
                    self.assertNotIn(RELEASE.CALLED_JOB_MARK, line, path.name)


if __name__ == "__main__":
    unittest.main()
