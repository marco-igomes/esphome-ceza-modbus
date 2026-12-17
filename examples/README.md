# Examples

| File | What it is |
| --- | --- |
| `fireplace.yaml` | A device file. It holds one stove file, one board file and the Wi-Fi settings. It also holds the native API with its key, for any ESPHome client, and the clock from internet time servers. |
| `secrets.example.yaml` | The keys that `fireplace.yaml` reads from your `secrets.yaml`. Placeholder text stands in for the values. |

The example uses the M5Stack Atom Lite board. For another board, see [Setup, Install](../docs/setup.md#install).

The example starts with `stove_read_only: "true"`, so the board only reads. See [Setup](../docs/setup.md) for how to
install it and when to turn writes on.
