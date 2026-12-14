# Setup

Wire the board first: [Wiring](wiring.md).

## Install

1. Copy this folder into your ESPHome config folder as `ceza-modbus/`.
2. Copy `examples/fireplace.yaml` beside that folder and change, in the copy:
   - `ceza_modbus_path: ceza-modbus`
   - the two `!include` lines, to `ceza-modbus/stoves/…` and `ceza-modbus/boards/…`
   - the board line, to your board
3. Put your Wi-Fi name, Wi-Fi password and an API key in your `secrets.yaml`.
   `examples/secrets.example.yaml` lists the keys.
4. Keep `stove_read_only: 'true'` and install.

Your config folder then holds:

```
your ESPHome config folder
  ├── fireplace.yaml       your device file, from examples/fireplace.yaml
  ├── secrets.yaml
  └── ceza-modbus/         this folder
```

## The first start

1. Watch the log. "Stove connected" turns on when the stove answers.
2. If it stays off: check ground, then swap the two data wires. See [Wiring](wiring.md).
3. Compare the readings with the stove's own panel: state, room temperature, target temperature, power
   level.
4. Press "Dump stove statuses". The log then lists every code of the table with the value your stove holds.
5. Only when the readings are right, set `stove_read_only: 'false'` and install again.

## Settings of a device file

| Substitution | Default | Meaning |
| --- | --- | --- |
| `ceza_modbus_path` | `ceza-modbus` | This folder, from the device file's folder |
| `timezone` | `Etc/UTC` | Sets the local time sent to the stove's clock |
| `stove_read_only` | `'false'` | `'true'`: nothing is ever written to the stove |
| `stove_sends_board_info` | `'true'` | `'false'`: the board's network values and the clock are not sent |
| `stove_uart_tx_pin`, `stove_uart_rx_pin` | set by the board file | The pin that sends and the pin that receives |

## What the board sends to the stove

With `stove_read_only: 'true'`: only reads.

Otherwise, like a Ceza Wi-Fi board:

- When the stove starts answering, and every 15 minutes: its IP address, Wi-Fi name, Wi-Fi signal, the clock,
  and one state value. `stove_sends_board_info: 'false'` turns this off.
- A command, when you change a control in Home Assistant.

A restart of the board sends no command. Switches and the thermostat do not restore a saved state.
