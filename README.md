# MyCasita

A small WiFi temperature/humidity logger for the casita, built on a **Wemos D1
mini (ESP8266)** with a stacked DHT11/DHT22 or SHT30 sensor shield. It serves
its own web dashboard at **http://mycasita.local**, computes the **dew point**,
compares it with **outdoor conditions** for your location, lets you
**annotate the charts with events** ("installed dehumidifier, set to 50%"),
keeps 30-60 days of history in flash that survives reboots, exposes everything
over a JSON HTTP API (with an OpenAPI spec), and can optionally publish
readings to an MQTT broker.

No cloud account, no app, no external assets: everything runs on the board.

<p align="center">
  <img src="docs/screenshots/dashboard-3h-events.png" width="380" alt="Dashboard, 3 h view: temperature, humidity and dew point tiles with outside values, charts with event markers and night shading, and the events list">
  <img src="docs/screenshots/dashboard-3d-night-bands.png" width="380" alt="Dashboard, 3 day view: inside vs outside series, shaded nights, and the dew point verdict line">
</p>
<p align="center"><sub>Left: 3 h view, with event markers for the dehumidifier and the mini split. Right: 3 days, with nights shaded. Humidity peaks overnight while temperature stays flat.</sub></p>
The only outside services are Open-Meteo's free, keyless weather API (fetched
by the board, if you set a location) and its city search (called from your
browser in Settings).

---

## Hardware

| Part | Notes |
|---|---|
| **Wemos / LOLIN D1 mini** | ESP8266EX @ 80 MHz, 4 MB flash (laid out as ~1 MB app, 1 MB LittleFS, rest for OTA), 80 KB RAM, micro-USB with CH340 USB-serial |
| **LOLIN DHT11 shield** | Stacks directly on the D1 mini; data line on **D4** (GPIO2) |
| *or* LOLIN SHT30 shield | Better sensor, I2C on **D1** (SCL) / **D2** (SDA), address 0x45 |
| 5 V micro-USB supply | Any phone charger; the board draws well under 100 mA |

No wiring needed: solder the stacking headers and plug the shield on top.

### Sensor accuracy

The DHT11 is the entry-level part. Know its limits before trusting a number:

| Sensor | Temp accuracy | RH accuracy | RH resolution | Build flag |
|---|---|---|---|---|
| DHT11 (current) | ±2 °C | ±5 %RH | 1 % | `SENSOR_TYPE=DHT11` |
| DHT22 / AM2302 shield | ±0.5 °C | ±2-5 %RH | 0.1 % | `SENSOR_TYPE=DHT22` |
| LOLIN SHT30 shield | ±0.3 °C | ±2 %RH | 0.01 % | `SENSOR_SHT30` |

The DHT11 is good for **trends** (is it getting wetter or drier, did the AC
change anything) but not for absolute readings, especially above ~80 %RH
where it gets least reliable. Its ±5 %RH also means its dew point is only good
to roughly ±2 °C; the SHT30 gets that to about ±0.5 °C. Each sensor has its
own build env (same history and settings; just flash the matching one):

| Sensor | USB env | OTA env |
|---|---|---|
| DHT11 (default) | `d1_mini` | `d1_mini_ota` |
| DHT22 on D4 | `d1_mini_dht22` | `d1_mini_dht22_ota` |
| SHT30 shield (I2C 0x45) | `d1_mini_sht30` | `d1_mini_sht30_ota` |

Only the selected sensor's driver is compiled. With a DHT22 or SHT30 the
humidity is shown with one decimal; `/api/status` reports which sensor the
firmware was built for in `sensor`.

### Placement

- **Don't stack the sensor directly over the ESP8266 if you can avoid it.**
  The WiFi chip warms the shield a little, so the board reads slightly high
  temperature and low humidity. A dual-base or a short header extension helps.
- Mount it at about chest height, out of direct sun, away from the mini split's
  airflow and away from exterior walls, so it reads the room and not a
  microclimate.
- Note that D4 is also the D1 mini's on-board LED pin.

---

## Quick start

### 1. Flash it

