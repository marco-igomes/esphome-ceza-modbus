# Entities

What `stoves/air-pellet-insert.yaml` shows to a client on the native API, such as Home Assistant.

| Kind | Entities |
| --- | --- |
| Thermostat | off / heat (manual) / auto, target temperature, fan mode, presets PL1 to PL5 |
| Sensors | room temperature, fumes temperature, fumes extractor speed and target speed, pellet consumption, pellet feeder ratio, room fan speed, combustion airflow, operating hours, hours since and until service, current on time, combustion air offset and pellet recipe as percent |
| State | stove state, logic state code, execution state code, alarm code, alarm message, stove alarm, service due |
| Numbers | target temperature, power level, room fan level, combustion air offset, pellet recipe, hours since service, service interval |
| Switches | stove, eco stop, room thermostat, pellet loading, burner cleaning |
| Other | stove mode (manual / automatic), clear alarm, reset service time |
| Diagnostics | stove connected, request count, failed request count, command count, last command result, dump stove statuses |

## Good to know before you press things

- **Clear alarm starts the stove.** After an alarm is cleared the stove lights again by itself.
- **Eco stop with the room thermostat on stops the fire at once** when nothing is wired to the stove's
  thermostat terminal.
- Setting a target temperature on the thermostat switches the stove to automatic mode. Choosing a preset
  switches it to manual mode.
- Pellet loading and burner cleaning start only with the stove off.
- "Stove last command result" says how each command ended: `confirmed`, or why not.
- Most commands have not run on a real stove yet: see [What is tested](tested.md).
