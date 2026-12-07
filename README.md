# pihome-sensor-node

Firmware for an ESP32 with a PIR motion sensor and a DHT11 temperature and humidity
sensor. It pushes readings to [pihome-hub](https://github.com/DGPRoman/pihome-hub):
motion the moment it changes, temperature and humidity once a minute.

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
the last push went. `interval <seconds>` changes how often temperature is sent
(default 60). Until Wi-Fi, hub and key are all set the device only logs its readings.

On the hub, the device id has to be listed in `config/sensors.yaml`, or every push is
refused with 404:

```yaml
devices:
  - id: sensor-node
    label: "Motion and climate sensor"
    stale_after_seconds: 300
```

## What is sent

`POST {hub}/v1/sensors/{device}/readings` with `X-API-Key: <sensor key>`:

- on a motion change: `{"motion": true}` or `{"motion": false}`
- every interval: `{"motion": false, "temperature": 22.6, "humidity": 38.0}`

The hub answers 202. In the log, 401 means a wrong key, 404 a device id the hub does
not know, and 422 a value outside the hub's plausible range.

The DHT11 resolves 1 °C and 1 % humidity and is accurate to about ±2 °C and ±5 %.

## License

MIT
