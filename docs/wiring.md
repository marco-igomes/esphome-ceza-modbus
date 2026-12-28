# Wiring

The stove's Ceza Wi-Fi board connects to the stove with four wires. The ESP32 board takes its place on three of
those wires. The fourth wire carries power. Leave it unconnected, unless you power the board from the stove: see
[Power from the stove](#power-from-the-stove).

**Switch the stove off, let it cool, and unplug it from the mains before you touch J4 or connect a wire.** Do this on
every stove, also on one where you can reach J4 while the stove is on. On the measured stove, an insert, J4 can be
reached only after the stove is switched off.

**Then unplug the Ceza Wi-Fi board.** Two boards cannot both ask on the same wires.

The four wires end at J4, a four-pin header of the stove's adapter board. On the measured stove that board is
labelled `FSECZ051P0`: see [What was measured](measured.md#the-stove-it-was-measured-on). The drawing shows J4, and
the cable for a board with a Grove port.

<img src="images/cable-j4-to-grove.svg" alt="The cable from the adapter's J4 header to the board's Grove port" width="640">

## The four wires

| Wire | Carries | Pin of the adapter's header J4 |
| --- | --- | --- |
| Power | about 25 V DC | 1, at the outer edge |
| Requests | board to stove, 5 V logic | 2 |
| Answers | stove to board, 5 V logic | 3 |
| Ground | ground | 4, next to the RJ socket |

The pins are those of the measured stove's adapter board. Another stove can differ. Check each wire with a meter before
you connect anything. Plug the stove in for this check only, do not start it, and touch only the pins of J4 with the
probes. With each probe, touch one pin at a time. Pin 1 carries 25 V: a probe that touches pin 1 and pin 2 together
puts 25 V on the stove's requests input. With nothing connected to J4, measure each pin from ground:

- power: about 25 V
- each data wire: at most about 5 V

Then unplug the stove from the mains again. Connect nothing if the power pin did not read about 25 V, with no minus
sign, or if a data wire read more than about 5 V: the pins of your stove may be in another order. If the readings fit,
build [the circuit](#the-circuit) first. Only then connect its wires to J4.

The readings behind these numbers are in [What was measured](measured.md#the-stove-it-was-measured-on).

The link is plain 5 V serial: 19200 baud, 8 data bits, no parity, 1 stop bit. It is **not** RS-485. Do not use an
RS-485 adapter.

The stove uses no parity. The Modbus serial standard uses even parity by default. A generic Modbus tool needs that
setting changed.

## The circuit

An ESP32 pin works at 3.3 V and the stove works at 5 V. So three resistors sit in between.

```
stove                              board
answers  (5 V) ──[1 kΩ]──┬────────▶ receive pin
                         └─[2 kΩ]── ground
requests (5 V) ◀──[1 kΩ]─────────── send pin
ground         ──────────────────── GND
power  (25 V)      not connected: USB powers the board
```

- **Three resistors.** Put 1 kΩ in series on each data wire. Put 2 kΩ from the receive pin to ground. Two 1 kΩ
  resistors in series also work for the 2 kΩ.
- **Keep the 1 kΩ on the requests wire.** The stove itself pulls that wire up to 5 V. So the board only has to pull
  it low.
- **Always connect ground.** Do this even when USB powers the board.
- **Never connect the 25 V wire to the board.** A board takes 5 V at most.
- A level shifter between 3.3 V and 5 V should also work in place of the resistors. It is not tested.
- On a board with pins and no Grove port, the three wires run from J4 pins 2, 3 and 4 to the board's send pin
  (`tx_pin`), receive pin (`rx_pin`) and GND, with the three resistors placed as the drawing above shows.
- **Plug the stove in last.** Do it when every wire is connected.

## If the stove does not answer

Unplug the stove from the mains before you touch a wire. Check ground first. Then swap the requests and answers wires at
J4. Another adapter board may have its pins in another order.

## The cable, for a board with a Grove port

Use a Grove-to-DuPont cable. Its DuPont ends plug onto the adapter's header J4, and its Grove plug goes into the
board. Solder the three resistors into its wires, as the table below and the drawing at the top of this page show.

| Grove wire | Goes to | In the wire |
| --- | --- | --- |
| Black | J4 pin 4, ground | nothing |
| White | J4 pin 3, answers | 1 kΩ, then 2 kΩ to the black wire on the Grove side |
| Yellow | J4 pin 2, requests | 1 kΩ |
| Red | nothing | 5 V, not used: leave its DuPont end off J4 and insulate it |

- **Go by J4's pin numbers.** The colours in this table are the Grove cable's. Connect each wire to the J4 pin
  that carries its signal. To swap the requests and answers wires, swap white and yellow at J4.

## The pins of each board

The pins are the `tx_pin` and `rx_pin` of the `uart:` block in the device file. The examples set them as below.

| Board | Example file | Port | Sends on (Grove: yellow) | Receives on (Grove: white) | While the stove does not answer |
| --- | --- | --- | --- | --- | --- |
| M5Stack Atom Lite | `examples/m5stack-atom-lite.yaml` | Grove | GPIO26 | GPIO32 | The LED shows Wi-Fi and the stove link. |
| Plain ESP32 development board | `examples/esp32-devkit.yaml` | pins | GPIO17 | GPIO16 | Nothing shows on the board. |

The M5Stack Atom Lite has an LED. This table shows what it means:

| The LED | Means |
| --- | --- |
| blinks blue | There is no Wi-Fi. The LED does not show the stove link. |
| blue, steady | Wi-Fi has just connected. This lasts 30 s. The LED does not show the stove link. |
| blinks yellow | The stove does not answer. |
| off | Wi-Fi is up and the stove answers. A device file may show something else here. |

No client sees the LED or turns it on or off. The example marks it `internal`.

The LED code is in the example device file. To show something else once Wi-Fi is up and the stove answers, change
the step of its script `device_script_show_when_connected`. That script runs its step only in that state. Call it
from your own `on_value`, say, when a change should set the LED again.

Every example lists a "Stove connected" entity. Keep it in your device file: the LED reads it, and so does a client
that needs to know the link is down.

A board that is not listed is a device file of its own. Copy `examples/esp32-devkit.yaml`. Set `esp32: board:` and
the two pins of `uart:`. Pick pins that are free on your board. The component sets no board and no pin.

The example sets the pins of the first port listed for its board. For another port, set the two pins in the
`uart:` block of your device file:

```yaml
uart:
  - tx_pin: GPIO22
    rx_pin: GPIO19
    baud_rate: 19200
    rx_buffer_size: 1024
```

## Power from the stove

USB is the simple way to power the board. It is the only way that was tested.

To power the board from the stove, put a step-down converter between the 25 V wire and the board's 5 V input. The
converter must take at least 30 V in.

**Never power the board from USB and from the stove at the same time.**
