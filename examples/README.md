# Examples

| File | What it is |
| --- | --- |
| `m5stack-atom-lite.yaml` | A device file for an M5Stack Atom Lite. It holds the `ceza_modbus:` options, every entity key, the Wi-Fi settings, the native API with its key for any ESPHome client, the clock from internet time servers, and the board's LED code. |
| `esp32-devkit.yaml` | The same device file for a plain ESP32 development board, without the LED. |
| `secrets.example.yaml` | The keys that the device files read from your `secrets.yaml`. Placeholder text stands in for the values. |

The examples start with `read_only: true`, so the board only reads. See [Setup](../docs/setup.md) for how to
install one and when to turn writes on.

- Each example names the component with `type: local` and `path: ../components`. That works inside a clone of this
  repository. In your own device file, use one of the forms in
  [Setup, Where the code comes from](../docs/setup.md#where-the-code-comes-from).
- Each example lists every entity key. Delete the ones you do not want. See
  [Entities](../docs/entities.md#entity-keys).
- For another board, see [Setup, Install](../docs/setup.md#install) and
  [Wiring, The pins of each board](../docs/wiring.md#the-pins-of-each-board).
- To check an example with ESPHome, copy `secrets.example.yaml` to `secrets.yaml` here and fill it in. Then run
  `esphome config examples/m5stack-atom-lite.yaml` from the root of the clone.