Requires [PlatformIO](https://platformio.org/) (`brew install platformio` or
the VS Code extension).

```sh
git clone https://github.com/ril3y/mycasita.git
cd mycasita
cp secrets.ini.example secrets.ini   # optional: WiFi seed + OTA password
pio run -e d1_mini -t upload          # USB, first flash
pio device monitor                    # serial log at 115200 baud
```

`secrets.ini` is gitignored and every value in it is optional:

| Key | Effect |
|---|---|
| `WIFI_SSID` / `WIFI_PASS` | Seeds WiFi credentials at flash time, so the board joins your network without the setup portal |
| `OTA_PASS` + `ota_auth` | Password for over-the-air updates (keep the two in sync). Without it, OTA is unauthenticated |

### 2. Connect it to WiFi

If no credentials were seeded, the board opens an access point called
**MyCasita-Setup-XXXX** (XXXX = last 4 hex digits of the MAC). Join it from a
phone and a captive portal appears (otherwise browse to http://192.168.4.1).
Pick your network and enter the password. The portal times out after 3
minutes and the board restarts to try again.

> The ESP8266 is 2.4 GHz only and **cannot join WPA2/WPA3 mixed-mode
> (WPA3 transition) networks**. Use a plain WPA2 SSID; an IoT VLAN is ideal.

### 3. Open the dashboard

Browse to **http://mycasita.local**, or to the IP printed on the serial
monitor if mDNS doesn't cross your VLANs.

### Updating later (over WiFi)

```sh
pio run -e d1_mini_ota -t upload
```

This targets `mycasita.local`. Add `--upload-port <ip>` if mDNS doesn't
resolve. Firmware updates (USB or OTA) **don't erase** the flash filesystem,
so history, events and settings survive. To be safe, export the CSV (or
`curl http://mycasita.local/api/log > backup.json`) before an update.

> **Upgrading from 1.x:** the first boot of 2.0.0 converts the old log to the
> new format (see [How data is stored](#how-data-is-stored)). It takes well
> under a second and is crash-safe; nothing is deleted until the new file has
> been written and verified.

---

## Dashboard

- **Live tiles**: temperature, humidity and dew point, refreshed every few
  seconds, each with the current outdoor value underneath once a location is
  set.
- **Status chips**: WiFi signal, MQTT state, outdoor data age, uptime. The
  footer shows firmware version, sensor, free heap and flash usage.
- **Charts** for temperature, humidity and dew point. The indoor series is
  solid; the outdoor series is dashed grey. Under the dew point chart a line
  says whether outside air is currently drier or wetter than inside.
  Range selector:
  - **3 h**: 1 sample/min, held in RAM and re-seeded from flash after a reboot
  - **24 h / 3 d / 1 w / 2 w / 30 d / All**: from the persistent flash log
    (1 sample/5 min, averaged into wider buckets for long ranges). Only the
    selected range is downloaded.
- **Events**: mark what you changed so you can compare before and after.
  - **+ Event** adds one at the current time (the common case: "I just turned
    the dehumidifier on").
  - **Right-click** any chart (**long-press** on a phone) to add one at that
    moment; the time is editable.
  - Events show as dashed amber lines across all charts; hover for the text,
    click to edit or delete. The **Events** card lists them newest first.
- **Night shading**: with a location set, the time between sunset and
  sunrise is shaded on every chart (hover a band edge for the exact time), so
  day/night swings are easy to tell apart from the effect of your changes.
  Sunrise and sunset are computed on the board from the location, so they
  appear for old data too, including history from before 2.0. They aren't in
  the Events card unless you tick *show sunrise/sunset* there.
- **CSV export** of the full flash log (see below for the columns).
- **Settings** (gear icon):
  - Device name: drives `<name>.local`, the OTA hostname, the setup AP name and
    the MQTT client id. Renaming restarts the board.
  - **Outdoor location**: search for a city or type latitude/longitude.
  - °C/°F display. This is display-only; the API and MQTT are always °C.
  - MQTT broker settings.
- Day/night theme.

### Reading the dew point

Relative humidity is misleading on its own: it drops as the room warms even
though the amount of water in the air hasn't changed. The **dew point** tracks
the actual moisture, and the useful comparison is **indoor vs outdoor dew
point**. If the indoor dew point is higher, outside air is drier and opening up
or ventilating will dry the room; if the outdoor dew point is higher (typical
on a Florida summer day), outside air brings moisture in, so keep it closed and
let the AC or a dehumidifier do the work. Surfaces colder than the indoor dew
point (AC ducts, the slab, exterior walls at night) collect condensation,
which is where musty smells and mold start.

### Setting the location

Open **Settings → Outdoor location**, type a city in *Search city*, press
Search and pick a result: that fills latitude, longitude and the label; press
**Save**. You can also type coordinates yourself (decimal degrees, west is
negative, e.g. Tampa is `27.9506`, `-82.4572`).

<img src="docs/screenshots/settings-location.png" width="320" alt="Settings panel: display units, device name, and the outdoor location search with latitude, longitude and label">

The board fetches current
conditions from Open-Meteo every 15 minutes over plain HTTP (no API key) and
logs them with every sample. Values older than 60 minutes are treated as
missing. Clear both fields and save to turn it off.

The browser's "use my location" isn't offered: browsers only allow it on
HTTPS pages, and the dashboard is plain HTTP on `.local`.

### CSV export

One row per logged sample, all °C:

`timestamp, temperature_c, humidity_pct, dew_point_c, outdoor_temperature_c,
outdoor_humidity_pct, outdoor_dew_point_c, event, event_kind`

Empty cells mean missing data (e.g. outdoor before a location was set). Each
event, including the automatic sunrises and sunsets, is put in the `event`
column of the first sample **at or after** its time, with `event_kind` saying
`user`, `sunrise` or `sunset` (several in the same 5 minutes are joined with
` | `). Every row stays a plain measurement row, so spreadsheets can chart the
columns directly while the annotations sit next to the readings they explain. The exact event times
are in `GET /api/events`.

---

## HTTP API

The board serves its own OpenAPI 3 spec at
**http://mycasita.local/openapi.json**. All temperatures and dew points are
°C; all timestamps are unix seconds (UTC).

| Method | Path | Returns |
|---|---|---|
| GET | `/api/status` | Current reading (`temp`, `hum`, `dew`), `sensor`, `outdoor` (`{temp, hum, dew, age_s, place}` or `null`), device state (RSSI, uptime, heap, NTP time, firmware version, MQTT state, flash usage `fs`) |
| GET | `/api/history` | Last 3 h at 1-min resolution: `{interval, temp[], hum[], dew[]}`, oldest first, `null` gaps |
| GET | `/api/log` | Persistent log rows `[ts, temp, hum, dew, out_temp, out_hum, out_dew]`, oldest first. Optional `?since=&until=` (unix ts, inclusive) |
| GET | `/api/config` | Device, location and MQTT config (password omitted, `hasPass` instead) |
| POST | `/api/config` | Update config. Only fields in the body change; empty/omitted `pass` keeps the stored one; `lat`/`lon` `null` turns outdoor off; renaming returns `reboot: true` |
| GET | `/api/events` | Events `[{id, ts, kind, text}, ...]` sorted by time: your events (`kind: "user"`) plus computed sunrise/sunset (`kind: "sunrise"`/`"sunset"`, `id: null`) when a location is set. Optional `?since=&until=`, `?auto=0` for user events only |
| POST | `/api/events` | Add `{text, ts?}` (ts defaults to now) → `201 {ok, id, ts}` |
| GET | `/api/events/{id}` | One event |
| PUT | `/api/events/{id}` | Change `{text?, ts?}` (user events only) |
| DELETE | `/api/events/{id}` | Delete (user events only; ids are never reused) |

Log rows used to be `[ts, temp, hum]`; indexes 0-2 keep their meaning, so
old clients keep working. Missing values are `null` (outdoor is `null` for
everything logged before 2.0.0 or without a location). Event text is UTF-8,
1-100 bytes after trimming; at most 500 events are kept. Errors come back as
`{"error": "..."}` with 400 (bad input), 404 (no such event), 409 (500 events
reached), 503 (no `ts` given and the clock isn't synced yet) or 507 (flash
full).

Sunrise/sunset events use the NOAA solar position algorithm with the usual
-0.833° correction for refraction and the sun's disc, computed on request
and never stored (good to well under a minute; tested against an independent
implementation). Without `since`/`until` they cover the span of the log up to
now; any range gets at most its last 400 days of them. Near the poles, days
without a sunrise or sunset simply have none.

Examples:

```sh
curl http://mycasita.local/api/status

# the whole log, or just a range (here: the last 24 h)
curl http://mycasita.local/api/log > casita-log.json
curl "http://mycasita.local/api/log?since=$(( $(date +%s) - 86400 ))"

# mark an event now, or at a given time
curl -X POST http://mycasita.local/api/events \
  -H 'Content-Type: application/json' \
  -d '{"text":"installed dehumidifier, set to 50%"}'
curl -X POST http://mycasita.local/api/events \
  -H 'Content-Type: application/json' \
  -d '{"text":"closed the vents","ts":1791900000}'
curl http://mycasita.local/api/events          # includes sunrise/sunset
curl "http://mycasita.local/api/events?auto=0"  # only yours
curl -X PUT http://mycasita.local/api/events/1 \
  -H 'Content-Type: application/json' -d '{"text":"dehumidifier on, 45%"}'
curl -X DELETE http://mycasita.local/api/events/1

# set the outdoor location (only these fields change)
curl -X POST http://mycasita.local/api/config \
  -H 'Content-Type: application/json' \
  -d '{"lat":27.9506,"lon":-82.4572,"place":"Tampa, Florida"}'

# enable MQTT
curl -X POST http://mycasita.local/api/config \
  -H 'Content-Type: application/json' \
  -d '{"enabled":true,"host":"192.168.1.10","port":1883,"topic":"mycasita","interval":60}'
```

---

## MQTT

Off by default; enable it in Settings or via `POST /api/config`. Messages are
retained. With base topic `mycasita`:

| Topic | Payload |
|---|---|
| `mycasita/temperature` | e.g. `22.5` (°C) |
| `mycasita/humidity` | e.g. `48.0` (%RH) |
| `mycasita/dewpoint` | e.g. `11.0` (°C) |
| `mycasita/outdoor/temperature` | °C, when a location is set and data is fresh |
| `mycasita/outdoor/humidity` | %RH, same |
| `mycasita/outdoor/dewpoint` | °C, same |
| `mycasita/status` | `online` / `offline` (last will) |

Publish interval is configurable from 5 to 3600 s.

---

## How data is stored

| Data | Where | Resolution | Retention |
|---|---|---|---|
| Live history | RAM ring buffer | 1 min | 3 h (re-seeded from flash on boot) |
| Persistent log | LittleFS `/log2.bin` + `/log2.old.bin` | 5 min | 30-60 days (two-file ring, 8640 records ≈ 104 kB each) |
| Events | LittleFS `/events.bin` | | up to 500 events (~54 kB) |
| Settings | LittleFS `/config.json` | | until changed |

The flash filesystem is 1 MB, so a full log plus a full event list uses about
a quarter of it. If the filesystem is ever nearly full the board skips log
samples (and rejects event edits with 507) instead of failing halfway.

**Log format (v2).** Each file starts with an 8-byte header (magic `MCLG`,
version 2, record size 12, flags) followed by 12-byte packed records:
`uint32 ts, int16 temp×10, int16 hum×10, int16 out_temp×10, int16 out_hum×10`
(`INT16_MIN` = missing). Dew points aren't stored; they're computed when the
log is read. Logging only starts once NTP has synced, so every record has a
real UTC timestamp. A torn record from a power cut is trimmed at boot.

**Migration from 1.x.** Firmware 1.x wrote 8-byte records to `/log.bin` and
`/log.old.bin`. On the first boot of 2.0.0 these are copied (outdoor =
missing) into a temporary file, which is read back and checked (record count
and checksum) before it's renamed to `/log2.bin`, an atomic step in LittleFS.
Only then are the old files deleted. A power cut at any point either leaves
the old files untouched (the copy is redone on the next boot) or leaves a
finished `/log2.bin` flagged as migrated (the leftover old files are then
just removed). Until the migration has succeeded, for example if flash were
too full, the old files are still read, so no history ever disappears from
the API or the charts. If you ever downgrade to 1.x, it starts a fresh 1.x
log and ignores the v2 files (its dashboard won't show the older history);
upgrading again appends what 1.x logged to the v2 log, so nothing is lost
either way. Events and the location setting are 2.x-only.

**Events** are fixed-size records in one file kept sorted by time. Every
add/edit/delete writes a complete new copy and renames it over the old one,
so a power cut leaves either the old or the new list, never a mix.

---

## Troubleshooting

| Symptom | Fix |
|---|---|
| `mycasita.local` doesn't resolve | Use the IP from the serial monitor or your router; mDNS often doesn't cross VLANs |
| Setup AP keeps reappearing | Wrong password, a 5 GHz-only SSID, or a WPA3/mixed-mode network. Build the `wifitest` env (`pio run -e wifitest -t upload`) to log the disconnect reason codes |
| Tiles say "sensor read failed" | DHT read failures; reseat the shield and check `SENSOR_PIN`/`SENSOR_TYPE` |
| History empty after reboot | Normal until NTP syncs; the log needs real time before it writes |
| Outdoor chip says "no data yet" | The board can't reach `api.open-meteo.com` (plain HTTP, port 80). Check the serial log for `[out] fetch failed`; it retries after 1, 2, 4… up to 15 min. An IoT VLAN must allow outbound HTTP |
| City search says "search failed" | The search runs in your browser, which needs internet access; you can always type latitude/longitude by hand |
| OTA upload refused | `OTA_PASS` and `ota_auth` in `secrets.ini` don't match the firmware currently on the board |

---

## Development

### Unit tests

The dew point and sunrise/sunset math, log format, v1→v2 migration and event store live in
headers with no Arduino dependencies and are tested on your computer:

```sh
pio test -e native
# also run the migration on a real log dump:
MYCASITA_LOG_JSON=casita-log.json pio test -e native
```

The log and event code is written against the Arduino filesystem API, so the
tests run it against an in-memory filesystem that simulates a power cut at
every write, rename and delete, and check that no data is lost.

### Mock device

`tools/mock_server.py` (Python 3, no dependencies) serves the real dashboard
and a faithful fake of the whole API, seeded from a log dump with synthetic
outdoor values, so the UI can be worked on without hardware:

```sh
curl http://mycasita.local/api/log > casita-log.json
python3 tools/mock_server.py --log casita-log.json   # then open http://localhost:8080
```

See `--help` for options (`--sensor SHT30`, `--no-location`, ...).

---

## Project layout

```
platformio.ini         build envs: d1_mini (USB), d1_mini_ota (WiFi), DHT22 and
                       SHT30 variants, wifitest, native (unit tests)
secrets.ini.example    template for the gitignored secrets.ini
src/main.cpp           sensor, outdoor fetch, HTTP API, MQTT, WiFi/OTA setup
src/psychro.h          dew point (Magnus formula)
src/sun.h              sunrise/sunset (NOAA algorithm)
src/logfmt.h           log record formats and JSON row formatting
src/logstore.h         log files: append/rotate, range reads, repair, v1 migration
src/events.h           event validation, JSON escaping and storage
src/web_ui.h           the dashboard: one self-contained HTML page (edit this)
src/openapi.h          the OpenAPI spec served at /openapi.json
src/wifitest.cpp       standalone WiFi connection diagnostic (wifitest env)
test/                  native unit tests and the mock filesystem
tools/mock_server.py   fake device for UI work in a desktop browser
tools/gzip_ui.py       pre-build step: gzips web_ui.h into include/web_ui_gz.h (generated,
                       gitignored); the board serves that copy, ~13 kB instead of ~42 kB
```
