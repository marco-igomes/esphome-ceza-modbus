# What is tested

This page is for a maintainer. It says how each fact is known. Everything here was measured on one stove. See
[Live tests](live-tests.md) for the tests to run on yours.

## The stove it was measured on

Compare your stove with this list before you trust a register. A register is a numbered memory cell in the
controller.

| | |
| --- | --- |
| Kind | air pellet insert: it heats room air and has no water circuit |
| Power | 9 kW |
| Power levels | 5, and an automatic mode that follows a target temperature |
| Room fan | one, with 5 levels and an automatic level |
| What the stove measures | room temperature, fumes temperature, fumes extractor speed, combustion airflow |
| Firmware code, `D002` | `480611_06` |
| Parameters code, `D011` | `30300001` |
| Controller board | label `FSECZ110P0`; the print on the board ends in `Z110V1` |
| Adapter board in the stove | label `FSECZ051P0`, print `ECSWMZ051V4`: a THERM. terminal, an RJ socket and a four-pin header, J4 |
| Ceza Wi-Fi board it had | `ECSWCZ102V3` |

The firmware code (`D002`) says where the controller keeps each value. The parameters code (`D011`) says which
factory values it holds.

- A stove that reads the same two codes may keep every value in the same place.
- A stove with other codes may keep some values elsewhere. Start read-only and compare each reading with the
  stove's panel.

## On a computer

| What | How it is known |
| --- | --- |
| Frames and checksums | unit tests against recorded frames |
| The master's pacing, its waiting writes and late answers | unit tests |
| The table's shape, and the value of every code of the table | unit tests; replay of the recorded poll rounds of the stove (fire on, alarm, off) |
| Every kind of command with its safety rules, and the thermostat's commands | unit tests |
| The firmware compiles | A device file for each board compiled on one build of this folder. The oldest ESPHome it compiled with is 2026.11.3. The Atom Lite device file also validated (test 1: valid, compiled). Compile the code you install first: see test 1 in [Live tests](live-tests.md). |

