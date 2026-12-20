# Changelog

## v0.1.0 (2026-12-20)

First public release.

- ESPHome external component `ceza_modbus`: an ESP32 board talks to a pellet stove's Ceza controller over
  Modbus RTU, with no cloud.
- A thermostat (`heat` starts the stove, `off` stops it), a "Clear alarm" button, and a sensor or a control for
  every other reading and setting. See [Entities](docs/entities.md).
- The board refuses commands that are not safe. See [Safety](docs/safety.md).
- Two example device files: an M5Stack Atom Lite and a plain ESP32 development board. See [Examples](examples/README.md).
- Needs ESPHome 2026.11.3 or newer, with the ESP-IDF framework.

Known limits:

- Measured on one stove only, an air pellet insert. Hydro stoves use the same codes but were not tested. See
  [What was measured](docs/measured.md).
