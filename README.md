# pihome-sensor-node

Firmware for an ESP32 with a PIR motion sensor and a DHT11 temperature and humidity
sensor. It pushes readings to [pihome-hub](https://github.com/DGPRoman/pihome-hub), and
only when something changed: motion the moment it starts or stops, temperature and
humidity when they move.

## Hardware

| Part | ESP32 pin | Notes |
|---|---|---|
| DHT11 data | GPIO4 | the module has its own pull-up |
| PIR output (OUT) | GPIO27 | high while motion is seen; pulled down in firmware so an unplugged sensor reads "no motion" |

Board: a classic ESP32 DevKit (ESP32-D0WD-V3, 4 MB flash, CP210x USB bridge). Pins are
in [`main/board.h`](main/board.h).

## Build and flash

ESP-IDF 5.5.5, run from the official docker image so nothing needs installing:

```bash
docker run --rm --device /dev/ttyUSB0 -v $PWD:/p -w /p espressif/idf:v5.5.5 \
    idf.py -p /dev/ttyUSB0 build flash
```

## Setup

Copy the sample and fill in Wi-Fi, the hub address and the sensor key:

```bash
cp env.sample .env
```

`.env` is git-ignored. Its values are compiled into the firmware, so build and flash
after every change. The build output then holds them too, so don't share `build/`.

The same settings can also be changed without rebuilding, from the serial console
(115200 baud). Values saved there are kept in NVS and override `.env`:

```text
sensor> wifi "My network" "wifi password"
sensor> hub https://hub.example.net
sensor> key <the hub's PIHOME_SENSOR_API_KEY>
sensor> device sensor-node
sensor> restart
```

`forget` clears what was saved from the console, so the `.env` values apply again.
`status` shows the settings (the key only as set or not), the latest readings and how
the last push went. `heartbeat <seconds>` changes the longest silence (default 300). Until Wi-Fi, hub and key are all set the device only logs its readings.

On the hub, the device id has to be listed in `config/sensors.yaml`, or every push is
refused with 404:

```yaml
devices:
  - id: sensor-node
    label: "Motion and climate sensor"
    # about 2.5 times HEARTBEAT_S, so one lost heartbeat is not "stale"
    stale_after_seconds: 720
```

## What is sent

`POST {hub}/v1/sensors/{device}/readings` with `X-API-Key: <sensor key>`, always the
whole state: `{"motion": false, "temperature": 22.6, "humidity": 38.0}`. It goes out
when:

| What | When |
|---|---|
| motion starts or stops | at once |
| motion continues | every 30 s while it lasts, so a rule's hold keeps the light on |
| temperature or humidity moves by 0.5 or more | at most once a minute (read every 10 s) |
| nothing changed | every `HEARTBEAT_S` (default 300 s), so the hub can tell a quiet room from a dead sensor, and has the state again after it restarts |

A push the hub did not accept is retried, 5 s after the first failure and doubling to
a minute, until it is; a new motion change goes out at once whatever the backoff. The
HTTPS connection is kept open between pushes: a fresh TLS handshake costs the ESP32
3-4 s, a reused connection under 200 ms.

The hub answers 202. In the log, 401 means a wrong key, 404 a device id the hub does
not know, and 422 a value outside the hub's plausible range.

The DHT11 resolves 1 °C and 1 % humidity and is accurate to about ±2 °C and ±5 %.

## License

MIT
