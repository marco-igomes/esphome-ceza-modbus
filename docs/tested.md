# What is tested

This page is for a maintainer. It says how each fact is known. Everything here was measured on one stove. See
[What was measured](measured.md) for that stove and for what has not run on a real stove. See
[Live tests](live-tests.md) for the tests to run on yours.

## On a computer

| What | How it is known |
| --- | --- |
| Frames and checksums | unit tests against recorded frames |
| The master's pacing, its waiting writes and late answers | unit tests |
| The table's shape, and the value of every code of the table | unit tests; replay of the recorded poll rounds of the stove (fire on, alarm, off) |
| Every kind of command with its safety rules, and the thermostat's commands | unit tests |
| The firmware compiles | CI validates and builds each example device file on two ESPHome versions: the oldest the component allows, and the current release, which `tests/requirements.txt` names. Compile the code you install first: see test 1 in [Live tests](live-tests.md). |
| The component's options and refusals | `make -C tests config-tests`, which runs ESPHome itself on copies of the component: some of the component's refusals (the first lines of `tests/config/component-config-tests.py` list them), the seven limit keys of v0.1.0 refused, no thermostat list in the build, and a build with a made-up table file |
| What the thermostat shows, and a second table file | unit tests: the thermostat's mode, target, fan, preset and action from the values read; the master and the stove on a made-up table |
| The component with ESPHome itself: the hub, the entities and ESPHome's scheduler | `make -C tests integration-tests`, which builds the component for ESPHome's host platform with a fake stove on its UART and drives each program through the native API: every entity's values, ranges and commands, the boot wait for the stove's limits and the restart after late limits, a link loss, the board info and the clock, bytes on the line with no request out, "Stove" off once at each new alarm (and nothing sent with `allow_stove_to_stay_on_during_alarm: true`), and each command's result published in the next loop (a control build that publishes it in the same loop must fail the test). CI runs them on the oldest ESPHome the component allows and on the current release. The lines only an ESP32 build compiles (Wi-Fi, NVS, the reset reason) do not run there |

