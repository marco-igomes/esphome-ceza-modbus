# What is tested

For a maintainer: how each fact is known. Everything here was measured on one stove. The tests to run on yours:
[Live tests](live-tests.md).

## The stove it was measured on

Compare yours with this list before you trust a register.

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

The firmware code (`D002`) says where the controller keeps each value, and the parameters code (`D011`) which
factory values it holds. A stove that reads the same two codes may keep every value in the same place; with other
codes, some may sit elsewhere: start read-only and compare each reading with the stove's panel.

## On a computer

| What | How it is known |
| --- | --- |
| Frames and checksums | unit tests against recorded frames |
| The master's pacing, its waiting writes and late answers | unit tests |
| The table's shape, and the value of every code of the table | unit tests; replay of the recorded poll rounds of the stove (fire on, alarm, off) |
| Every kind of command with its safety rules, and the thermostat's commands | unit tests |
| The firmware compiles for each board | a compile at some version of this folder, not repeated on the current code: compile it again before you install ([Live tests](live-tests.md), test 1) |

What each test program covers, and what the tests of the board's loop timing show: [How it works](how-it-works.md#tests).

## On a real stove

Every row: the stove's controller firmware `480611_06`, through the three resistors of [Wiring](wiring.md), with
USB powering the board. Build: "without checks" is a build without the start-type checks of
[Safety](safety.md#the-start-checks); "with checks" has them.

| What | Board, port and build | Result |
| --- | --- | --- |
| Reading, stove off | M5StickC Plus, Grove port and header | about 500 requests in one minute, none failed; state, room temperature, target temperature and power level equal the stove's display |
| Reading, stove off | M5Stack Atom Lite on an Atomic PortABC base, Port C | about 530 requests in one minute, none failed |
| Reading, stove burning | the same Atom Lite | 40 minutes: about 21,500 requests, 4 failed |
| Target temperature, one degree up and back | both boards | the stove accepted both, the read-back confirmed both, the stove's display showed the new value |
| Start | the same Atom Lite | the stove accepted the command and reached "on"; reading went on meanwhile |
| Stop, stove burning | the same Atom Lite | the stove accepted the command and the read-back confirmed it |
| Clear alarm (`D012` = 0), alarm 5 | the same Atom Lite, without checks | "confirmed"; the clear went alone, with no start after it |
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
| Validate and compile (test 1) | the Atom Lite device | valid, compiled |
| Install, stove off (test 2) | the same Atom Lite, with checks | "Stove connected" on, the firmware code read, no command; with `send_board_info_to_stove: 'true'` only the board info written |
| Read only, stove off (test 3) | the same, with checks and `stove_read_only: 'true'` | nothing written at boot; "F000=1 not sent: the board is set to read only" |
| Link loss, stove off: the stove's cable out of the board for about 1 min (test 4) | the same, with checks | "Stove alarm" unknown after 5 s, "Stove connected" off after 10 s; "F000=1 not sent: no link to the stove". Plugged back: reads, the clock, no command |
| Board power cut, stove off, about 3 min (test 5) | the same, with checks | back on: "Stove connected" on, the clock written, no command |
| Home Assistant away: the device disabled in Home Assistant for about 3 min, stove off (test 6) | the same, with checks | nothing written |
| Pellet recipe one step and back, `E617`+`E618` (test 8) | the same, with checks | one write each way, both "confirmed" |
| Pellet loading and burner cleaning on, then off, stove off (test 13) | the same, with checks | "confirmed" both ways for each; "off" while not running: "confirmed: already set"; "on" again within 30 s: "not sent: repeated too soon" |
| Burner cleaning on during pellet loading | the same, with checks | refused, nothing sent |
| Pellet loading on, then off, with the "Burner cleaning" wait | the same, with checks | "confirmed" both ways; "Burner cleaning" stayed off; no gap, so the wait did not come into play |
| Unknown firmware, a build with `FIRMWARE_CODES` set to `000000_00` (test 15) | the same | no board info or clock at boot; "E001=22 not sent: unknown controller firmware". Back on the real list: "E001=22 confirmed" |
| Thermostat presets PL2, none, then PL5 (test 17) | the same, with checks | "E600=2 confirmed", "F001=0 confirmed: already set"; "F001=1 confirmed"; "E600=5 confirmed", "F001=0 confirmed" |
| "Reset service time", then the hours and "Service interval" back (test 18) | the same, with checks | "D005=0 confirmed", "Operating hours" unchanged; "D005=8560 confirmed"; "Service interval" 2100 → 2200 → 2100, "confirmed" both ways |
| One step and back, stove off: target temperature (`E001`), room fan level (`E601`), combustion air offset (`E615`+`E616`), room thermostat (`F003`) | the same, with checks | "confirmed" each way |
| Clock write, `send_board_info_to_stove: 'true'` | the same, with checks | the stove confirms it (`01 43 13 0A`); the panel's clock does not follow it |
| Install, stove off: the clock line at boot | the same, with checks | "clock write <date and time> confirmed", then the line of the clock registers |
| Pellet loading on, then off 0.35 s later, stove off | the same, with checks | the off was sent, not "already set"; "D100=1 not confirmed by the stove" and "D100=0 confirmed" 10 s after the "on" |
| Burner cleaning on, then off 0.40 s later, stove off | the same, with checks | the off was sent; "D104=1 not confirmed by the stove", "D104=0 confirmed" |
| Burner cleaning on 0.22 s after pellet loading on, stove off | the same, with checks | "D104=1 not sent: pellet loading or burner cleaning is on", then "D100=1 confirmed" |
| The other run's off during a run, stove off | the same, with checks | burner cleaning off during pellet loading, and pellet loading off during burner cleaning: "confirmed: already set" |
| The wait before "Burner cleaning" shows on, with the feeder bit off before the run ended | the same, with checks | "Burner cleaning" stayed off |

Each entity that writes, from the rows above:

| Entity | Code | Written live by this board |
| --- | --- | --- |
| Stove | `F000` | yes, start and stop |
| Thermostat | `F000`, `E001`, `E600`, `F001`, `E601` | presets only (test 17); heat, off, target and fan modes from the thermostat: no |
| Stove mode | `F001` | yes, through the presets |
| Target temperature | `E001` | yes |
| Power level | `E600` | yes, through the presets |
| Room fan level | `E601` | yes |
| Combustion air offset | `E615`+`E616` | yes |
| Pellet recipe | `E617`+`E618` | yes |
| Hours since service | `D005` | yes |
| Reset service time | `D005` = 0 | yes |
| Service interval | `C101` | yes |
| Room thermostat | `F003` | yes |
| Eco stop | `F004` | yes |
| Pellet loading | `D100` | yes |
| Burner cleaning | `D104` | yes |
| Clear alarm | `D012` = 0 | yes, without checks |

## Not tested

- **Writes no entity sends.** The chrono programs (`Z311` to `Z426`), `D004` and the other writable codes of the
  table are built from recorded frames (of a Ceza Wi-Fi board writing them) and have not run on hardware with this
  board. Every code an entity writes has run, and the clock and the board info.
- Live tests not run yet: 7 (the rate limit on a real start; run for pellet loading and burner cleaning), 9 (the
  thermostat's action while extinguishing), 10 (the refused start with an alarm), 11 and 12 ("Clear alarm", with
  and without an alarm), 13 (f) (a run asked for with the stove burning), 14 (room thermostat off after an eco
  stop), 16 (the thermostat's order), 19 and 20 (a stove start during a motor run, a motor run after a stove
  start).
- A stove start refused during a motor run, "Clear alarm" sending nothing during one, and a motor run refused while
  "Stove" reads on or within 30 s of a stove start.
- Every start-type command refused for 10 s after a motor-run start went out, also across a link loss; a
  start-type command refused when the alarm or the stove state was read more than 1.5 s before; "Eco stop" off and
  "Room thermostat" off refused like a stove start.
- "Stove" off and the thermostat's off while the stove does not answer the reads of its readings, and a command the
  board took just before those reads went unread.
- "Burner cleaning" staying off while a pellet loading "on" of the board waits, and for 5 s after.
- A motor-run stop asked for while its own start waits and the stove is not off.
- A pellet loading or burner cleaning "on" with a lost, late or broken answer, or an exception.
- A whole burn, from the start to the end of the shutdown.
- The M5Stack Atom Lite on its own Grove port (the pins of `boards/m5stack-atom-lite.yaml`), and the plain ESP32
  board on a stove.
- Power from the stove through a step-down converter, and a 3.3 V to 5 V level shifter in place of the resistors.
- Any other stove, and any stove that heats water. Its codes are in the table, read from a stove with no water
  circuit.
- The M5StickC Plus backlight switch-off, and the LED of both M5Stack boards while the stove does not answer.
- Not decoded: the board info state value, the chrono state byte (`01 43 13 02`), the byte after the six chrono
  records, and the firmware codes `D001`, `D003`, `D010`.

## Table rows not proven

Every row of the register table was seen changing with its code, or is the one register that fits the code's
value and limits, except these:

- Fits by value or time, not proven: `C000`, `C007`, `C100`, `D153`, `D161` to `D164`, `D400`, `D409`, `D510`,
  `E209`, `H011`, `H031`, `H111`, `H131`, `H211`, `H231`, `H311`, `H331`, `H411`, `H431`, `L111`, `L131`, `L211`,
  `L231`, `L311`, `L331`, `L411`, `L431`, `L511`, `L531`, `L611`, `L631`, `P111`, `P131`, `P211`, `P231`, `P311`,
  `P331`, `P411`, `P431`, `P511`, `P531`, `P611`, `P631`, `P711`, `P731`, `P811`, `P831`.
- A group of codes fits a group of registers, and the order inside the group is assumed: `C010`, `C030`, `C036`,
  `C037`, `D155`, `D156`, `E160`, `E161`, `E201` to `E203`, `E303`, `E304`, `E308`, `E312`, `E324` to `E328`,
  `E333`, `E334`, `E602` to `E604`, `E608`, `E615` to `E618`.

## Sources

What the docs and comments call "Ceza's tables", "Ceza's manual", "the manual", "the sibling insert's manual" and
the code names:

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
- The two step percents of the pellet recipe and the combustion air offset (100/30, 100/60): no source recorded.
- `entity_category: config` and actions aimed at an area, a device or a floor: Home Assistant's source, 2026.11.3.
- The time platforms other than the example's: ESPHome's source, 2026.11.3.
- The native API's 5 connections and 60 s login timeout, and the time taken from any client that logged in:
  ESPHome's source, 2026.11.3.
- The ESPHome Device Builder's login: ESPHome's add-on `DOCS.md` and `config.yaml` (add-on 2026.12.0), and the
  Device Builder's `README.md` and `docs/THREAT_MODEL.md`.

Facts in the other pages taken from these documents:

| Fact | Source |
| --- | --- |
| With the room thermostat off, the stove does not keep eco stop on; the same for manual mode | Ceza's technical manual, p15 |
| With "Room thermostat" on, automatic mode follows the thermostat terminal's contact | Ceza's technical manual, p13 |
| The panel stops pellet loading and burner cleaning with esc or On/Off | Ceza's technical manual, p25-26 |
| That the controller refuses a start while in alarm, or a motor run while it burns: not checked on the stove; where to check it | Ceza, "Operation of CEZA Ph2 control board" |
| Fumes temperature over 230 °C is alarm 4; the low limit of alarm 2 is 40 to 45 °C (30 °C in Ceza's `E152`) | the stove maker's manual; Ceza's code list |
| The panel's "Cro" programs: 10 weekly (P01 to P10) or 60 daily on a whole-hour grid | the sibling insert's manual, section 11.3.9 and annex 26.2 |
| The panel's date, time and weekday are on its main screen with the stove off | the sibling insert's manual, section 11.3.1 |
