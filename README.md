# tuya_cloud — Tuya cloud for ESPHome devices

An ESPHome external component that makes an ESP32 running ESPHome **also a Tuya
cloud device**, using Tuya's C SDK [TuyaOpen-Core](https://github.com/tuya/TuyaOpen-Core).
The device can be paired in the **Tuya / Smart Life app**, controlled from it (and from
anything linked to Tuya, such as voice assistants), and updated over the air from the
Tuya IoT platform. It stays a normal ESPHome device: Home Assistant, the web server,
ESPHome OTA and logging keep working.

You keep writing ordinary ESPHome entities and link each one to a Tuya **data point
(DP)**:

| Entity | DP type | App → device | Device → app |
|---|---|---|---|
| `switch` | bool | turns the switch on/off | on every state change |
| `binary_sensor` | bool | ignored (read-only) | on every state change |
| `sensor` | value | ignored (read-only) | on every state change, `round(state × multiply)` |
| `number` | value | sets the number to `value ÷ multiply` | on every state change |
| `select` | enum | selects option *index* | on every state change, as the index |
| `text_sensor` | string | ignored (read-only) | on every state change |

Anything else (lights, covers, fans, raw DPs) is wired with the `on_datapoint`
trigger and the `tuya_cloud.report` action.

## Requirements

- **An ESP32 variant with WiFi** (build-tested: ESP32, ESP32-S3, ESP32-C3), **ESP-IDF framework 5.x**
  (`esp32: framework: type: esp-idf`). Arduino is not supported, and neither is
  ESP-IDF 6: TuyaOpen-Core uses the mbedtls 3 API. ESPHome 2026.11 defaults to
  ESP-IDF 5.5.6; pin `version: 5.5.6` so a future default does not break your build.
