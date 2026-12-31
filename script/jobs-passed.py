"""Says whether the jobs of .github/workflows/ci.yml let its closing job pass, the one check a merge waits for.

Run by that job, with the values in the environment:
`NEEDS='<toJSON(needs)>' EVENT=<github.event_name> CODE=<true|false> python3 script/jobs-passed.py`.
CODE is what script/what-changed.py printed: `false` when the change is docs alone.

The test jobs are those of TEST_JOBS: each calls a workflow file that holds tests or builds, and has the result of
all the jobs of that file. Every other job is a file check. It fails when:
  - a job has any result but `success` and `skipped`, such as `failure` or `cancelled`;
  - a file check was skipped;
  - a test job was skipped, unless EVENT is the weekly `schedule`, which runs no test, or CODE is `false`. A test
    job skipped because a file check did not pass is no reason of its own: the file check is;
  - some test jobs were skipped and others ran;
  - a test job is not among the jobs the closing job needs, or it needs none.
Exit: 0 it passes, 1 it fails, 2 the values cannot be read.
"""

import json
import os
import sys

# The ids of the jobs that run only for a change to more than the docs
TEST_JOBS = ("tests", "builds")
WEEKLY_EVENT = "schedule"
PASSED, SKIPPED = "success", "skipped"


def failures(needs: dict[str, dict], event: str, code: str) -> list[str]:
    """Why the closing job fails, one text for each reason; empty when it passes. `needs` is the `needs` context
    of that job: for each job id, an object with its `result`."""
    found = [f"{job}: not among the jobs the closing job needs" for job in TEST_JOBS if job not in needs]
    may_skip_tests = event == WEEKLY_EVENT or code == "false"
    results = {job: (value or {}).get("result") for job, value in needs.items()}
    # The test jobs wait for the file checks: one that did not pass skips them
    file_checks_passed = all(result == PASSED for job, result in results.items() if job not in TEST_JOBS)
    for job, result in sorted(results.items()):
        if result == PASSED:
            continue
        if result != SKIPPED:
            found.append(f"{job}: {result}")
        elif job not in TEST_JOBS:
            found.append(f"{job}: skipped, and a file check runs for every change")
        elif not may_skip_tests and file_checks_passed:
            found.append(f"{job}: skipped, and the change is not docs alone (event {event}, code={code})")
    test_results = {results[job] for job in TEST_JOBS if job in results}
    if SKIPPED in test_results and len(test_results) > 1:
        found.append("some test jobs were skipped and others ran")
    return found


def main(environment: dict[str, str]) -> int:
    try:
        needs = json.loads(environment["NEEDS"])
        event, code = environment["EVENT"], environment["CODE"]
    except (KeyError, ValueError) as error:
        print(f"usage: NEEDS=<json> EVENT=<event> CODE=<true|false> jobs-passed.py ({error!r})", file=sys.stderr)
        return 2
    if not isinstance(needs, dict) or not all(isinstance(value, dict) for value in needs.values()):
        print("NEEDS is not the `needs` context of a job", file=sys.stderr)
        return 2
    for job, value in sorted(needs.items()):
        print(f"{job}: {value.get('result')}")
    found = failures(needs, event, code)
    for reason in found:
        print(f"fails: {reason}", file=sys.stderr)
    print(f"event {event}, code={code}: {'passes' if not found else f'{len(found)} to fix'}")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(dict(os.environ)))
