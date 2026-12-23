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
| Ceza Wi-Fi board it had | `ECSWCZ102V3` |

The firmware code (`D002`) says where the controller keeps each value. The parameters code (`D011`) says which
factory values it holds.

- A stove that reads the same two codes may keep every value in the same place.
- A stove with other codes may keep some values elsewhere. Start read-only and compare each reading with the
  stove's panel.

## Not tested

- **The `ceza_modbus` component on a stove.** The rows of [What is tested](tested.md#on-a-real-stove) ran on a
  build with the same C++ checks, and YAML packages to list the entities. The component's entities, its thermostat
  updates and its hub loops have run on a computer and in builds only.
- The thermostat's heat, off, target and fan modes. Of the thermostat, only its presets ran (test 17), on an older build of this code that did not refuse `F001` = 0 like a stove start.
- A whole burn, from the start to the end of the shutdown.
- The M5Stack Atom Lite on its own Grove port (the pins of `examples/m5stack-atom-lite.yaml`).
- The plain ESP32 board on a stove.
- Any other stove, and any stove that heats water. Its codes are in the table, but they were read from a stove
  with no water circuit.
- Power from the stove through a step-down converter.
- A 3.3 V to 5 V level shifter in place of the resistors.
- The LED of the M5Stack Atom Lite while Wi-Fi is down or the stove does not answer. Also that a client shows no
  light for it.
- The board's time from `platform: sntp`, as the example gives it. Every clock row of
  [What is tested](tested.md#on-a-real-stove) ran with Home Assistant's time.
- The live tests that no row of [What is tested](tested.md#on-a-real-stove) names. See
  [Live tests](live-tests.md). Also part (f) of test 13, which asks for a run with the stove burning.
- Some of the start checks and stops of [Safety](safety.md). The list is below.

### Not tested, in detail

- **Writes no entity sends.** The chrono programs (`Z311` to `Z426`), `D004` and the other writable codes of the
  table are built from recorded frames. A Ceza Wi-Fi board wrote those frames. They have not run on hardware with
  this board. Every code an entity writes has run (the rows of [What is tested](tested.md#on-a-real-stove)). So have
  the clock and the board info.
- What the input registers `0x006E`, `0x006F` and `0x0072` hold. They were logged after a clock write.
- "Clear alarm" sending nothing during a motor run.
- Every start-type command refused for 10 s after a motor-run start went out, also across a link loss.
- A start-type command refused when the alarm or the stove state is too old (1.5 s). See
  [Safety](safety.md#the-start-checks).
- "Eco stop" off and "Room thermostat" off refused like a stove start.
- "Stove mode" manual and a preset (`PL1` up to `PL<n>`) refused like a stove start, since each sends `F001` = 0. Also the
  relight of a stove after an eco stop that this command may cause.
- "Current on time" ending at the last read of the stove burning, when the stove then reads off or failure, or the time
  is not valid.
- "Stove" off and the thermostat's off while the stove does not answer the reads of its readings. Also a command
  the board took just before those reads went unread.
- "Burner cleaning" staying off while a pellet loading "on" of the board waits, and for 5 s after.
- A motor-run stop asked for while its own start waits and the stove is not off.
- A pellet loading or burner cleaning "on" with a lost, late or broken answer, or an exception.
- `esphome clean-all` removing the cached copies of the token (see
  [How it works](how-it-works.md#build-from-a-private-repository)), on 2026.11.3.
- Not decoded:
  - the board info state value;
  - the chrono state byte (`01 43 13 02`);
  - the byte after the six chrono records;
  - the firmware codes `D001`, `D003` and `D010`.