- **A Tuya product and one license per device** from the
  [Tuya IoT platform](https://platform.tuya.com/): the product ID (PID) and, per
  device, a `uuid` + `auth_key` pair (TuyaOpen licenses).
- **Memory.** Tuya's own figures for the SDK (ESP32-S3, IoT only): about 137 KiB of
  flash and about 232 KiB of heap at runtime (245 KiB peak). Measured builds of this
  component's test configs (whole firmware, ESPHome 2026.11.1):

  | Chip | Test config | Flash used | Static RAM |
  |---|---|---|---|
  | ESP32 (`esp32dev`) | all features | 956 KiB (53 %) | 50 KiB |
  | ESP32-S3 | all features | 955 KiB (53 %) | 103 KiB |
  | ESP32-C3 | one switch, `ota: false` | 943 KiB (53 %) | 104 KiB |

  (1.75 MiB app partitions; static RAM excludes the heap the SDK allocates at runtime.)

  On chips without PSRAM, combining this with ESPHome Bluetooth (`esp32_ble`,
  `bluetooth_proxy`) can run out of heap, especially during a Tuya OTA (two TLS
  sessions).
- Network access from the device to Tuya's cloud (MQTT/HTTPS over TLS).

## Install

```yaml
external_components:
  - source: github://<owner>/<repo>   # this repository
    components: [tuya_cloud]
```

On the first build the component downloads TuyaOpen-Core (with its submodules) at a
pinned commit into ESPHome's cache.

## Configuration

Complete working files are in [examples/](examples/):
[tuya-cloud-basic.yaml](examples/tuya-cloud-basic.yaml) (one relay) and
[tuya-cloud-full.yaml](examples/tuya-cloud-full.yaml) (every feature).

```yaml
esp32:
  board: esp32-s3-devkitc-1
  framework:
    type: esp-idf
    version: 5.5.6

ota:
  - platform: esphome          # required while tuya_cloud ota is true

tuya_cloud:
  product_id: "abcd1234efgh5678"
  uuid: !secret tuya_uuid
  auth_key: !secret tuya_auth_key
  datapoints:
    - dp_id: 1
      switch: relay
    - dp_id: 6
      sensor: temperature
      multiply: 10
```

### `tuya_cloud:`

| Option | Default | Description |
|---|---|---|
| `product_id` | **required** | Product ID (PID), 1–16 letters/digits. |
| `uuid` | **required** | Device license uuid, up to 25 characters. |
| `auth_key` | **required** | Device license key, exactly 32 characters. Never logged. |
| `software_version` | `esphome: project: version`, else `1.0.0` | Version reported to Tuya, `x.y.z`, up to 10 characters. Tuya OTA only offers firmware with a higher version. |
| `ota` | `true` | Accept firmware updates from the Tuya cloud. Requires an `ota:` block in the config. |
| `log_level` | `INFO` | SDK log level: `NONE`, `ERROR`, `WARN`, `INFO`, `DEBUG`, `VERBOSE`. SDK lines appear under the `tuya_cloud` tag, with anything that looks like a key, token or password cut off. |
| `source` | pinned TuyaOpen-Core commit | `url` and `ref` to build against a different TuyaOpen-Core revision. A 40-character commit is fetched once; a branch or tag name is re-fetched on every build. |
| `datapoints` | — | Entity links, see below. |
| `on_datapoint` | — | Automations for cloud commands, see below. |
| `on_bind_start` | — | Device is not paired; `x` is the bind URL. |
| `on_activated` | — | Pairing succeeded (also on boot when already paired); `x` is the Tuya device id. |
| `on_connected` / `on_disconnected` | — | Cloud MQTT connection up/down. |
| `on_reset` | — | The device was removed from the app (or `tuya_cloud.unbind` ran); it reboots right after. |

### `datapoints:`

Each item has a `dp_id` (1–255, unique) and exactly one of `switch`, `binary_sensor`,
`sensor`, `number`, `select`, `text_sensor` (the id of an existing entity).
`sensor` and `number` also take `multiply` (default `1`): Tuya value DPs are integers
with a fixed scale, so a DP with scale 1 needs `multiply: 10`.

- A cloud command with the wrong type, or an enum index outside the select's options,
  is logged and ignored. After every cloud command the device reports the entity's real
  state back, so the app never keeps showing a value the device did not take.
- If the product rejects a DP (wrong type, or a select with more options than the Tuya
  enum), that DP is logged as rejected and every other DP is still reported.
- Entities without a state yet (and sensor `NaN`) are not reported.
- After every (re)connect the current state of every linked entity is sent, so the app
  is correct even after the device was offline.
- Fast-changing values are coalesced: only the latest value per DP is sent. Use
  ESPHome filters (`delta`, `throttle`) to keep cloud traffic sensible.

### `on_datapoint:` and `tuya_cloud.report`

```yaml
tuya_cloud:
  on_datapoint:
    - dp_id: 22
      type: int        # bool | int | enum | bitmap | string | raw
      then:
        - light.turn_on:
            id: lamp
            brightness: !lambda "return x / 1000.0f;"

light:
  - platform: monochromatic
    id: lamp
    output: lamp_pwm
    on_state:
      - tuya_cloud.report:
          dp_id: 22
          type: int
          value: !lambda "return (int32_t) (id(lamp).current_values.get_brightness() * 1000);"
```

The type of `x` and `value`: `bool` → `bool`, `int` → `int32_t`, `enum` and `bitmap` →
`uint32_t`, `string` → `std::string`, `raw` → `std::vector<uint8_t>` (a static raw
value is a list such as `[0x01, 0x02]`). A DP can have both a link and
`on_datapoint`; the link runs first.

### Status entities, action and condition

```yaml
binary_sensor:
  - platform: tuya_cloud
    type: connected      # connected | activated
    name: Tuya connected

text_sensor:
  - platform: tuya_cloud
    type: status         # bind_url | device_id | status
    name: Tuya status    # unbound, waiting_for_bind, activated, connected, disconnected

button:
  - platform: template
    name: Remove Tuya binding
    on_press:
      - if:
          condition: tuya_cloud.is_connected
          then:
            - tuya_cloud.unbind
```

## Pairing

1. Flash the device. ESPHome connects it to your WiFi as usual.
2. An unpaired device connects to Tuya and logs:
   `Not paired yet. Open this link with the Smart Life / Tuya app to pair: https://smartapp.tuya.com/s/p?p=<PID>&uuid=<UUID>&v=2.0`.
   The same URL is in the `bind_url` text sensor and in `on_bind_start`.
3. Turn that URL into a QR code (any QR generator, or ESPHome's `qr_code` component
   on a display) and scan it with the Smart Life / Tuya app, logged in to the account
   that should own the device.
4. The device reports `activated`, then `connected`. Pairing data is kept in its own
   NVS namespace (`tuya_kv`), so it survives reflashing unless you erase the flash.

Bluetooth pairing and AP (hotspot) pairing are not supported: ESPHome owns WiFi and
Bluetooth.

## Removing a device

Remove it in the app, or run `tuya_cloud.unbind`. The SDK clears its pairing data,
`on_reset` fires and the device reboots, waiting to be paired again. On a device that
is not paired, `tuya_cloud.unbind` only logs a warning.

## Firmware updates from the Tuya cloud

1. Bump the version (`esphome: project: version` or `tuya_cloud: software_version`)
   and build. Upload ESPHome's **`firmware.ota.bin`** (in
   `.esphome/build/<name>/build/`) as a new firmware version of your product on the
   Tuya IoT platform, with the same version number.
