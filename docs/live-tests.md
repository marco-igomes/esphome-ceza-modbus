# Live tests

For the person who installs it. Run them yourself, on a real stove: the stove cold and off unless a test says
otherwise, its panel in reach, the log open. What the checks refuse and why: [Safety](safety.md). What has run:
[What is tested](tested.md).

1. Validate and compile the device file (`esphome config <file>`, then `esphome compile <file>`). Expect no
   error.
2. Install. Expect "Stove connected" on within 10 s, "Stove firmware code" and "Stove parameters code" read, and
   no write in the log after boot (with `send_board_info_to_stove: "true"`: only the board info and the clock, and
   the line `clock write <date and time> confirmed` with your local date and time). On an M5Stack Atom Lite,
   expect no light for its LED among the device's entities.
3. Read-only: set `stove_read_only: "true"`, install, turn "Stove" on. Expect "not sent: the board is set to
   read only" and no write in the log. Set it back.
4. Link loss: stove off, unplug the answer wire. Expect after 10 s "Stove connected" off and "Stove alarm"
   unknown. Turn "Stove" on: expect "not sent: no link to the stove". Plug back: expect reads only (and the board
   info and the clock with `send_board_info_to_stove: "true"`). On an M5Stack Atom Lite expect its LED to blink
   yellow while the stove does not answer, and the blink to end once it answers again.
5. Board power cut, stove off: unplug the board, wait, plug back. Expect nothing written at boot (with
   `send_board_info_to_stove: "true"`: only the board info and the clock). On an M5Stack Atom Lite expect its LED
   to blink blue until Wi-Fi connects, then blue for 30 s, then off, or what your device file shows.
6. No client: disconnect every client of the native API for a few minutes (in Home Assistant: disable the
   device). Expect the stove to go on as it was, and nothing written (with `send_board_info_to_stove: "true"`: only the board info and the clock).
7. Rate limit: stove off; turn "Stove" on, then off at once, then on again within 30 s. Expect the second start
   refused, "not sent: repeated too soon", and the stop sent. This is a real start, and its stop lands during
   ignition: pick the moment.
8. Paired write: change "Pellet recipe" by one step. Expect one write and "confirmed". Change it back.
9. Extinguishing: turn the stove off. Expect the thermostat's action "cooling" until it is off.
10. Refused start with an alarm: while the stove shows an alarm, turn "Stove" on and set the thermostat to heat.
    Expect "not sent: alarm present, clear it first" for both, and no write in the log. Run it the first time the
    stove shows an alarm by itself; do not cause one. The unit tests cover the refusal until then.
11. "Clear alarm" with an alarm: before the press, note `F000` ("Stove" on or off). Press it once. Expect
    "D012=0 confirmed", the alarm gone, and no `F000` write in the log. On `480611_06` expect the stove to relight
    by itself; on another stove note whether it relit. Run it the first time the stove shows an alarm by itself;
    do not cause one.
12. "Clear alarm" with no alarm: stove off, press it. Expect "D012=0 confirmed: already set" and nothing written.
13. Pellet loading and burner cleaning, stove off. Leave 30 s between two "on" of the same switch that were sent:
    a sooner one ends "not sent: repeated too soon". An "on" that was refused does not count. Within 10 s after
    a run's "on" went out, any other start ends "not sent: pellet loading or burner cleaning is on".
    - (a) Turn pellet loading on, then off. Expect "confirmed" both ways, and "Burner cleaning" off while the run
      ends.
    - (b) Turn burner cleaning on, then off. Expect "confirmed" both ways. Turn it off again: expect "confirmed:
      already set".
    - (c) 30 s after the "on" of (b), turn pellet loading on. During the run turn burner cleaning on: expect "not
      sent: pellet loading or burner cleaning is on". Turn burner cleaning off: expect "confirmed: already set"
      and the loading still on. Turn pellet loading off.
    - (d) 30 s after the "on" of (c), turn pellet loading on and off within 1 s: expect the stop sent, the run
      ended, and "Burner cleaning" off throughout.
    - (e) 30 s after the "on" of (d), turn pellet loading on and burner cleaning on within 1 s: expect "not sent:
      pellet loading or burner cleaning is on" for burner cleaning. Turn pellet loading off.
    - (f) With the stove burning, turn one on: expect "not sent: the stove is not off".
14. Eco stop: with "Room thermostat" on and nothing wired to the stove's thermostat terminal, turn "Eco stop" on
    while it burns. Expect the shutdown to start within a few seconds, and no relight while "Eco stop" stays on.
    Turn "Eco stop" off: expect "F004=0 confirmed". On `480611_06` expect the stove to relight within a few
    seconds with no start command; on another stove note whether it relit. Then, 30 s later, after another eco
    stop: turn "Room thermostat" off, log the logic state (`D006`) and the stove state (`D009`) every 10 s for
    10 min after it, and note whether it relights.
15. Unknown firmware: it runs on any stove, with `stove_allow_unknown_firmware: "false"`. For this test only, set
    `FIRMWARE_CODES` in your table file (`tables/ceza-ph2-registers.h` on a Ph2 controller) to a code no stove
    has, such as `000000_00`, and install. Move "Target temperature" one step. Expect "not sent: unknown controller
    firmware" and no write in the log, not even the board info and the clock. Then put the file back and install
    again.
16. Thermostat heat with a target in one call: stove off, send one climate call that sets the target and mode heat
    together (in Home Assistant: `climate.set_temperature` with `temperature:` and `hvac_mode: heat`). Expect the
    target written before the start, both "confirmed".
17. Thermostat presets: pick PL2. Expect `E600` = 2, then `F001` = 0, both "confirmed". Pick none. Expect
    `F001` = 1.
18. Service: note "Hours since service" and "Operating hours" (`D004`). Press "Reset service time": expect
    `D005=0 confirmed` and "Operating hours" unchanged. Write the noted value back with the number "Hours since
    service": expect "confirmed". Then move "Service interval" one step and back: expect "confirmed" both ways.
19. Stove start during a run: stove off, turn burner cleaning on. Wait 10 s after its "on", so the refusal comes
    from the run that shows, then turn "Stove" on and set the thermostat to heat. Expect "not sent: pellet
    loading or burner cleaning is on" for each, no command taken in the log, and the cleaning still on. Turn
    burner cleaning off. Do the same during pellet loading. A start that is not refused here lights the stove:
    pick the moment.
20. Run after a stove start: stove off, turn "Stove" on. Within 30 s turn pellet loading on, then burner cleaning
    on. Expect "not sent: the stove is turned on or was just turned on" for both, or "not sent: the stove is not
    off" once "Stove state" left "off", and no command taken in the log. This is a real start: pick the moment;
    it fits the start of test 7. With test 14, once the eco stop put the fire out and "Stove state" reads "off"
    with "Stove" still on, turn pellet loading on: expect "not sent: the stove is turned on or was just turned
    on".
21. Wi-Fi drop, M5Stack Atom Lite, stove off: cut the board's Wi-Fi for a minute (for example, block it in your
    router), then let it back. Expect its LED to blink blue while Wi-Fi is down, then blue for 30 s, then off, or
    what your device file shows. Expect the stove to go on as it was.
