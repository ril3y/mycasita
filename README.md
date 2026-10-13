# MyCasita

A small WiFi temperature/humidity logger for the casita, built on a **Wemos D1
mini (ESP8266)** with a stacked DHT sensor shield. It serves its own web
dashboard at **http://mycasita.local**, keeps 1-2 weeks of history in flash
that survives reboots, exposes everything over a JSON HTTP API (with an
OpenAPI spec), and can optionally publish readings to an MQTT broker.

No cloud, no app, no external assets: everything runs on the board.

---

## Hardware

| Part | Notes |
|---|---|
| **Wemos / LOLIN D1 mini** | ESP8266EX @ 80 MHz, 4 MB flash (laid out as ~1 MB app, 1 MB LittleFS, rest for OTA), 80 KB RAM, micro-USB with CH340 USB-serial |
| **LOLIN DHT11 shield** | Stacks directly on the D1 mini; data line on **D4** (GPIO2) |
| 5 V micro-USB supply | Any phone charger; the board draws well under 100 mA |

No wiring needed: solder the stacking headers and plug the shield on top.

### Sensor accuracy

The DHT11 is the entry-level part. Know its limits before trusting a number:

| Sensor | Temp accuracy | RH accuracy | RH resolution | Build flag |
|---|---|---|---|---|
| DHT11 (current) | ±2 °C | ±5 %RH | 1 % | `SENSOR_TYPE=DHT11` |
| DHT22 / AM2302 shield | ±0.5 °C | ±2-5 %RH | 0.1 % | `SENSOR_TYPE=DHT22` |

The DHT11 is good for **trends** (is it getting wetter or drier, did the AC
change anything) but not for absolute readings, especially above ~80 %RH
where it gets least reliable. For a DHT22 shield on the same pin, change
`SENSOR_TYPE` in `platformio.ini` and reflash.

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
so history and settings survive. To be safe, export the CSV before an update.

---

## Dashboard

- **Live tiles**: temperature and humidity, refreshed every few seconds.
- **Status chips**: WiFi signal, MQTT state, uptime. The footer shows firmware
  version and free heap.
- **History charts** with a range selector:
  - **3 h**: 1 sample/min, held in RAM and re-seeded from flash after a reboot
  - **24 h / 3 d / 1 w / 2 w**: from the persistent flash log (1 sample/5 min)
- **CSV export** of the full flash log.
- **Settings** (gear icon):
  - Device name: drives `<name>.local`, the OTA hostname, the setup AP name and
    the MQTT client id. Renaming restarts the board.
  - °C/°F display. This is display-only; the API and MQTT are always °C.
  - MQTT broker settings.
- Day/night theme.

---

## HTTP API

The board serves its own OpenAPI 3 spec at
**http://mycasita.local/openapi.json**. All temperatures are °C.

| Method | Path | Returns |
|---|---|---|
| GET | `/api/status` | Current reading + device state (RSSI, uptime, heap, NTP time, firmware version, MQTT state) |
| GET | `/api/history` | Last 3 h at 1-min resolution: `{interval, temp[], hum[]}`, oldest first, `null` gaps |
| GET | `/api/log` | Full persistent log: `[[unix_ts, temp_c, hum_pct], ...]`, oldest first |
| GET | `/api/config` | Device + MQTT config (password omitted, `hasPass` instead) |
| POST | `/api/config` | Update config (JSON body; empty/omitted `pass` keeps the stored one; renaming returns `reboot: true`) |

Examples:

```sh
curl http://mycasita.local/api/status
curl http://mycasita.local/api/log > casita-log.json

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
| `mycasita/humidity` | e.g. `48` (%RH) |
| `mycasita/status` | `online` / `offline` (last will) |

Publish interval is configurable from 5 to 3600 s.

---

## How data is stored

| Data | Where | Resolution | Retention |
|---|---|---|---|
| Live history | RAM ring buffer | 1 min | 3 h (re-seeded from flash on boot) |
| Persistent log | LittleFS `/log.bin` + `/log.old.bin` | 5 min | 1-2 weeks (two-file ring, 2016 records each) |
| Settings | LittleFS `/config.json` | | until changed |

Log records are 8-byte packed binary (`uint32 ts, int16 temp×10,
int16 hum×10`) and only start once NTP has synced, so every record has a real
UTC timestamp.

---

## Troubleshooting

| Symptom | Fix |
|---|---|
| `mycasita.local` doesn't resolve | Use the IP from the serial monitor or your router; mDNS often doesn't cross VLANs |
| Setup AP keeps reappearing | Wrong password, a 5 GHz-only SSID, or a WPA3/mixed-mode network. Build the `wifitest` env (`pio run -e wifitest -t upload`) to log the disconnect reason codes |
| Tiles say "sensor read failed" | DHT read failures; reseat the shield and check `SENSOR_PIN`/`SENSOR_TYPE` |
| History empty after reboot | Normal until NTP syncs; the log needs real time before it writes |
| OTA upload refused | `OTA_PASS` and `ota_auth` in `secrets.ini` don't match the firmware currently on the board |

---

## Project layout

```
platformio.ini         build envs: d1_mini (USB), d1_mini_ota (WiFi), wifitest
secrets.ini.example    template for the gitignored secrets.ini
src/main.cpp           sensor, flash log, HTTP API, MQTT, WiFi/OTA setup
src/web_ui.h           the dashboard: one self-contained HTML page in PROGMEM
src/openapi.h          the OpenAPI spec served at /openapi.json
src/wifitest.cpp       standalone WiFi connection diagnostic (wifitest env)
```
