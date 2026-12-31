# Contributing

Thank you for helping. Reports from other stoves are the most useful thing you can send.

## Report your stove

Open an issue with the **My stove** form. The [README](README.md#help-and-contributing) says what it asks for.

## Change the code

1. Read [How it works](docs/how-it-works.md) and [Safety](docs/safety.md). Every command goes through the checks in
   `components/ceza_modbus/ceza-stove.h`. A change must not add a way around them. To add an entity, a kind of
   stove, a controller family or a board, see the "Add" sections of How it works.
2. Run the tests and checks. They need a C++20 compiler, Python 3.9 or newer and, for the tests of the scripts,
   git 2.32 or newer:

   ```bash
   make -C tests
   ```

3. Validate the examples with ESPHome. Copy `examples/secrets.example.yaml` to `examples/secrets.yaml` and fill it
   in first:

   ```bash
   make -C tests examples ESPHOME=<esphome>
   ```

   The examples name the latest release, the newest heading of `CHANGELOG.md`; `script/check-release-lines.py`
   fails when a line of `README.md`, `docs/` or `examples/` names another. This writes copies that build the code
   of your clone instead, in `tests/build/examples/`, with a copy of your `secrets.yaml` (`make -C tests clean`
   removes them), runs `esphome config` on each, runs `script/check-stove-safety.py` on what ESPHome loaded, and
   runs the tests of that read, `tests/script/loaded-example-tests.py`.
   To build one copy, run `esphome compile tests/build/examples/esp32-devkit.yaml`.

   - The check parses that output with PyYAML, which comes with ESPHome: when `python3` is not the Python that has
     ESPHome, add `PYTHON=<python>`, here and for the config tests below.
   - If `script/check-stove-safety.py` answers `!secret is allowed only on ...` for a line you did not write, one of
     your secrets equals a value of the example: ESPHome prints every such value as `!secret`. If it stops with
     `not YAML as esphome config prints it`, look at the line it names: ESPHome hides the value of a substitution
     whose name ends in `key`, `password`, `psk` or `ssid`, and a hidden value that holds `: ` is no YAML any more.
     Rename the substitution.
   - If it answers `is not a key an example may hold`, `only platform:`, `an example holds no platform` or `not a
     lambda an example may hold`, the example holds something that is not on the check's lists (`EXAMPLE_KEYS`,
     `EXAMPLE_PLATFORMS`, `EXAMPLE_ACTION_KEYS`, `EXAMPLE_LAMBDAS` in `script/check-stove-safety.py`).
     - Add an entry only with a line in the pull request on what it can reach; the comment above each list says what
       to check. A change to a list is a change to the check: a review must read it.
     - A key of `EXAMPLE_PLATFORMS` takes one platform. A second one for the same key needs a change of the check's
       code, not only of the list.
     - A changed lambda of an example needs its text changed in `EXAMPLE_LAMBDAS` too, and the status script also in
       `script/check-status-led.py`.

   A change to the component's options or entity keys also runs the config tests:
   `make -C tests config-tests ESPHOME=<esphome>`. See [How it works, Tests](docs/how-it-works.md#tests) for what
   they check.

   A change to the component's ESPHome side (the hub, the entities, `ceza-bus-esphome.h`, `ceza-stove-esphome.h`)
   also runs the integration tests: `make -C tests integration-tests ESPHOME=<esphome> PYTHON=<python>`. They build
   the component for ESPHome's host platform with a fake stove, and drive each program through the native API.

4. Test on a real stove only what you can watch, and say in the pull request what you tested. [Live
   tests](docs/live-tests.md) lists the tests. Test a change to what the board sends or refuses before the merge:
   name the pull request's commit in your device file in place of the release
   ([Setup](docs/setup.md#where-the-code-comes-from)), and flash the board with the stove cold.
5. Add a line to `CHANGELOG.md` for a change a user can see. It goes under `## Unreleased`, the first section, and
   there under the heading that fits. Add the section or the heading when it is missing:

   | Heading | For | Moves, while the version starts with 0 |
   | --- | --- | --- |
   | `### Breaking` | A device file must change, or the board acts differently with the same file | The second number |
   | `### New` | Something is added, and every device file works as before | The third number |
   | `### Fixed` | A fault is repaired | The third number |

   The heading sets the version of the next release: see [Make a release](#make-a-release).
   `script/check-changelog.py` fails on a line of `## Unreleased` under another heading or under none. A change to
   the docs, the tests or the CI alone needs no line.

## Before you open a pull request

- `make -C tests` passes. It includes `script/check-private-data.py`. Its first lines say what it finds. See
  [How it works, Tests](docs/how-it-works.md#tests) for what it does not find.
- Logs and recordings in the change hold no private values.
- A change to what an entity does, or to a check, updates the docs in the same pull request.
- A change to the component leaves every line and every branch side of it run by a test. Check it with
  `make -C tests coverage INTEGRATION=1 MIN_LINES=100 MIN_BRANCHES=100 ESPHOME=<esphome> PYTHON=<python>`. It
  needs clang, `llvm-profdata`, `llvm-cov`, ESPHome, and coverage.py in the Python that has ESPHome. It runs the
  unit tests, the config tests and the integration tests, prints the lines and branches each file of the
  component runs, and fails below 100 %.
  - Without `INTEGRATION=1` it needs no ESPHome, and counts only the C++ headers the unit tests build. It names
    the entries of `tests/coverage-exclusions.txt` for the other files apart, and does not check them.
  - The host platform has no Wi-Fi and no NVS: the report names the blocks under `#ifdef USE_ESP32` apart and does
    not count them. CI compiles them in each example. It fails on a block under any other condition that no
    measured build compiles.
  - `tests/coverage-exclusions.txt` lists the conditions that no test input can make false: a header, a line, the
    condition and the reason. The report leaves the two sides of each out of the totals. It fails when an entry no
    longer matches its line, when both sides ran, or when the true side did not run: an entry may leave out a false
    side only.
  - Add an entry only for a condition that is never false. Otherwise write the test.

The CI runs the same tests with GCC and Clang, runs the coverage step above, validates and builds each example with
ESPHome, runs the config tests and the integration tests, lints the YAML, checks the links in the docs, checks the
changelog and the lines that name a release, and scans every commit for secrets.

It builds with two ESPHome versions: the oldest the component allows (`ESPHOME_OLDEST` in
`.github/actions/install-esphome/action.yml`) and the current release, which `tests/requirements.txt` names.
Dependabot opens a pull request for each new release.

All of it is one workflow, `Tests and checks`. `.github/workflows/ci.yml` starts it and calls one file of that
folder for each group of jobs. It ends with the job `Tests and checks passed`: merge a pull request when that one
is green.

| Group | File | Its jobs | Runs |
| --- | --- | --- | --- |
| Lint | `lint.yml` | The YAML files, the workflows | For every change |
| Security | `security.yml` | Private data, the secret scan | For every change |
| Docs | `docs.yml` | The links, the changelog and the release lines | For every change |
| Tests | `tests.yml` | Unit tests, config tests, integration tests, coverage | For a change to more than the docs |
| Builds | `builds.yml` | Each example, with each ESPHome version | For a change to more than the docs |

- Lint, Security and Docs are the file checks. Tests and Builds start once they passed: a file check that fails
  skips them, and the run ends there.
- A change to the docs alone skips Tests and Builds. `script/what-changed.py` decides it, and its first lines say
  what counts as docs. A release commit does: it changes the changelog, and the release that the docs and the
  examples name. `ci.yml` holds that condition, on the jobs that call `tests.yml` and `builds.yml`: give no job of
  a called file a condition of its own.
- A new group is a new file with `on: workflow_call`, and a job of `ci.yml` that calls it and that
  `Tests and checks passed` needs.
- A run started by hand runs every job. The weekly run does the file checks, with the links to other sites, and
  no test.
- `Tests and checks passed` fails when a job failed or was cancelled, when a file check was skipped, and when a
  test was skipped for a change to more than the docs. `script/jobs-passed.py` holds that rule.
- The integration tests run in a job of their own for each ESPHome version, several tests at once: see
  [How it works, Tests](docs/how-it-works.md#tests).

## Make a release

`main` holds the next release. Its examples and docs name the newest release of `CHANGELOG.md`, and the changes
since then wait under `## Unreleased`.

- `script/check-release-lines.py` fails when a line names another release (step 3 of
  [Change the code](#change-the-code)). It finds `@<release>` by pattern. A ref written another way is not
  checked: the person reviewing the change must catch it. Its docstring lists those forms.
- ESPHome cannot fetch a release whose tag is not on GitHub, so `main` never names a release before its tag. On
  `main`, CI runs the check with `--tagged`, which fails when the tag is missing.

Release with one command, on `main` with nothing to commit. It needs git and the GitHub CLI `gh`, logged in. It
runs no test on your computer: CI runs them.

```bash
python3 script/release.py
```

1. It picks the version from the headings of `## Unreleased`: the table of step 5 of
   [Change the code](#change-the-code). From 1.0.0 on, `### Breaking` moves the first number, `### New` the second
   and `### Fixed` the third. `python3 script/release.py major` moves the first number whatever the headings hold,
   after a question of its own.
2. It makes the branch `release-<version>` with one commit: the lines of `## Unreleased` under a new heading
   `## <version> (<date>)`, and the new version in each line that names a release.
3. It pushes the branch and opens the pull request, whose text holds a checklist: the live tests were run on the
   stove, and their rows are in `docs/tested.md`. Tick each box in the pull request once it is true. The script
   waits until `Tests and checks passed` is green and no other check, such as CodeQL, still runs. A failed check
   stops it.
4. It reads two things before the tag, and stops when one does not hold:
   - **The tests ran on the code of the release.** The release commit changes docs alone, so its pull request
     skips the tests and the builds. Its code is that of the commit the branch left `main` at. From there the
     script goes back along `main` to the newest commit with a run of the workflow that ran the tests. That run
     must have passed, and each commit it went by on the way must change docs alone. A run started by hand on the
     release branch runs every test on the release commit itself, and counts first. A release branch that changes
     more than docs has every test run in its own pull request.
   - **Each box of the checklist is ticked.** It reads the text of the pull request, and never changes the text
     of one that is open. With an open box, or a line of the checklist missing, it stops: tick each box, then
     run it again.
5. It asks once. On yes it tags the commit, merges the pull request with a merge commit, publishes the GitHub
   release with the version's changelog lines as notes, and goes back to an updated `main`. The tag goes out
   before the merge, so `main` never names a release that has no tag. In the notes each list item is one line,
   and a link to a file of this repository points at that file in the release.

- A step that is already done is skipped. After a stop, such as a failed check or a "no", fix what stopped it and
  run the script again on the release branch.
- Leave the merge of the release pull request to the script. If it was merged on GitHub with a merge commit, run
  the script on the release branch: it asks, then tags and publishes. After a squash or a rebase merge it stops:
  `main` does not hold the commit to tag.
- It does not tag when `main` got a commit after step 2: merge `main` into the release branch, and run it again.
- `--dry-run` prints each command that would change something, and changes nothing.
- It also publishes a release branch you made yourself. Name the branch `release-<version>`, give `CHANGELOG.md`
  the heading `## <version> (<yyyy-mm-dd>)` as its newest release, name that version in the examples and docs, and
  run the script on the branch: it starts at step 3.
