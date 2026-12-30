# Live tests

Run tests 1 to 6, 8, 12 and 13 (a) to (e) yourself, on a real stove, with the stove cold. The others start or stop
the stove, need it burning, wait for an alarm, change the presets or the service count, cut the Wi-Fi, or need a
clone of this repository or a restart button: they are for maintainers.

Before you start:

- Keep the stove cold and off, unless a test says otherwise. A test that starts or stops the stove, or needs it
  burning, says so in its first line.
- Keep the stove's panel within reach.
- Keep the log open.
- After the board starts, after the link comes back, and when the board gets a valid answer 3 s or more after it
  sent the request of the last one, every start-type command is refused for 35 s with "not sent: the stove just
  started answering". Wait that long before a test that sends one.

See [Safety](safety.md) for what the checks refuse and why. See [What is tested](tested.md), a page for
maintainers, for what has already run.

1. Validate and compile the device file. Run `esphome config <file>`, then `esphome compile <file>`. Expect no
   error.
2. Install. Expect these results:
   - "Stove connected" is on within 10 s.
   - "Stove firmware code" and "Stove parameters code" are read.
   - The log shows no write after boot. With `send_board_info: true`, it shows only the board info and
     the clock. It also shows the line `clock write <date and time> confirmed`, with your local date and time.
     The board info line shows only at the log level VERBOSE.
   - On an M5Stack Atom Lite, the device's entities show no light for its LED.
3. Read-only, with the stove off: a start goes out if the board is not read only. Set `read_only: true` and
   install. Check that the log over USB shows `master started, read only`. Only then turn "Stove" on. Expect "not
   sent: the board is set to read only" and no write in the log. Then set `read_only: false` again and install.
4. Link loss: with the stove off, unplug the stove's cable or the answer wire at the ESP32 board, not at J4. Expect
   these results:
   - After 10 s, "Stove connected" is off and "Stove alarm" is unknown.
   - Turn "Stove" on. Expect "not sent: no link to the stove".
   - Plug it back. Expect reads only. With `send_board_info: true`, expect the board info and
     the clock too.
   - On an M5Stack Atom Lite, expect its LED to blink yellow while the stove does not answer. The blink ends
     once the stove answers again.
5. Board power cut, with the stove off: unplug the board, wait, and plug it back. Expect nothing written at boot.
   With `send_board_info: true`, expect only the board info and the clock. With no alarm, as soon as the client
   shows the board again, and less than 35 s after you plugged it back, press "Clear alarm". Expect "not sent: the
   stove just started answering" and nothing written. 35 s later, press it again. Expect "confirmed: already set".
   On an M5Stack Atom Lite, expect its LED to blink blue until Wi-Fi connects, then to stay blue for 30 s, then to
   go off. It may show something else, if your device file says so.
6. No client: disconnect every client of the native API for a few minutes. For example, in Home Assistant, disable
   the device. Expect the stove to go on as it was, and nothing written. With `send_board_info: true`,
   expect only the board info and the clock. A new alarm in that time is the one case that writes: see test 24.
7. This starts the stove, and sends its stop at once. Pick the moment. Rate limit: with the stove off, turn
   "Stove" on. Then turn it off at once. Then turn it on again within 30 s. Expect the second start refused with
   "not sent: repeated too soon". Expect either the first start "confirmed" and the stop sent, landing during
   ignition, or, when the stop came before the start was written, the start "not sent: turned off before it was
   sent" and the stop "confirmed: already set". On `480611_06`, a stop that lands during ignition does not end
   it: the stove goes on with its ignition, shows "on" 8 to 9 min after the start, and only then shuts down. It
   reads "off" 10 to 20 min later.
8. Paired write: change "Pellet recipe" by one step. Expect one write and "confirmed". Change it back.
9. This stops a burning stove. Extinguishing: with the stove burning, turn it off. Expect the thermostat's action to show "fan" until the stove is off.
10. Refused start with an alarm: while the stove shows an alarm, turn "Stove" on and set the thermostat to heat.
    Expect "not sent: alarm present, clear it first" for both, and no `F000` = 1 write in the log. Run this test
    the first time the stove shows an alarm by itself. Do not cause an alarm. Until then, the unit tests cover the
    refusal.
