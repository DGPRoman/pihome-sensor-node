# pihome-sensor-node

Firmware for an ESP32 with a PIR motion sensor and a DHT11 temperature and humidity
sensor. It pushes readings to [pihome-hub](https://github.com/DGPRoman/pihome-hub), and
only when something changed: motion the moment it starts or stops, temperature and
humidity when they move. New firmware comes from the hub too, over the air.

## Hardware

| Part | ESP32 pin | Notes |
|---|---|---|
| DHT11 data | GPIO4 | the module has its own pull-up |
| PIR output (OUT) | GPIO27 | high while motion is seen; pulled down in firmware so an unplugged sensor reads "no motion" |
| Blue LED | GPIO2 | on the DevKit itself: lit while motion is seen |

Board: a classic ESP32 DevKit (ESP32-D0WD-V3, 4 MB flash, CP210x USB bridge). Pins are
in [`main/board.h`](main/board.h).

## Build and flash

ESP-IDF 5.5.5, run from the official docker image so nothing needs installing:

```bash
docker run --rm --device /dev/ttyUSB0 -v $PWD:/p -w /p espressif/idf:v5.5.5 \
    idf.py -p /dev/ttyUSB0 build flash
```

`flash` writes the bootloader, the partition table ([`partitions.csv`](partitions.csv):
two 1.875 MB app slots for updates), the OTA data and the app. It leaves the settings
in NVS alone. Use `flash`, not `app-flash`: after an update the device may boot from the
second slot, and only `flash` resets it to the first, where the app is written.

### Once, on a device flashed before over-the-air updates

Firmware from before over-the-air updates used a single-app partition table, which has
no room for an update. Flash once over USB as above, from this version or later; after
that, updates come from the hub. `nvs` stays exactly where the old table had it, so
settings saved from the console are kept. Build this flash from your `.env`: on its
first boot the firmware saves those values into NVS, and release images, which carry
none, then find them there (see below).

## Setup

Copy the sample and fill in Wi-Fi, the hub address and the sensor key:

```bash
cp env.sample .env
```

`.env` is git-ignored. Its values are compiled into the firmware, so build and flash
after every change. The build output then holds them too, so don't share `build/`.

On boot, any `.env` value the device does not have in NVS yet is saved there. Release
images are built without a `.env`, so they carry no settings of their own; this is what
lets a device set up from a local `.env` keep its Wi-Fi, hub and key through updates. A
`.env` value only fills a gap: to change a setting the device already has, use the
console.

The settings can also be changed without rebuilding, from the serial console (115200
baud). Values saved there are kept in NVS and override `.env`:

```text
sensor> wifi "My network" "wifi password"
sensor> hub https://hub.example.net
sensor> key <the hub's PIHOME_SENSOR_API_KEY>
sensor> device sensor-node
sensor> restart
```

`forget` erases every saved setting. After `restart` the device has only what the
running firmware was built with, saved to NVS again: the `.env` values for a local
build, and nothing at all for a release, which then has to be set up from the console.
`status` shows the settings (the key only as set or not), the latest readings, how the
last push went and the firmware (as `version` does). `heartbeat <seconds>` changes the longest silence (default 300). Until Wi-Fi, hub and key are all set the device only logs its readings.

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

Only an `https://` hub gets readings: the key travels in a header, which plain http
would show to anyone on the network.

The hub answers 202. In the log, 401 means a wrong key, 404 a device id the hub does
not know, and 422 a value outside the hub's plausible range.

The DHT11 resolves 1 °C and 1 % humidity and is accurate to about ±2 °C and ±5 %.

## Firmware updates

The device asks the hub for new firmware 3 to 5 minutes after it starts, then every 6
to 6.5 hours (`OTA_*` in [`main/ota.c`](main/ota.c)); `ota` on the console asks now.

```text
GET {hub}/v1/sensors/firmware        X-API-Key: <sensor key>
  200 {"version":"0.2.0","project":"pihome-sensor-node","sha256":"<64 hex>","size":997920}
  404 nothing offered
GET {hub}/v1/sensors/firmware.bin    X-API-Key: <sensor key>
  the image
```

If the project is this one and the version differs from the running one, the image is
downloaded over HTTPS into the other app slot. It must name the same project and
version in its header, be exactly `size` bytes, and what landed in flash must hash to
`sha256`; otherwise it is dropped and the device keeps running what it has. Then it
becomes the boot slot and the device restarts. Updates are only fetched from an
`https://` hub.

The ESP32 has no PSRAM, and two TLS sessions at once may not fit in its heap. So an
update check pauses the reporter: it waits for a push in flight, closes the kept
connection, and readings that change meanwhile go out as soon as the check is done
(after a fresh handshake, 3-4 s). A check takes a few seconds, a download about as long
as 1 MB takes over TLS, and then the device restarts anyway. The log shows the free
heap before the check and after a download; `version` the current and lowest free heap.

`version` shows the running version, its slot, whether it is still on probation, and
how the last update check went.

A local build reports `git describe` (`0.2.0-3-g1a2b3c4-dirty`), so the hub's release
replaces it at the next check. To keep a test build running, don't let the hub offer
anything, or flash it to a device that is not set up for the hub.

### Rollback

A new image boots on probation. It is kept once the hub accepts a report from it (202).
If that has not happened within 5 minutes, or the image crashes or resets before, the
device goes back to the firmware it ran before. So a build that cannot join Wi-Fi,
reach the hub or push readings undoes itself. A version that rolled back is not
downloaded again; release a new one. An image flashed over USB is not on probation.

## Tests

The send policy and the OTA manifest parser run on the host, under ASan and UBSan:

```bash
docker run --rm -v $PWD:/p -w /p espressif/idf:v5.5.5 make -C test/host
```

## Releases

A tag `vX.Y.Z` on `main` makes the release: [`release.yml`](.github/workflows/release.yml)
builds version `X.Y.Z` without any `.env`, and publishes `pihome-sensor-node-X.Y.Z.bin`
(the app image) and `pihome-sensor-node-X.Y.Z.bin.sha256` as a GitHub release, which
is where the hub takes firmware from.

After the first tag, which is pushed by hand, releases are automatic:
[`auto-release.yml`](.github/workflows/auto-release.yml) reads the commits that reached
`main` since the last tag, tags the next version and starts the release. That needs
[Conventional Commits](https://www.conventionalcommits.org/) from here on (the earlier
history is not): `feat` raises the minor version, `fix` and `perf` the patch, `!` or a
`BREAKING CHANGE:` footer the major. `docs`, `ci`, `refactor` and the rest wait for the
next release that has one of those. Pull requests check every commit message; to check
them as you commit:

```bash
git config core.hooksPath .githooks
```

## License

MIT