See [How it works](how-it-works.md#tests) for what each test program covers and what the tests of the board's loop
timing show.

## On a real stove

Every row used the stove's controller firmware `480611_06`. The board joined the stove through the three resistors
of [Wiring](wiring.md), and USB powered the board.

The Build column has two kinds of build:

- "Without checks" is a build without the start-type checks. See [Safety](safety.md#the-start-checks) for the
  checks. That build is not in this folder, so it cannot be rebuilt.
- "With checks" is a build that has them.

| What | Board, port and build | Result |
| --- | --- | --- |
| Reading, stove off | M5Stack Atom Lite; an earlier build that sent requests faster than this code, so this code sends fewer in a minute | about 530 requests in one minute, none failed |
| Reading, stove burning | the same Atom Lite and build | 40 minutes: about 21,500 requests, 4 failed |
| Target temperature, one degree up and back | the same Atom Lite | the stove accepted both, the read-back confirmed both, the stove's display showed the new value |
| Start | the same Atom Lite | the stove accepted the command and reached "on"; reading went on meanwhile |
| Stop, stove burning | the same Atom Lite | the stove accepted the command and the read-back confirmed it |
| Clear alarm (`D012` = 0), alarm 5 | the same Atom Lite, without checks | "confirmed"; no start from the board; the stove relit by itself |
| Room thermostat on (`F003` = 1), stove burning | the same, without checks | "confirmed" |
| Eco stop on (`F004` = 1), room thermostat off | the same, without checks | "not kept by the stove" |
| Eco stop on (`F004` = 1), room thermostat on, nothing on the thermostat terminal | the same, without checks | "confirmed" |
| Eco stop off (`F004` = 0) after that eco stop, "Stove" on throughout | the same, without checks | "confirmed"; no start command from the board |
| Stop (`F000` = 0) at logic state 12, igniting | the same, without checks | "confirmed" |
| Room thermostat off (`F003` = 0), stove off | the same, without checks | "confirmed" |
| Pellet loading on, then off (`D100` = 1, `D100` = 0), stove off | the same, without checks | "confirmed" both ways |
| Board restart, stove burning | the same, without checks | no command at boot |
| OTA reflash of the same firmware, stove burning | the same, without checks | no command at boot |
| Target changed on the stove's panel, 22 → 21 °C, stove off | the same, without checks | the board read 21, and the automatic mode the panel set with it, and wrote nothing back |
| Install, stove off (test 2) | the same Atom Lite, with checks | "Stove connected" on, the firmware code read, no command; with `send_board_info_to_stove: "true"` only the board info written |
| Read only, stove off (test 3) | the same, with checks and `stove_read_only: "true"` | nothing written at boot; "F000=1 not sent: the board is set to read only" |
| Link loss, stove off: the stove's cable out of the board for about 1 min (test 4) | the same, with checks | "Stove alarm" unknown after 5 s, "Stove connected" off after 10 s; "F000=1 not sent: no link to the stove". Plugged back: reads, the clock, no command |
| Board power cut, stove off, about 3 min (test 5) | the same, with checks | back on: "Stove connected" on, the clock written, no command |
| No client on the native API: the device disabled in Home Assistant for about 3 min, stove off (test 6) | the same, with checks | nothing written |
| Pellet recipe one step and back, `E617`+`E618` (test 8) | the same, with checks | one write each way, both "confirmed" |
| Pellet loading and burner cleaning on, then off, stove off (test 13) | the same, with checks | "confirmed" both ways for each; "off" while not running: "confirmed: already set"; "on" again within 30 s: "not sent: repeated too soon" |
| Burner cleaning on during pellet loading | the same, with checks | refused, nothing sent |
| Pellet loading on, then off, with the "Burner cleaning" wait | the same, with checks | "confirmed" both ways; "Burner cleaning" stayed off; no gap, so the wait did not come into play |
| Unknown firmware, a build with `FIRMWARE_CODES` set to `000000_00` (test 15) | the same | no board info or clock at boot; "E001=22 not sent: unknown controller firmware". Back on the real list: "E001=22 confirmed" |
| Thermostat presets PL2, none, then PL5 (test 17) | the same, with checks | "E600=2 confirmed", "F001=0 confirmed: already set"; "F001=1 confirmed"; "E600=5 confirmed", "F001=0 confirmed" |
| "Reset service time", then the hours and "Service interval" back (test 18) | the same, with checks | "D005=0 confirmed", "Operating hours" unchanged; "D005=8560 confirmed"; "Service interval" 2100 → 2200 → 2100, "confirmed" both ways |
| One step and back, stove off: target temperature (`E001`), room fan level (`E601`), combustion air offset (`E615`+`E616`), room thermostat (`F003`) | the same, with checks | "confirmed" each way |
| Clock write, `send_board_info_to_stove: "true"` | the same, with checks | the stove confirms it (`01 43 13 0A`); the panel's clock does not follow it; the clock at `0x0070` and `0x0071` follows neither this write nor the panel |
| Install, stove off: the clock line at boot | the same, with checks | "clock write <date and time> confirmed", then the line of the clock registers |
| Pellet loading on, then off 0.35 s later, stove off | the same, with checks | the off was sent, not "already set"; "D100=1 not confirmed by the stove" and "D100=0 confirmed" 10 s after the "on" |
| Burner cleaning on, then off 0.40 s later, stove off | the same, with checks | the off was sent; "D104=1 not confirmed by the stove", "D104=0 confirmed" |
| Burner cleaning on 0.22 s after pellet loading on, stove off | the same, with checks | "D104=1 not sent: pellet loading or burner cleaning is on", then "D100=1 confirmed" |
| The other run's off during a run, stove off | the same, with checks | burner cleaning off during pellet loading, and pellet loading off during burner cleaning: "confirmed: already set" |
| The wait before "Burner cleaning" shows on, with the feeder bit off before the run ended | the same, with checks | "Burner cleaning" stayed off |

## Not tested

- **Writes no entity sends.** The chrono programs (`Z311` to `Z426`), `D004` and the other writable codes of the
  table are built from recorded frames. A Ceza Wi-Fi board wrote those frames. They have not run on hardware with
  this board. Every code an entity writes has run (the rows above). So have the clock and the board info.
- The thermostat's heat, off, target and fan modes. Of the thermostat, only its presets ran (test 17).
- What the input registers `0x006E`, `0x006F` and `0x0072` hold. They were logged after a clock write.
- The live tests that no row of this page names. See [Live tests](live-tests.md). Also part (f) of test 13, which
  asks for a run with the stove burning.
- "Clear alarm" sending nothing during a motor run.
- Every start-type command refused for 10 s after a motor-run start went out, also across a link loss.
- A start-type command refused when the alarm or the stove state is too old (1.5 s). See
  [Safety](safety.md#the-start-checks).
- "Eco stop" off and "Room thermostat" off refused like a stove start.
- "Stove" off and the thermostat's off while the stove does not answer the reads of its readings. Also a command
  the board took just before those reads went unread.
- "Burner cleaning" staying off while a pellet loading "on" of the board waits, and for 5 s after.
- A motor-run stop asked for while its own start waits and the stove is not off.
- A pellet loading or burner cleaning "on" with a lost, late or broken answer, or an exception.
- A whole burn, from the start to the end of the shutdown.
- The M5Stack Atom Lite on its own Grove port (the pins of `boards/m5stack-atom-lite.yaml`).
- The plain ESP32 board on a stove.
- Power from the stove through a step-down converter.
- A 3.3 V to 5 V level shifter in place of the resistors.
- Any other stove, and any stove that heats water. Its codes are in the table, but they were read from a stove
  with no water circuit.
- The LED of the M5Stack Atom Lite while Wi-Fi is down or the stove does not answer. Also that a client shows no
  light for it.
- The board's time from `platform: sntp`, as the example gives it. Every clock row above ran with Home Assistant's
  time.
- Not decoded:
  - the board info state value;
  - the chrono state byte (`01 43 13 02`);
  - the byte after the six chrono records;
  - the firmware codes `D001`, `D003` and `D010`.

## Table rows not proven

Every row of the register table was seen changing with its code, or is the one register that fits the code's
value and limits, except these:

- These fit by value or time, but are not proven: `C000`, `C007`, `C100`, `D153`, `D161` to `D164`, `D400`, `D409`, `D510`,
  `E209`, `H011`, `H031`, `H111`, `H131`, `H211`, `H231`, `H311`, `H331`, `H411`, `H431`, `L111`, `L131`, `L211`,
  `L231`, `L311`, `L331`, `L411`, `L431`, `L511`, `L531`, `L611`, `L631`, `P111`, `P131`, `P211`, `P231`, `P311`,
  `P331`, `P411`, `P431`, `P511`, `P531`, `P611`, `P631`, `P711`, `P731`, `P811`, `P831`.
- Each group of codes below fits a group of registers. The order inside the group is assumed: `C010`, `C030`, `C036`,
  `C037`, `D155`, `D156`, `E160`, `E161`, `E201` to `E203`, `E303`, `E304`, `E308`, `E312`, `E324` to `E328`,
  `E333`, `E334`, `E602` to `E604`, `E608`, `E615` to `E618`.

## Sources

The docs and comments use these names for their sources. They are "Ceza's tables", "Ceza's manual", "the manual",
"the sibling insert's manual" and the code names.

- Ceza code names: Ceza's own code list, as Ceza's app loads it. Not published as a document.
- Ceza's manual (also "Ceza's technical manual"): Ceza, "Manuale Tecnico Ceza", product specification
  004-2013-00066 rev 1: the panel, its menus (eco: p15 and p28), pellet loading and burner cleaning (p25-26), the
  alarms.
- Ceza, "Operation of CEZA Ph2 control board", product specification 004-2014-00023 rev 1: the control logic and
  the alarms. Both Ceza documents are older than firmware `480611_06`, so some ranges differ.
- The manual: the stove maker's user manual of the measured stove: the panel's menu words (such as CApe, liMp,
  rPel, FrC) and the alarm limits. Maker and model are left out here, as in the fixtures.
- The sibling insert's manual: the same maker's user manual of another insert of the same line: the panel's main
  screen (section 11.3.1) and its "Cro" programs (section 11.3.9 "Crono" and annex 26.2). Maker and model are left
  out here too.
- The frames of functions 0x41 to 0x43, and the expected frames of the tests: recordings of the link between a
  Ceza Wi-Fi board and its stove.
- `entity_category: config` and actions aimed at an area, a device or a floor: Home Assistant's source, 2026.11.3.
- The time platforms other than the example's: ESPHome's source, 2026.11.3.
- The native API's 5 connections and 60 s login timeout, and the time taken from any client that logged in:
  ESPHome's source, 2026.11.3.
- The ESPHome Device Builder's login: ESPHome's add-on `DOCS.md` and `config.yaml` (add-on 2026.12.0), and the
  Device Builder's `README.md` and `docs/THREAT_MODEL.md`.

These facts in the other pages come from the documents above:

| Fact | Source |
| --- | --- |
| With the room thermostat off, the stove does not keep eco stop on; the same for manual mode | Ceza's technical manual, p15 |
| With "Room thermostat" on, automatic mode follows the thermostat terminal's contact | Ceza's technical manual, p13 |
| The panel stops pellet loading and burner cleaning with esc or On/Off | Ceza's technical manual, p25-26 |
| That the controller refuses a start while in alarm, or a motor run while it burns: not checked on the stove; where to check it | Ceza, "Operation of CEZA Ph2 control board" |
| The alarm limits of "Fumes temperature" ([Entities](entities.md#good-to-know-before-you-press-things)) | the stove maker's manual; Ceza's code list |
| The panel's "Cro" programs: 10 weekly (P01 to P10) or 60 daily on a whole-hour grid | the sibling insert's manual, section 11.3.9 and annex 26.2 |
| The panel's date, time and weekday are on its main screen with the stove off | the sibling insert's manual, section 11.3.1 |
