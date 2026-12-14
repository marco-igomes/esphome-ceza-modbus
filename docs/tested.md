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
