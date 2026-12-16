# What is tested

Everything here was measured on one stove: see [the stove it was measured on](../README.md#the-stove-it-was-measured-on).

## On a computer

- 161 tests: frames and checksums against recorded frames, the master's pacing and writes, the table's
  shape, every kind of command, and a replay of three recorded poll rounds of the stove (fire on, alarm,
  off) that checks the value of every code of the table.
- The firmware compiles for the three boards.

## On a real stove

| What | Board and port | Result |
| --- | --- | --- |
| Reading, stove off | M5StickC Plus, Grove port and header | about 500 requests in one minute, none failed; state, room temperature, target temperature and power level equal the stove's display |
| Reading, stove off | M5Stack Atom Lite on an Atomic PortABC base, Port C | about 530 requests in one minute, none failed |
| Reading, stove burning | the same Atom Lite | 40 minutes: about 21,500 requests, 4 failed |
| Target temperature, one degree up and back | both boards | the stove accepted both, the read-back confirmed both, the stove's display showed the new value |
| Start | the same Atom Lite | the stove accepted the command, ignited and reached "on"; reading went on meanwhile |
| Stop, stove burning | the same Atom Lite | the stove accepted the command, the read-back confirmed it, and the stove went to "extinguishing" |

All of it through the three resistors of [Wiring](wiring.md), with USB powering the board.

Each entity that writes, from the rows above:

| Entity | Code | Written live by this board |
| --- | --- | --- |
| Stove | `F000` | yes, start and stop (2026-12-14) |
| Thermostat | `F000`, `E001`, `E600`, `F001`, `E601` | presets only (2026-12-14, test 17); heat, off, target and fan modes from the thermostat: no |
| Stove mode | `F001` | yes, through the presets (2026-12-14) |
| Target temperature | `E001` | yes (2026-12-15) |
| Power level | `E600` | yes, through the presets (2026-12-14) |
| Room fan level | `E601` | yes (2026-12-15) |
| Combustion air offset | `E615`+`E616` | yes (2026-12-15) |
| Pellet recipe | `E617`+`E618` | yes (2026-12-14) |
| Hours since service | `D005` | yes (2026-12-14) |
| Reset service time | `D005` = 0 | yes (2026-12-14) |
| Service interval | `C101` | yes (2026-12-14) |
| Room thermostat | `F003` | yes (2026-12-14 and 2026-12-15) |
| Eco stop | `F004` | yes (2026-12-14) |
| Pellet loading | `D100` | yes (2026-12-14 and 2026-12-15) |
| Burner cleaning | `D104` | yes (2026-12-14 and 2026-12-15) |
| Clear alarm and start | `D012` = 0, then `F000` = 1 | the clear alone, on a firmware before 2026-12-14's review changes (2026-12-14); as built now: no (tests 11 and 12) |

## Not tested

- **Every write but the target temperature, the start and the stop.** Each other command, the board's
  network values and the clock are built from recorded frames and have not run on hardware.
- A whole burn, from the start to the end of the shutdown.
- The M5Stack Atom Lite on its own Grove port (the pins of `boards/m5stack-atom-lite.yaml`), and the plain
  ESP32 board on a stove.
- Power from the stove through a step-down converter.
- What the stove does when no Ceza Wi-Fi board writes its values for a long time.
- Any other stove, and any stove that heats water. Its codes are in the table, read from a stove with no
  water circuit.
- The M5StickC Plus backlight switch-off, and the LED of both M5Stack boards while the stove does not answer.
