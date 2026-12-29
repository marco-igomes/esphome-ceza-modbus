# Contributing

Thank you for helping. Reports from other stoves are the most useful thing you can send.

## Report your stove

Open an issue with the **My stove** form. The [README](README.md#help-and-contributing) says what it asks for.

## Change the code

1. Read [How it works](docs/how-it-works.md) and [Safety](docs/safety.md). Every command goes through the checks in
   `components/ceza_modbus/ceza-stove.h`. A change must not add a way around them. To add an entity, a kind of
   stove, a controller family or a board, see the "Add" sections of How it works.
2. Run the tests and checks. They need a C++20 compiler, Python 3.9 or newer and, for the checks' own tests,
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
   tests](docs/live-tests.md) lists the tests.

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
ESPHome, runs the config tests and the integration tests, lints the YAML, checks the links in the docs, and scans
every commit for secrets.

## Make a release

`script/check-release-lines.py` makes the examples and docs name the newest heading of `CHANGELOG.md`, tagged or
not (step 3 of [Change the code](#change-the-code)). The release check finds `@<release>` by pattern. A ref
written another way is not checked: the person reviewing the change must catch it. Its docstring lists those
forms. ESPHome cannot fetch a release whose tag is not on GitHub, so push no commit that names a new release
before its tag. Release it in one step:

1. Put the date in the heading: `## v<x.y.z> (<date>)`.
2. Commit, and tag that commit `v<x.y.z>`.
3. Push both at once: `git push --atomic origin main v<x.y.z>`.
