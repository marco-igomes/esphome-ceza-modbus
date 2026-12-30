# What was measured

This page is for the person who installs and uses the firmware. It says which stove the firmware was measured on,
and what has not run on a real stove. See [Live tests](live-tests.md) for the tests to run on yours. See
[What is tested](tested.md), a page for maintainers, for how each fact is known.

## The stove it was measured on

Compare your stove with this list before you trust a register. A register is a numbered memory cell in the
controller.

| | |
| --- | --- |
| Kind | air pellet insert: it heats room air and has no water circuit |
| Power | 9 kW |
| Power levels | 5, and an automatic mode that follows a target temperature |
| Room fan | one, with 5 levels and an automatic level: `E601` runs from 1 to 6, and 6 is automatic |
| What the stove measures | room temperature, fumes temperature, fumes extractor speed, combustion airflow |
| Firmware code, `D002` | `480611_06` |
| Parameters code, `D011` | `30300001` |
| Controller board | label `FSECZ110P0`; the print on the board ends in `Z110V1` |
| Adapter board in the stove | label `FSECZ051P0`, print `ECSWMZ051V4`: a THERM. terminal, an RJ socket and a four-pin header, J4 |
| Voltages at J4, from ground, with the stove plugged in and off and its Ceza Wi-Fi board connected | power 25 to 25.9 V, requests 4.6 to 4.9 V, answers 1 to 2.6 V (a meter shows an average while answers pass) |
| Ceza Wi-Fi board it had | `ECSWCZ102V3` |

The firmware code (`D002`) says where the controller keeps each value. The parameters code (`D011`) says which
factory values it holds.

- A stove that reads the same two codes may keep every value in the same place.
- A stove with other codes may keep some values elsewhere. Start read-only and compare each reading with the
  stove's panel.

## Not tested

- **Most of the `ceza_modbus` component on a stove.** Of the rows of [What is tested](tested.md#on-a-real-stove),
  only the rows that name the component ran on it. The others ran on a build with the same C++ checks, and YAML
  packages to list the entities.
- The plain ESP32 board on a stove.
- Any other stove, and any stove that heats water. Its codes are in the table, but they were read from a stove
  with no water circuit.
- Power from the stove through a step-down converter.
- A 3.3 V to 5 V level shifter in place of the resistors.
- The voltages at J4 with nothing connected to it.
- The LED of the M5Stack Atom Lite while Wi-Fi is down or the stove does not answer. Also that a client shows no
  light for it.
- The live tests that no row of [What is tested](tested.md#on-a-real-stove) names. See
  [Live tests](live-tests.md).
- Some of the start checks and stops of [Safety](safety.md). The list is below.

### Not tested, in detail

- The board's "Stove" off at a new alarm (`allow_stove_to_stay_on_during_alarm: false`), at any alarm but alarm 5
  (fumes pressure switch). At alarm 5 it ran once: see [What is tested](tested.md#on-a-real-stove). The first
  alarm on your stove is the test: see [Live tests](live-tests.md), test 24.
- "Clear alarm" refused during a motor run. That needs an alarm while a run is on, and the board starts no run
  during an alarm. With no alarm the press ended "confirmed: already set" during a pellet loading run: see
  [What is tested](tested.md#on-a-real-stove).
- Every start-type command refused for 35 s after the stove started answering, also when the board gets a valid
  answer 3 s or more after it sent the request of the last one. On a stove, only these were refused: after the
  board starts, "Clear alarm" (test 5), "Eco stop" off, "Room thermostat" off, "Stove mode" manual and a preset;
  after a link loss, "Clear alarm".
- A start-type command dropped at its turn when the stove started answering again after it was asked for, or 2.5 s
  after the request of the stove's last valid answer went out.
- A stove start and "Clear alarm" refused while the stove state (`D009`) is none of its five values.
- A stop taken while 8 other commands wait, and "Stove" off sent however long it waited for its turn.
- Every start-type command refused for 10 s after a motor-run start went out, also across a link loss. On a
  stove, only these were refused once the run no longer showed: "Eco stop" off, "Room thermostat" off and "Stove
  mode" manual. Not tested: "Stove" on, a start of the other run, and any of them across a link loss.
- A start-type command refused when the alarm or the stove state is too old (1.5 s). See
  [Safety](safety.md#the-start-checks).
- The relight of a stove after an eco stop that "Stove mode" manual or a preset (`PL1` up to `PL<n>`) may cause,
  since each sends `F001` = 0.
- "Current on time" ending at the last read of the stove burning, when the time is then not valid.
- "Stove" off and the thermostat's off while the stove does not answer the reads of its readings. Also a command
  the board took just before those reads went unread.
- "Burner cleaning" staying off while a pellet loading "on" of the board waits, and for 5 s after.
- A motor-run stop asked for while its own start waits and the stove is not off.
- A pellet loading or burner cleaning "on" with a lost, late or broken answer, or an exception.

The writes no entity sends and the values not decoded are in
[What is tested](tested.md#writes-and-values-not-proven).
