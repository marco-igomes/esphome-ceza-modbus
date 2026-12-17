# Examples

| File | What it is |
| --- | --- |
| `fireplace.yaml` | A device file: one stove file, one board file, Wi-Fi, the native API with its key for a client such as Home Assistant, and the clock from Home Assistant |
| `secrets.example.yaml` | The keys `fireplace.yaml` reads from your `secrets.yaml`, with placeholder text in place of values |

The example names the M5Stack Atom Lite. For another board, move the `#` in the `packages` block of
`fireplace.yaml` and remove its `board_led` line.

It starts with `stove_read_only: "true"`: the board only reads. How to install it and when to turn writes
on: [Setup](../docs/setup.md).
