"""Fails when a GitHub workflow keeps the job's token in the checked-out repository, or when its closing job
leaves a job out.

Run with `python3 check-workflows.py`. In .github/workflows/*.yml:
  - every `uses: actions/checkout@` step must set `persist-credentials: false` under its `with:`;
  - a job whose `name:` ends with ` passed` is the closing job, the one check a merge waits for: its `needs:`
    must list every other job of the workflow, since it cannot fail for a job it does not need.
It reads the jobs by their indent: a job id at 2 spaces under `jobs:`, its `name:` and `needs:` at 4.
"""

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
WORKFLOW_FOLDER = Path(".github") / "workflows"
CHECKOUT = re.compile(r"^\s*(?:- )?uses: actions/checkout@")
PERSIST_CREDENTIALS_OFF = re.compile(r"^\s*persist-credentials: false\s*(?:#.*)?$")
JOBS_KEY = re.compile(r"^jobs:\s*(?:#.*)?$")
JOB_ID = re.compile(r"^  (?P<id>[\w-]+):\s*(?:#.*)?$")
JOB_NAME = re.compile(r"^    name:\s*[\"']?(?P<name>.*?)[\"']?\s*$")
JOB_NEEDS = re.compile(r"^    needs:\s*(?P<needs>[^#]*)")
NEEDS_ITEM = re.compile(r"^      - (?P<id>[\w-]+)\s*(?:#.*)?$")
CLOSING_NAME_END = " passed"


def indent(line: str) -> int:
    return len(line) - len(line.lstrip())


def jobs_of(lines: list[str]) -> dict[str, list[str]]:
    """The lines of each job of a workflow, by its id."""
    start = next((index for index, line in enumerate(lines) if JOBS_KEY.match(line)), len(lines))
    jobs: dict[str, list[str]] = {}
    job = None
    for line in lines[start + 1:]:
        if line.strip() and indent(line) == 0 and not line.startswith("#"):
            break
        found = JOB_ID.match(line)
        if found is not None:
            job = found["id"]
            jobs[job] = []
        elif job is not None:
            jobs[job].append(line)
    return jobs


def needed_jobs(job_lines: list[str]) -> set[str]:
    """The job ids of a job's `needs:`, written on its line or as a list under it."""
    needed: set[str] = set()
    for index, line in enumerate(job_lines):
        found = JOB_NEEDS.match(line)
        if found is None:
            continue
        needed.update(re.findall(r"[\w-]+", found["needs"]))
        for item in job_lines[index + 1:]:
            listed = NEEDS_ITEM.match(item)
            if listed is None:
                break
            needed.add(listed["id"])
    return needed


def jobs_left_out(lines: list[str]) -> list[str]:
    """One text for each closing job that does not need every other job."""
    jobs = jobs_of(lines)
    found = []
    for job, job_lines in jobs.items():
        names = [named["name"] for named in map(JOB_NAME.match, job_lines) if named is not None]
        if not any(name.endswith(CLOSING_NAME_END) for name in names):
            continue
        left_out = sorted(set(jobs) - {job} - needed_jobs(job_lines))
        if left_out:
            found.append(f"the closing job `{job}` does not need: {', '.join(left_out)}")
    return found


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
    workflows = sorted((folder / WORKFLOW_FOLDER).glob("*.yml"))
    if not workflows:
        sys.exit(f"no workflow found in {WORKFLOW_FOLDER}/: the check cannot run")
    found = []
    for path in workflows:
        lines = path.read_text(encoding="utf-8-sig").splitlines()
        for index, line in enumerate(lines):
            if CHECKOUT.match(line) and not any(PERSIST_CREDENTIALS_OFF.match(step_line)
                                                for step_line in step_lines(lines, index)):
                found.append(f"{path.relative_to(folder)}:{index + 1}: a checkout without persist-credentials: false")
        found += [f"{path.relative_to(folder)}: {problem}" for problem in jobs_left_out(lines)]
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    passed = "every checkout sets persist-credentials: false, and each closing job needs every other job"
    print(f"workflows: {passed if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)
