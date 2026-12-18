# Contributing

Thank you for helping. Reports from other stoves are the most useful thing you can send.

## Report your stove

Open an issue with the [**My stove** form][my-stove-form]. It asks for the firmware code (`D002`), the appliance
type, and a table of readings, each next to what the stove's display shows. It also asks for the "Log stove values"
log lines and, if you tried commands, a table of their results. With that, the code can join the list of known
firmware codes.

[my-stove-form]: https://github.com/marco-igomes/esphome-ceza-modbus/issues/new?template=my-stove.yml

## Change the code

1. Read [How it works](docs/how-it-works.md) and [Safety](docs/safety.md). Every command goes through the checks in
   `components/ceza_modbus/ceza-stove.h`. A change must not add a way around them. To add an entity, a kind of
   stove, a controller family or a board, see the "Add" sections of How it works.
2. Run the tests and checks. They need a C++20 compiler and Python 3.9 or newer:

   ```bash
   make -C tests
   ```

3. Validate the examples with ESPHome. Copy `examples/secrets.example.yaml` to `examples/secrets.yaml` and fill it
   in first:

   ```bash
   esphome config examples/m5stack-atom-lite.yaml
   esphome config examples/esp32-devkit.yaml
   ```

   A change to the component's options or entity keys also runs the config tests:
   `make -C tests config-tests ESPHOME=<esphome>`.

4. Test on a real stove only what you can watch, and say in the pull request what you tested. [Live
   tests](docs/live-tests.md) lists the tests.

## Before you open a pull request

- `make -C tests` passes. It includes `tests/check-private-data.py`, which fails on IP addresses, MAC addresses,
  Wi-Fi names and other private values.
- Logs and recordings in the change hold no private values.
- A change to what an entity does, or to a check, updates the docs in the same pull request.

The CI runs the same tests with GCC and Clang, validates and builds each example with ESPHome, runs the config
tests, lints the YAML, checks the links in the docs, and scans every commit for secrets.