2. Push the update to the device from the platform or the app. The device writes it
   through ESPHome's own OTA code (the same partition handling and update lock as
   ESPHome OTA) and reboots when it is complete.
3. A download interrupted by a short network drop resumes where it stopped. If it
   cannot finish (the SDK allows 3 minutes), or the image fails Tuya's checksum (the
   update is abandoned 60 seconds after the last byte), the device keeps running the
   current firmware and ESPHome OTA stays available.

> **Several devices under one product:** a Tuya update is normally pushed to every
> device of the product. Each device's firmware contains its own Tuya license and
> ESPHome identity (name, keys, WiFi), so pushing one device's build to the others
> would give them all its identity. In that case target updates per device ID, or
> update with ESPHome OTA instead.

With `ota: false` the device refuses Tuya firmware updates; do not push updates to it
from the platform.

## Limitations

- ESP-IDF 5.x only (see Requirements).
- No first-class links for lights, fans, covers or climate yet: use `on_datapoint` +
  `tuya_cloud.report`.
- The SDK's background threads run at a higher priority than ESPHome's main loop. On
  single-core chips (C3, C6) the main loop can pause briefly during TLS handshakes.
- The SDK's local (LAN) control service always runs once the device is connected, and
  listens on the local network.
- A few low-level SDK port messages are printed straight to the serial console and do
  not appear in ESPHome logs.
- The SDK reports a Tuya update as finished to the cloud even if the device could not
  apply it. Check the device's logs and firmware version.
- Tuya sub-devices / gateways are not supported.
- **License:** the TuyaOpen-Core repository has no LICENSE file at the pinned commit.
  Check Tuya's terms before you distribute firmware built with it.

## Testing a new device (checklist)

- [ ] Device boots, logs the bind URL, status shows `waiting_for_bind`.
- [ ] Pairing with the app works; status goes to `activated`, then `connected`.
- [ ] Toggling the switch in the app switches the relay; toggling it in Home Assistant
      updates the app.
- [ ] Sensor, number and select values appear in the app; changing number and select
      in the app changes them in Home Assistant.
- [ ] Unplug the router for a minute: status goes `disconnected`, then `connected`, and
      the app shows current values.
- [ ] `tuya_cloud.unbind` / removing in the app reboots into `waiting_for_bind`.
- [ ] A Tuya OTA to a higher version installs and reboots; ESPHome OTA still works
      afterwards. With `logger: level: DEBUG`, check the `tuya_cloud.ota` "Stack
      high-water mark" lines: the SDK's OTA thread has a 4 KB stack.
- [ ] Interrupt WiFi briefly during a Tuya OTA: the log shows "resuming" and the update
      completes.

## Updating TuyaOpen-Core

Set `source: ref:` to a newer commit, rebuild and run the checklist. The component
never patches the SDK; it only wraps the upstream ESP-IDF components.

## Development

```sh
sh tests/run_tests.sh host                       # host C++ unit tests (Docker gcc)
sh tests/run_tests.sh config                     # esphome config fixtures (Docker esphome)
sh tests/run_tests.sh compile tests/compile/esp32s3.yaml
```

Design and plan: [docs/superpowers/](docs/superpowers/).