11. "Clear alarm" with an alarm: before you press it, note `F000` ("Stove" on or off). With
    `allow_stove_to_stay_on_during_alarm: false`, the default, expect "Stove" off after the board's stop (test 24).
    Press "Clear alarm" once. Expect "D012=0 confirmed", the alarm gone, and no `F000` write in the log after the
    press. On `480611_06`, with "Stove" on, expect the stove to relight by itself; with "Stove" off, expect it to
    stay off. On another stove, note whether it relit. Run this test the first time the stove shows an alarm by
    itself. Do not cause an alarm.
12. "Clear alarm" with no alarm: with the stove off, press it. Expect "D012=0 confirmed: already set" and nothing
    written.
13. This runs the pellet feeder and the fumes extractor, with the stove off. See
    [Pellet loading and burner cleaning](safety.md#pellet-loading-and-burner-cleaning). Pellet loading and burner
    cleaning: leave 30 s between two "on" commands of the same switch that were sent. A sooner one ends "not sent:
    repeated too soon". An "on" that was refused does not count. Within 10 s after a run's "on" went out, any other
    start ends "not sent: pellet loading or burner cleaning is on".
    - (a) Turn pellet loading on, then off. Expect "confirmed" both ways, and "Burner cleaning" off while the run
      ends.
    - (b) Turn burner cleaning on, then off. Expect "confirmed" both ways. Turn it off again. Expect "confirmed:
      already set".
    - (c) 30 s after the "on" of (b), turn pellet loading on. During the run, turn burner cleaning on. Expect "not
      sent: pellet loading or burner cleaning is on". Turn burner cleaning off. Expect "confirmed: already set"
      and the loading still on. Turn pellet loading off.
    - (d) 30 s after the "on" of (c), turn pellet loading on and off within 1 s. Expect the stop sent, the run
      ended, and "Burner cleaning" off throughout.
    - (e) 30 s after the "on" of (d), turn pellet loading on and burner cleaning on within 1 s. Expect "not sent:
      pellet loading or burner cleaning is on" for burner cleaning. Turn pellet loading off.
    - (f) This needs the stove burning. It starts and stops nothing. Turn one on. Expect "not sent: the stove is
      not off".
14. This stops a burning stove, and the stove may relight. Eco stop: with "Room thermostat" on and nothing wired to the stove's thermostat terminal, turn "Eco stop" on
    while the stove burns. Expect the shutdown to start within a few seconds, and no relight while "Eco stop"
    stays on. Turn "Eco stop" off. Expect "F004=0 confirmed". On `480611_06`, expect the stove to relight within a
    few seconds with no start command. On another stove, note whether it relit. Then wait 30 s and cause another
    eco stop. Turn "Room thermostat" off. For 10 min after that, log the logic state (`D006`) and the stove state
    (`D009`) every 10 s, and note whether the stove relights.
15. Unknown firmware: the firmware code check is on when `allow_unknown_firmware` is `false`. For this test only,
    use a clone of this repository, and name its `components` folder in `external_components:` with `type: local`.
    See [Setup](setup.md#where-the-code-comes-from). The table file is
    `components/ceza_modbus/ceza-ph2-registers.h`. Set `FIRMWARE_CODES` in it to a code no stove has, such
    as `000000_00`. Install. Move "Target temperature" one step. Expect "not sent:
    unknown controller firmware" and no write in the log, not even the board info and the clock. Then put the file
    back and install again.
16. This starts the stove. Pick the moment. Thermostat heat with a target in one call: with the stove off, send one
    climate call that sets the target and the mode heat together. For example, in Home Assistant, call
    `climate.set_temperature` with `temperature:` and `hvac_mode: heat`. Expect the target written before the start,
    both "confirmed". Then turn "Stove" off. Wait until "Stove state" reads off before test 17. On `480611_06`
    that stop lands during ignition, so the wait is 20 to 30 min: see test 7.
17. Thermostat presets: pick PL2. Expect `E600` = 2, then `F001` = 0, both "confirmed". Pick none. Expect
    `F001` = 1.
18. Service: note "Hours since service" and "Operating hours" (`D004`). Press "Reset service time". Expect
    `D005=0 confirmed` and "Operating hours" unchanged. Write the noted value back with the number "Hours since
    service". Expect "confirmed". Then move "Service interval" one step and back. Expect "confirmed" both ways.
19. A start that is not refused here lights the stove. Pick the moment. It also runs the pellet feeder and the
    fumes extractor: see [Pellet loading and burner cleaning](safety.md#pellet-loading-and-burner-cleaning). Stove
    start during a run: with the stove off, turn burner cleaning on. Wait 10 s after its "on", so the refusal
    comes from the run that shows. Then turn "Stove" on and set the thermostat to heat. Expect "not sent: pellet
    loading or burner cleaning is on" for each, no command taken in the log, and the cleaning still on. Turn burner
    cleaning off. Do the same during pellet loading.
20. This starts the stove. Pick the moment. Run after a stove start: with the stove off, turn "Stove" on. Within
    30 s, turn pellet loading on, then burner cleaning on. Expect "not sent: the stove is turned on or was just
    turned on" for both. Once "Stove state" left "off", expect "not sent: the stove is not off" instead. On
    `480611_06` "Stove state" leaves "off" about 2 s after the start, so expect the second text; the eco stop below
    checks the first. Expect no command taken in the log. It fits the start of test 7. Do this with test 14 as
    well. Once the eco stop put the fire out and "Stove state" reads "off" with "Stove" still on, turn pellet
    loading on. Expect "not sent: the stove is turned on or was just turned on".
21. Wi-Fi drop, M5Stack Atom Lite, stove off: cut the board's Wi-Fi for a minute. For example, block it in your
    router. Then let it back. Expect its LED to blink blue while Wi-Fi is down, then to stay blue for 30 s, then to
    go off. It may show something else, if your device file says so. Expect the stove to go on as it was.
22. Limits at boot, stove off: press "Restart". Expect the log line "stove limits read <n> ms after boot" with
    `<n>` under 10000, "Limits from stove" on, and "Stove limits" the line of your stove. "Restart" is ESPHome's
    restart button. The examples do not have it: for tests 22 and 23, add it as one more item of the `button:`
    list your device file already has:

    ```yaml
    button:
      # the items already there, then:
      - platform: restart
        name: Restart
    ```

23. Limits read late, stove off: unplug the stove's cable or the answer wire at the ESP32 board, not at J4. Then
    unplug the board and plug it back. Plug the cable or the wire back after 10 s. Expect "the stove gave no limits
    in 10 s", then "stove limits read after the boot wait: restarting once so every client gets the entities", one
    restart, and the limits read at the next boot. Do it again with "Restart" in place of the power cut:
    expect "restart the board to get the thermostat and the numbers" and no restart. Do it again with a flash over
    USB in place of the power cut, and note which of the two you get.
24. The board's stop at a new alarm, with `allow_stove_to_stay_on_during_alarm: false`: run this test the first
    time the stove shows an alarm by itself while "Stove" is on. Do not cause an alarm. Expect, in the log,
    `command F000=0 from alarm: taken`, then `command F000=0 confirmed (from alarm)`, within about 2 s of the
    alarm. Expect "Stove" and the thermostat off, "Stove alarm" on, and the stove state failure. Then watch what
    only the stove can show: note "Fumes extractor speed" while "Fumes temperature" is still high. An extractor
    that stops with the fumes still hot is the result that says no: note the times, and set the option `true`,
    with the stove cold, before the next fire. Then run tests 10 and 11. Until the first alarm, the unit tests and
    the integration tests cover the stop.