See [How it works](how-it-works.md#tests) for what each test program covers and what the tests of the board's loop
timing show.

## On a real stove

Every row is from one M5Stack Atom Lite and the stove's controller firmware `480611_06`, joined through the three
resistors of [Wiring](wiring.md), with the board on USB power.

| What | Result |
| --- | --- |
| Reading, stove off | about 530 requests in one minute, none failed |
| Reading, stove burning | 40 minutes: about 21,500 requests, 4 failed |
| Target temperature, one degree up and back | the stove accepts both, the read-back confirms both, the stove's display shows the new value |
| Start | the stove accepts the command and reaches "on"; reading goes on meanwhile |
| Stop, stove burning | the stove accepts the command and the read-back confirms it |
| Clear alarm (`D012` = 0), alarm 5 | "confirmed"; no start from the board; the stove relights by itself |
| Room thermostat on (`F003` = 1), stove burning | "confirmed" |
| Eco stop on (`F004` = 1), room thermostat off | "not kept by the stove" |
| Eco stop on (`F004` = 1), room thermostat on, nothing on the thermostat terminal | "confirmed" |
| Eco stop off (`F004` = 0) after an eco stop, "Stove" on throughout | "confirmed"; no start command from the board |
| Room thermostat off (`F003` = 0) after an eco stop, eco stop on, "Stove" on throughout | "confirmed"; "Stove state" igniting 2.1 s later; no start command from the board |
| Eco stop on a burning stove, on the `ceza_modbus` component v0.2.1 (test 14): the thermostat's preset none, "Room thermostat" on, nothing on the thermostat terminal, then "Eco stop" on | "F001=1 confirmed", "F003=1 confirmed", "F004=1 confirmed"; "Stove state" extinguishing 2.4 s later and off 9 min 33 s after that; "Stove" stays on; no relight in the 11 min 16 s "Eco stop" is on |
| Pellet loading on, 14 s after an eco stop brings "Stove state" to off, "Stove" on, on the `ceza_modbus` component v0.2.1 (test 20) | "D100=1 not sent: the stove is turned on or was just turned on"; nothing written |
| The thermostat's preset PL1 (`F001` = 0) after an eco stop, "Stove state" off, "Stove" and "Eco stop" on, on the `ceza_modbus` component v0.2.1 | "E600=1 confirmed: already set", then "F001=0 confirmed"; "Eco stop" stays on; no relight in the 72 s until "Eco stop" off |
| "Eco stop" off (`F004` = 0) after an eco stop, "Stove state" off, "Stove" on, "Stove mode" manual, on the `ceza_modbus` component v0.2.1 (test 14) | "F004=0 confirmed"; "Stove state" igniting 2.5 s later, with no start command from the board. "Current on time" ends at the off of the eco stop and restarts at this relight |
| Stop (`F000` = 0) at logic state 12, igniting | "confirmed" |
| Stop (`F000` = 0) at logic state 13, igniting, 46 s after the start, on the `ceza_modbus` component v0.2.0 | "F000=0 confirmed"; "Stove state" extinguishing 2 s later, but the stove goes on with its ignition: "on" 7 min 34 s after the stop, extinguishing 1 s after that, off 11 min 28 s later. The same at three stops at logic state 12 (Home Assistant's history) |
| Stop (`F000` = 0) from the thermostat's off, alarm 2, state failure, on the `ceza_modbus` component v0.1.0 | "confirmed"; the thermostat and "Stove" off; the alarm and the failure state stay |
| The board's stop at a new alarm (`allow_stove_to_stay_on_during_alarm: false`): alarm 5 (fumes pressure switch) on a burning stove, fumes at 152 °C, on the `ceza_modbus` component v0.2.1 (test 24) | "command F000=0 from alarm: taken", then "F000=0 confirmed (from alarm)" 0.2 s later; "Stove" and the thermostat off, "Stove state" failure. "Fumes extractor speed" from about 1600 rpm to about 2750 rpm in 5 s, and it stays there; fumes at 108 °C 3 min later |
| "Stove" on during alarm 5, "Stove" off (test 10) | "F000=1 not sent: alarm present, clear it first"; nothing written; "Stove" stays off |
| "Clear alarm" during alarm 5, "Stove" off, fumes at 93 °C, 6 min after the alarm (test 11) | "D012=0 confirmed"; "Stove alarm" off 0.1 s later; no start from the board; "Stove" stays off; "Stove state" extinguishing 1 s later; the fumes extractor goes on at about 2750 rpm |
| A whole burn, on the `ceza_modbus` component v0.1.0: the thermostat's heat with the stove off, then fan mode 1, then its off 8 h 42 min later | "F000=1 confirmed", then "E601=1 confirmed"; "Stove state" igniting 2 s after the heat, on 9 min later; "F000=0 confirmed"; extinguishing 2 s after the off, off 18 min later |
| A whole burn, on the `ceza_modbus` component v0.2.0: the thermostat's heat with the stove off, then "Stove" off 2 h 27 min later | "E001=21 confirmed", then "F000=1 confirmed"; "Stove state" igniting 2 s after the heat, on 9 min 33 s later; "F000=0 confirmed"; extinguishing 2 s after the off, off 18 min later. "Stove connected" stays on, no board restart, no warning in its log. "Current on time" 2.7425 h (2 h 44 min 33 s), from the ignition to the off |
| Room thermostat off (`F003` = 0), stove off | "confirmed" |
| Pellet loading on, then off (`D100` = 1, `D100` = 0), stove off | "confirmed" both ways |
| Board restart, stove burning | no command at boot |
| OTA reflash of the same firmware, stove burning | no command at boot |
| Target changed on the stove's panel, 22 → 21 °C, stove off | the board reads 21, and the automatic mode the panel sets with it, and writes nothing back |
| Install, stove off (test 2) | "Stove connected" on, the firmware code read, no command; with `send_board_info: true` only the board info written |
| Install, stove off and cold, with `send_board_info: true`, on the `ceza_modbus` component v0.2.0 (test 2) | "Stove connected" on and the firmware and parameters codes read 8.3 s after the board leaves for its restart; the log at INFO: "clock write <date and time> confirmed", in local time, and no command. The board info line shows only at VERBOSE |
| Read only, stove off (test 3) | nothing written at boot; "F000=1 not sent: the board is set to read only" |
| Read only, stove off and its mains cut, `examples/m5stack-atom-lite.yaml` with only its names and API key changed, on the `ceza_modbus` component v0.2.0 (test 3) | "F000=1 not sent: the board is set to read only" |
| Link loss, stove off: the stove's cable out of the board for about 1 min (test 4) | "Stove alarm" unknown after 5 s, "Stove connected" off after 10 s; "F000=1 not sent: no link to the stove". Plugged back: reads, the clock, no command |
| Link loss, stove off and cold: the stove's mains cut, on the `ceza_modbus` component v0.2.0 (test 4) | "Stove alarm" unknown about 4 s and "Stove connected" off 9 to 10 s after Home Assistant shows the mains off; "F000=1 not sent: no link to the stove". Mains back on: "Stove connected" on about 4 s later |
| The LED of the M5Stack Atom Lite with the example's LED script: link loss, stove off, on the `ceza_modbus` component v0.2.1 (test 4) | blinks yellow while the stove does not answer; Home Assistant shows no light for it |
| Link loss, the stove's mains off: the stove's cable out of the board for about 7 s, then back, on the `ceza_modbus` component v0.2.1 | cable out: no request sent, "<n> bytes on the line with no request out". Cable back: every request "no answer". "Stove connected" stays off |
| Board power cut, stove off, about 3 min (test 5) | back on: "Stove connected" on, the clock written, no command |
| The LED of the M5Stack Atom Lite with the example's LED script: board power cut, the stove's mains off, on the `ceza_modbus` component v0.2.1 (test 5) | blinks blue, then stays blue, then blinks yellow |
| The LED of the M5Stack Atom Lite with the example's LED script: Wi-Fi drop, the board blocked on Wi-Fi for 61 s, stove off, on the `ceza_modbus` component v0.2.1 (test 21) | blinks blue while Wi-Fi is down, then stays blue once it is back. Wi-Fi back 6 s after the block ends; no restart; the log at INFO has no other write than "clock write <date and time> confirmed" |
| The LED of the M5Stack Atom Lite with the example's LED script: after its blue 30 s, with Wi-Fi up and the stove answering, stove off, on the `ceza_modbus` component v0.2.1 | off |
| "Restart", stove burning, no alarm, on the `ceza_modbus` component v0.2.0: "Clear alarm" 15 s after the stove starts answering, then 7 min later (test 5) | "D012=0 not sent: the stove just started answering", then "D012=0 confirmed: already set"; with `send_board_info: true` only the board info written |
| "Restart", stove off, then within 10 s of the stove answering: "Eco stop" off, "Room thermostat" off, "Stove mode" manual and the thermostat's preset PL1, on the `ceza_modbus` component v0.2.0 | "F004=0", "F003=0" and "F001=0" (twice) "not sent: the stove just started answering", 6.6 to 9.7 s after it starts answering; the preset's "E600=1", before its "F001=0": "confirmed: already set". The same four about 40 s later: each "confirmed: already set" |
| "Restart", stove off, on the `ceza_modbus` component v0.2.1: "Clear alarm" 16.9 s after the stove starts answering, then 51 s after it (test 5) | "D012=0 not sent: the stove just started answering (answering for 16.9 s)", then "D012=0 confirmed: already set"; the log at INFO has no other write than "clock write <date and time> confirmed" |
| The stove's mains cut for 14 s, stove off and cold, then "Clear alarm" 0.4 s after the stove answers again, and 40 s later, on the `ceza_modbus` component v0.2.0 | "D012=0 not sent: the stove just started answering", then "D012=0 confirmed: already set" |
| No client on the native API: the device disabled in Home Assistant for about 3 min, stove off (test 6) | nothing written |
| No client on the native API: the integration entry disabled in Home Assistant for 3 min 13 s, stove off, on the `ceza_modbus` component v0.2.0 (test 6) | the board logs "waiting for client connection" until Home Assistant is back; nothing written |
| Pellet recipe one step and back, `E617`+`E618` (test 8) | one write each way, both "confirmed" |
| Pellet recipe one step and back, `E617`+`E618`, stove off, on the `ceza_modbus` component v0.2.0 (test 8) | one write each way: "E617+E618=-7 confirmed", then "E617+E618=-8 confirmed" |
| Stop (`F000` = 0) from the thermostat's off, stove burning, on the `ceza_modbus` component v0.2.0 (test 9) | "confirmed"; the thermostat's action "fan" for the 18 min "Stove state" read extinguishing, then off |
| "Stove" off 35 s after a stop from the thermostat's off, stove extinguishing, on the `ceza_modbus` component v0.2.0 | "F000=0 confirmed: already set" |
| "Clear alarm" with no alarm, stove off, on the `ceza_modbus` component v0.2.0 (test 12) | "D012=0 confirmed: already set"; nothing written |
| An automation that presses "Clear alarm" again on each of its results ("Stove last command result" `on_value`, no `delay`): one press, no alarm, stove off and cold, on the `ceza_modbus` component v0.2.0 | "D012=0 confirmed: already set" six times in the log, then the board restarts about 1 s after the press; nothing written; back on the API 8 s later, and no restart after that |
| An automation that presses "Clear alarm" again on each "D012=0 confirmed: already set", up to 1000 presses: one press, no alarm, stove off and cold, on the `ceza_modbus` component v0.2.1 | "D012=0 confirmed: already set" 223 times in 2.2 s, about 100 a second; nothing written. The next press: "D012=0 not sent: the stove's state is not read yet (read 1.6 s ago: D012)", which ends the automation. No board restart |
| Pellet loading and burner cleaning on, then off, stove off (test 13) | "confirmed" both ways for each; "off" while not running: "confirmed: already set"; "on" again within 30 s: "not sent: repeated too soon" |
| Burner cleaning on during pellet loading | refused, nothing sent |
| Pellet loading on, then off, with the "Burner cleaning" wait | "confirmed" both ways; "Burner cleaning" stays off; no gap, so the wait does not come into play |
| Pellet loading and burner cleaning, stove off and cold, on the `ceza_modbus` component v0.2.0 (test 13, (a) to (e)) | each "on" and "off" "confirmed"; burner cleaning off again: "confirmed: already set"; burner cleaning on during pellet loading, and 0.41 s after a loading "on": "not sent: pellet loading or burner cleaning is on", and the loading goes on; burner cleaning off during the loading: "confirmed: already set"; a loading "off" 0.38 s after its "on": "D100=1 not confirmed by the stove", then "D100=0 confirmed"; "Burner cleaning" off through every loading |
| Pellet loading on, stove burning, on the `ceza_modbus` component v0.2.0 (test 13 (f)) | "D100=1 not sent: the stove is not off" |
| Unknown firmware, a build with `FIRMWARE_CODES` set to `000000_00` (test 15) | no board info or clock at boot; "E001=22 not sent: unknown controller firmware". Back on the real list: "E001=22 confirmed" |
| Thermostat heat with a target in one call, 21 → 22 °C, stove off and cold, on the `ceza_modbus` component v0.2.0 (test 16) | "E001=22 confirmed", then "F000=1 confirmed" 0.2 s later; "Stove state" igniting 2.1 s after that |
| Thermostat heat with a target in one call, 22 → 21 °C, 10 s after "Stove state" reads off at the end of a shutdown, fumes 64 °C, on the `ceza_modbus` component v0.2.0 | "E001=21 confirmed", then "F000=1 confirmed" 0.2 s later; igniting 2.1 s after that; "on" 9 min 34 s after the call |
| Thermostat presets PL2, none, then PL5 (test 17), on an older build that does not refuse `F001` = 0 like a stove start | "E600=2 confirmed", "F001=0 confirmed: already set"; "F001=1 confirmed"; "E600=5 confirmed", "F001=0 confirmed" |
| Thermostat presets PL2, none, then PL1, stove off, on the `ceza_modbus` component v0.2.0 (test 17) | "E600=2 confirmed", "F001=0 confirmed: already set"; "F001=1 confirmed"; "E600=1 confirmed", "F001=0 confirmed"; "Stove" and "Stove state" stay off |
| "Reset service time", then the hours and "Service interval" back (test 18) | "D005=0 confirmed", "Operating hours" unchanged; "D005=8560 confirmed"; "Service interval" 2100 → 2200 → 2100, "confirmed" both ways |
| "Reset service time", then the hours and "Service interval" back, stove off, on the `ceza_modbus` component v0.2.0 (test 18) | "D005=0 confirmed", "Operating hours" unchanged; "D005=8687 confirmed"; "C101=2200 confirmed", then "C101=2100 confirmed" |
| "Stove" on and the thermostat's heat 12 s after a burner cleaning "on", then the same during pellet loading, stove off and cold, on the `ceza_modbus` component v0.2.0 (test 19) | "F000=1 not sent: pellet loading or burner cleaning is on" for each; no command taken in the log; each run goes on |
| Pellet loading on and burner cleaning on, twice each, 2.6 to 9.2 s after a confirmed stove start, on the `ceza_modbus` component v0.2.0 (test 20) | "not sent: the stove is not off" for each: "Stove state" leaves "off" 2.1 s after the start. "Not sent: the stove is turned on or was just turned on" does not come into play |
| "Clear alarm" with no alarm during a pellet loading run, stove off and cold, on the `ceza_modbus` component v0.2.1 | "D012=0 confirmed: already set"; nothing written; the loading goes on |
| "Eco stop" off, "Room thermostat" off and "Stove mode" manual 4.0 to 5.2 s after a pellet loading "on", with the run already ended, stove off and cold, on the `ceza_modbus` component v0.2.1 | "F004=0", "F003=0" and "F001=0" "not sent: pellet loading or burner cleaning is on"; none taken in the log. 15 s after the "on": "F004=0 confirmed: already set" |
| "Stove" on (`F000` = 1) 3.9 s after a burner cleaning "on", with "Burner cleaning" off 0.9 s after that "on", "Stove state" off, on the `ceza_modbus` component v0.2.1 | "F000=1 not sent: pellet loading or burner cleaning is on"; not taken in the log; "Stove" and "Stove state" stay off. 10 s after the "on": "D104=1 not confirmed by the stove", then "D104=0 confirmed" |
| "Restart", stove off, on the `ceza_modbus` component v0.2.0 (test 22) | the native API back 7.2 s after the restart; "Limits from stove" on; "Stove limits" "power levels 1 to 5, room fan levels 1 to 5 and automatic, target 5 to 40 °C, combustion air offset -10 to 10, pellet recipe -10 to 10, service interval 0 to 50000 h"; with `send_board_info: true` only the board info written. The line "stove limits read <n> ms after boot" comes before Wi-Fi, so the log over Wi-Fi does not have it |
| Limits read late, `examples/m5stack-atom-lite.yaml` on the Atom Lite's own Grove port: the board's power on with the stove's mains off, the mains on 12 min later, on the `ceza_modbus` component v0.2.0 (test 23, the power cut) | one restart under 1 s after the stove first answers; the native API back 7.3 s later, with the thermostat and "Limits from stove" on |
| Limits read late: the board's power on with the stove's mains off, the mains on 7 min later, on the `ceza_modbus` component v0.2.1 (test 23, the power cut) | "the stove answers", then "stove limits read after the boot wait: restarting once so every client gets the entities" 1.8 s later; one restart; the native API back 7.4 s later, "Limits from stove" on |
| Limits read late: "Restart" with the stove's mains off, the mains on 27 s later, on the `ceza_modbus` component v0.2.0 (test 23, "Restart") | "stove limits read after the boot wait: restart the board to get the thermostat and the numbers", and no restart; 25 s after the link, no thermostat and "Limits from stove" off. Both come with a second "Restart" |
| One step and back, stove off: target temperature (`E001`), room fan level (`E601`), combustion air offset (`E615`+`E616`), room thermostat (`F003`) | "confirmed" each way |
| One step and back, stove off, on the `ceza_modbus` component v0.2.1: the thermostat's fan mode (`E601`), "Room fan level" (`E601`), "Combustion air offset" (`E615`+`E616`), "Stove mode" (`F001`) and "Room thermostat" (`F003`) | "confirmed" each way, 0.1 to 0.3 s after the board takes the command; "Stove" and "Stove state" stay off |
| "Log stove values", stove off, on the `ceza_modbus` component v0.2.1 | "values of the Ph2 table, 544 codes; controller firmware 480611_06", 544 "value" lines and "values end" 3.0 s later; nothing written. ESPHome warns twice in that time: "ceza_modbus took a long time for an operation" (54 and 66 ms) |
| Clock write, `send_board_info: true` | the stove confirms it (`01 43 13 0A`); the panel's clock does not follow it; the clock at `0x0070` and `0x0071` follows neither this write nor the panel |
| Install, stove off: the clock line at boot | "clock write <date and time> confirmed", then the line of the clock registers |
| The board's time from `platform: sntp` only, as in the examples, stove off and cold, on the `ceza_modbus` component v0.2.0: an install, then a board restart | sntp sets the time 25 s after Wi-Fi comes up after the install, and at once after the restart, right to the second. The board keeps a valid time across both, so "clock write <date and time> confirmed" comes 1 s after Wi-Fi: before sntp after the install, 1 s after sntp after the restart |
| The board's time from `platform: sntp` only, after a board power cut of about 4 min, stove off and cold, on the `ceza_modbus` component v0.2.1 | "clock write <date and time> confirmed" 28.7 s after Wi-Fi comes up, right to the second; no other write |
| Pellet loading on, then off 0.35 s later, stove off | the off is sent, not "already set"; "D100=1 not confirmed by the stove" and "D100=0 confirmed" 10 s after the "on" |
| Burner cleaning on, then off 0.40 s later, stove off | the off is sent; "D104=1 not confirmed by the stove", "D104=0 confirmed" |
| Burner cleaning on 0.22 s after pellet loading on, stove off | "D104=1 not sent: pellet loading or burner cleaning is on", then "D100=1 confirmed" |
| The other run's off during a run, stove off | burner cleaning off during pellet loading, and pellet loading off during burner cleaning: "confirmed: already set" |
| The wait before "Burner cleaning" shows on, with the feeder bit off before the run ends | "Burner cleaning" stays off |
| "Operating hours" through a day in failure, "Stove" on (Home Assistant's history) | one more hour each hour |
| "Operating hours" in failure after "Stove" off, on the `ceza_modbus` component v0.1.0 (Home Assistant's history) | unchanged until "Stove" on |
| "Service due" in failure, on the `ceza_modbus` component v0.1.0 (Home Assistant's history) | on while "Stove" is on; off 1 s after "Stove" off; on 2 s after "Stove" on |
| "Clear alarm" in failure, "Stove" on (Home Assistant's history) | "Stove state" off, then igniting 3 s after the press; "Stove" stays on |
| "Clear alarm" in failure, "Stove" off, on the `ceza_modbus` component v0.1.0 (Home Assistant's history) | "Stove state" off; igniting only after "Stove" on |
| "Current on time" at the end of a run that reads extinguishing, then off, on the `ceza_modbus` component v0.2.0 | 0.3294 h (19 min 46 s), the time to the last read of the stove burning; kept until the next start sets it to 0 |
| "Current on time" through a whole burn, on the `ceza_modbus` component v0.2.1: the thermostat's heat with the stove off, its off 31 min 55 s later | it restarts at the first read of igniting and counts through igniting (9 min 34 s), on and extinguishing (12 min 3 s); 0.7328 h (43 min 58 s) at off, the time from the first read of igniting to the last read of extinguishing; kept after that. The log: "on time started" at the first read of igniting, "on time ended" at off |
| "Current on time" after "Clear alarm" with "Stove" off, on the `ceza_modbus` component v0.2.1: alarm 5 on a stove burning for 3 h 51 min, the board's stop, then the clear 39 s later, fumes at 128 °C | 3.8564 h (3 h 51 min 23 s) at the alarm, the time from the first read of igniting; the same through the 15 min 18 s of extinguishing after the clear, and at off. The log: "on time ended" at the first read of failure, and no "on time started" after the clear |

## Table rows not proven

Every row of the register table changes with its code on the stove, or is the one register that fits the code's
value and limits, except these:

- These fit by value or time, but are not proven: `C000`, `C007`, `C100`, `D153`, `D161` to `D164`, `D400`, `D409`, `D510`,
  `E209`, `H011`, `H031`, `H111`, `H131`, `H211`, `H231`, `H311`, `H331`, `H411`, `H431`, `L111`, `L131`, `L211`,
  `L231`, `L311`, `L331`, `L411`, `L431`, `L511`, `L531`, `L611`, `L631`, `P111`, `P131`, `P211`, `P231`, `P311`,
  `P331`, `P411`, `P431`, `P511`, `P531`, `P611`, `P631`, `P711`, `P731`, `P811`, `P831`.
- Each group of codes below fits a group of registers. The order inside the group is assumed: `C010`, `C030`, `C036`,
  `C037`, `D155`, `D156`, `E160`, `E161`, `E201` to `E203`, `E303`, `E304`, `E308`, `E312`, `E324` to `E328`,
  `E333`, `E334`, `E602` to `E604`, `E608`, `E615` to `E618`.

## Writes and values not proven

- Writes no entity sends: the chrono programs (`Z311` to `Z426`), `D004` and the other writable codes of the table
  are built from recorded frames. A Ceza Wi-Fi board wrote those frames. They have not run on hardware with this
  board. Every code an entity writes has run (the rows of [On a real stove](#on-a-real-stove)). So have the clock
  and the board info.
- What the input registers `0x006E`, `0x006F` and `0x0072` hold. The board logs them after a clock write.
- "Combustion airflow" (`D154`) has no documented unit: cubic feet per minute is a best guess.
- The low limit of alarm 2 (no flame) is 30 °C in Ceza's `E152`. The manual says 40 to 45 °C.
- Not decoded:
  - the board info state value;
  - the chrono state byte (`01 43 13 02`);
  - the byte after the six chrono records;
  - the firmware codes `D001`, `D003` and `D010`.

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
- Home Assistant removes an entity the board hides at boot from the device, and puts it back with its id and
  settings: Home Assistant's source. Not tested live.
- The first boot after a flash over the air follows a restart by software: ESPHome's source.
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
| A stop that lands during ignition: the stove ends its ignition, and only then shuts down | the manual, section 15 ("Bloqueado Encendido/OFF"); also a row of [On a real stove](#on-a-real-stove) |
