# Wiring

The stove's Ceza Wi-Fi board hangs on four wires. The ESP32 board uses three of them: the power wire stays
unconnected. **Unplug the Ceza Wi-Fi board first:** two boards cannot both ask on the same wires.

## The four wires

| Wire | Carries | Colour on the Wi-Fi board's cable | Pin of the adapter's header J4 |
| --- | --- | --- | --- |
| Power | about 25 V DC | black | 1, at the outer edge |
| Requests | board → stove, 5 V logic | grey | 2 |
| Answers | stove → board, 5 V logic | blue | 3 |
| Ground | ground | yellow | 4, next to the RJ socket |

The colours and pins are those of the measured stove. Check each wire with a meter before you connect
anything: another stove can differ. With nothing connected, ground to power reads about 25 V, and each data
wire reads about 5 V.

The link is plain 5 V serial (19200 baud, 8 data bits, no parity, 1 stop bit). It is **not** RS-485: do not
use an RS-485 adapter. No parity is the stove's own setting; the Modbus serial standard's default is even
parity, so a generic Modbus tool needs it changed.

## The circuit

An ESP32 pin works at 3.3 V and the stove at 5 V, so three resistors sit in between.

```
stove                              board
answers  (5 V) ──[1 kΩ]──┬────────▶ receive pin
                         └─[2 kΩ]── ground
requests (5 V) ◀──[1 kΩ]─────────── send pin
ground         ──────────────────── GND
power  (25 V)      not connected: USB powers the board
```

- **Three resistors.** 1 kΩ in series on each data wire, and 2 kΩ from the receive pin to ground (two 1 kΩ
  in series also do).
- **Keep the 1 kΩ on the requests wire:** the stove pulls that wire up to 5 V itself, so the board only has to
  pull it low.
- **Ground is always connected**, also when USB powers the board.
- **Never connect the 25 V wire to the board.** A board takes 5 V at most.
- A 3.3 V ↔ 5 V level shifter in place of the resistors should also work. It is not tested.

## The cable, for a board with a Grove port

A Grove cable cut in two, with the three resistors soldered in. It plugs into the adapter's header J4, so
the stove's own cable stays whole.

<img src="images/cable-j4-to-grove.svg" alt="The cable from the adapter's J4 header to the board's Grove port" width="640">

| Grove wire | Goes to | In the wire |
| --- | --- | --- |
| Black | J4 pin 4, ground | nothing |
| White | J4 pin 3, answers | 1 kΩ, then 2 kΩ to the black wire on the Grove side |
| Yellow | J4 pin 2, requests | 1 kΩ |
| Red | nothing | cut short and insulated |

- **A Grove cable's colours are not the stove's.** On the measured stove's own cable black is 25 V and
  yellow is ground; on a Grove cable black is ground and yellow is a data wire. Connect by what each wire
  carries, never by colour.
- **If the stove does not answer**, check ground first, then swap white and yellow at J4: another
  adapter board may have its pins in another order.

## The pins of each board

| Board | Board file | Port | Sends on (yellow) | Receives on (white) | While the stove does not answer |
| --- | --- | --- | --- | --- | --- |
| M5Stack Atom Lite | `boards/m5stack-atom-lite.yaml` | Grove | G26 | G32 | its LED shows Wi-Fi and the stove link |
| M5Stack Atom Lite on an Atomic PortABC base | the same | Port C | G22 | G19 | the same |
| Plain ESP32 development board | `boards/esp32-devkit.yaml` | pins | GPIO17 | GPIO16 | nothing shows on the board |

The LED of the M5Stack Atom Lite:

| The LED | Means |
| --- | --- |
| blinks blue | no Wi-Fi; the stove link is not shown |
| blue, steady | Wi-Fi has just connected, for 30 s; the stove link is not shown |
| blinks yellow | the stove does not answer |
| off | Wi-Fi is up and the stove answers. A device file may show something else here |

No client sees the LED or turns it on or off: the board file marks it `internal`.

Every board also has a "Stove connected" entity. Another board is a file of a few lines:
[Add a board](how-it-works.md#add-a-board).

A board file sets the pins of the first port listed for its board. For another port, set the two pins in
your device file:

```yaml
substitutions:
  stove_uart_tx_pin: GPIO22
  stove_uart_rx_pin: GPIO19
```

## Power from the stove

USB is the simple way, and the only one tested. To power the board from the stove, put a step-down converter
from the 25 V wire to the board's 5 V input, rated for at least 30 V in. **Never power the board from USB
and from the stove at the same time.**
