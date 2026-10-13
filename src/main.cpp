// MyCasita — Wemos D1 mini + DHT/SHT30 shield temperature/humidity logger.
// Web UI on http://mycasita.local, optional MQTT publishing (configured via UI).
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266mDNS.h>
#include <ArduinoOTA.h>
#include <WiFiManager.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <uri/UriBraces.h>
#include <time.h>
#include "psychro.h"
#include "logstore.h"
#include "events.h"
#include "sun.h"
#include "web_ui_gz.h"  // generated from web_ui.h by tools/gzip_ui.py
#include "openapi.h"

// Sensor: DHT11/DHT22 on SENSOR_PIN (default), or the LOLIN SHT30 shield on
// I2C (D1 = SCL, D2 = SDA) with -D SENSOR_SHT30. Only one driver is compiled.
#if defined(SENSOR_SHT30)
#include <Wire.h>
#include <SHT31.h>
#ifndef SHT30_ADDR
#define SHT30_ADDR 0x45  // LOLIN shield default (0x44 with the ADDR jumper)
#endif
static const char SENSOR_NAME[] = "SHT30";
SHT31 sht(SHT30_ADDR);
#else
#include <DHT.h>
#ifndef SENSOR_PIN
#define SENSOR_PIN D4
#endif
#ifndef SENSOR_TYPE
#define SENSOR_TYPE DHT11
#endif
static const char* const SENSOR_NAME =
    SENSOR_TYPE == DHT22 ? "DHT22" : SENSOR_TYPE == DHT21 ? "DHT21" : "DHT11";
DHT dht(SENSOR_PIN, SENSOR_TYPE);
#endif

static const char FW_VERSION[] = "2.0.0";
static const char CONFIG_PATH[] = "/config.json";

static const uint32_t SENSOR_INTERVAL_MS  = 5000;   // DHT11 minimum is ~2 s
static const uint32_t HISTORY_INTERVAL_MS = 60000;  // one point per minute
static const uint16_t HISTORY_LEN         = 180;    // 3 hours

// Persistent log: one record / 5 min into LittleFS (format and files in
// logstore.h: two-file ring of 8640 records each -> 30-60 days).
static const uint32_t LOG_INTERVAL_MS   = 300000;
static const time_t   TIME_VALID_AFTER  = 1600000000;  // sanity floor for NTP time

// Outdoor conditions from Open-Meteo (plain HTTP, no key) for cfg.lat/lon.
static const uint32_t OUTDOOR_INTERVAL_MS = 900000;   // 15 min
static const uint32_t OUTDOOR_STALE_MS    = 3600000;  // treat as missing after 1 h
static const uint32_t OUTDOOR_RETRY_MS    = 60000;    // first retry, doubles to 15 min
static const uint16_t OUTDOOR_TIMEOUT_MS  = 4000;     // per DNS/connect/read step

static const size_t CHUNK_LEN = 2048;  // streamed JSON responses
static const uint32_t SUN_MAX_SPAN_S = 400UL * 86400;  // cap on generated sun events per request

ESP8266WebServer server(80);
WiFiClient espClient;
PubSubClient mqtt(espClient);

struct Config {
  char     name[32] = "mycasita";  // hostname / mDNS / OTA / AP / mqtt client id
  bool     enabled  = false;
  char     host[64] = "";
  uint16_t port     = 1883;
  char     user[32] = "";
  char     pass[64] = "";
  char     topic[48] = "mycasita";
  uint16_t interval = 60;  // seconds
  float    lat = NAN, lon = NAN;  // outdoor location; NAN = outdoor disabled
  char     place[49] = "";        // display label for the location
} cfg;

// Latest reading
float lastTemp = NAN, lastHum = NAN;
bool  sensorOk = false;
uint32_t lastSensorMs = 0;

// History ring buffer, value*10 as int16, INT16_MIN = no data
int16_t histTemp[HISTORY_LEN];
int16_t histHum[HISTORY_LEN];
uint16_t histHead = 0;   // next write slot
uint32_t lastHistoryMs = 0;
uint32_t lastLogMs = 0;
bool loggedOnce = false;

// Latest outdoor conditions
float outTemp = NAN, outHum = NAN;
bool  outValid = false;
uint32_t outFetchedMs = 0;
uint32_t nextOutdoorMs = 0;
uint32_t outdoorBackoffMs = OUTDOOR_RETRY_MS;

// LittleFS usage, refreshed after writes (info() walks the FS, so not per request)
uint32_t fsTotal = 0, fsUsed = 0;

uint32_t lastPublishMs = 0;
uint32_t nextMqttAttemptMs = 0;
uint32_t mqttBackoffMs = 5000;

WiFiEventHandler wifiDiscHandler;

// ---------------------------------------------------------------- config
// Cut a UTF-8 string back to a whole character after strlcpy truncation.
void utf8Trim(char* s) {
  size_t n = strlen(s);
  size_t i = n;
  while (i > 0 && ((uint8_t)s[i - 1] & 0xC0) == 0x80) i--;  // continuation bytes
  if (i > 0 && (uint8_t)s[i - 1] >= 0xC0) {
    uint8_t lead = (uint8_t)s[i - 1];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
    if (n - (i - 1) < need) s[i - 1] = '\0';
  }
}

void loadConfig() {
  File f = LittleFS.open(CONFIG_PATH, "r");
  if (!f) { Serial.println(F("[cfg] no config file, using defaults")); return; }
  JsonDocument doc;
  if (deserializeJson(doc, f) == DeserializationError::Ok) {
    strlcpy(cfg.name, doc["name"] | "mycasita", sizeof(cfg.name));
    cfg.enabled = doc["enabled"] | false;
    strlcpy(cfg.host, doc["host"] | "", sizeof(cfg.host));
    cfg.port = doc["port"] | 1883;
    strlcpy(cfg.user, doc["user"] | "", sizeof(cfg.user));
    strlcpy(cfg.pass, doc["pass"] | "", sizeof(cfg.pass));
    strlcpy(cfg.topic, doc["topic"] | "mycasita", sizeof(cfg.topic));
    cfg.interval = constrain((int)(doc["interval"] | 60), 5, 3600);
    cfg.lat = doc["lat"].is<float>() ? doc["lat"].as<float>() : NAN;
    cfg.lon = doc["lon"].is<float>() ? doc["lon"].as<float>() : NAN;
    strlcpy(cfg.place, doc["place"] | "", sizeof(cfg.place));
    Serial.printf("[cfg] loaded: mqtt %s host=%s topic=%s\n",
                  cfg.enabled ? "on" : "off", cfg.host, cfg.topic);
  } else {
    Serial.println(F("[cfg] config parse failed, using defaults"));
  }
  f.close();
}

void saveConfig() {
  JsonDocument doc;
  doc["name"] = cfg.name;
  doc["enabled"] = cfg.enabled;
  doc["host"] = cfg.host;
  doc["port"] = cfg.port;
  doc["user"] = cfg.user;
  doc["pass"] = cfg.pass;
  doc["topic"] = cfg.topic;
  doc["interval"] = cfg.interval;
  if (!isnan(cfg.lat)) doc["lat"] = serialized(String(cfg.lat, 5));
  if (!isnan(cfg.lon)) doc["lon"] = serialized(String(cfg.lon, 5));
  doc["place"] = cfg.place;
  File f = LittleFS.open(CONFIG_PATH, "w");
  if (!f) { Serial.println(F("[cfg] save failed")); return; }
  serializeJson(doc, f);
  f.close();
  Serial.println(F("[cfg] saved"));
}

// ---------------------------------------------------------------- sensor
void sensorBegin() {
#if defined(SENSOR_SHT30)
  Wire.begin();  // D2 = SDA, D1 = SCL
  if (!sht.begin()) Serial.println(F("[sht] not found on I2C"));
#else
  dht.begin();
#endif
}

void readSensor() {
#if defined(SENSOR_SHT30)
  bool ok = sht.read(false);  // high repeatability, CRC checked
  float t = ok ? sht.getTemperature() : NAN;
  float h = ok ? sht.getHumidity() : NAN;
#else
  float t = dht.readTemperature();
  float h = dht.readHumidity();
#endif
  if (isnan(t) || isnan(h)) {
    sensorOk = false;
    Serial.printf("[%s] read failed\n", SENSOR_NAME);
    return;
  }
  lastTemp = t;
  lastHum = h;
  sensorOk = true;
  Serial.printf("[%s] %.1f degC  %.1f %%RH\n", SENSOR_NAME, t, h);
}

void recordHistory() {
  histTemp[histHead] = sensorOk ? (int16_t)lroundf(lastTemp * 10) : INT16_MIN;
  histHum[histHead]  = sensorOk ? (int16_t)lroundf(lastHum * 10)  : INT16_MIN;
  histHead = (histHead + 1) % HISTORY_LEN;
}

// ---------------------------------------------------------------- outdoor
bool outdoorConfigured() { return !isnan(cfg.lat) && !isnan(cfg.lon); }

bool outdoorFresh() {
  return outdoorConfigured() && outValid && millis() - outFetchedMs < OUTDOOR_STALE_MS;
}

// Blocking, but bounded: OUTDOOR_TIMEOUT_MS per step, once per 15 min.
// HTTP/1.0 avoids chunked encoding so ArduinoJson parses straight off the
// socket through a filter (the response is ~450 bytes; the doc stays tiny).
// Outdoor dew point is computed with the same Magnus formula as indoor
// (not Open-Meteo's dew_point_2m) so the two are directly comparable.
void fetchOutdoor() {
  if (!outdoorConfigured() || WiFi.status() != WL_CONNECTED) return;
  uint32_t now = millis();
  if ((int32_t)(now - nextOutdoorMs) < 0) return;

  char url[160];
  snprintf(url, sizeof(url),
           "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m",
           cfg.lat, cfg.lon);
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(OUTDOOR_TIMEOUT_MS);
  http.useHTTP10(true);
  bool ok = false;
  int code = 0;
  if (http.begin(client, url)) {
    code = http.GET();
    if (code == HTTP_CODE_OK) {
      JsonDocument filter;
      filter["current"]["temperature_2m"] = true;
      filter["current"]["relative_humidity_2m"] = true;
      JsonDocument doc;
      if (deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter)) ==
          DeserializationError::Ok) {
        JsonVariant t = doc["current"]["temperature_2m"];
        JsonVariant h = doc["current"]["relative_humidity_2m"];
        if (t.is<float>() && h.is<float>()) {
          outTemp = t.as<float>();
          outHum = h.as<float>();
          ok = true;
        }
      }
    }
    http.end();
  }
  now = millis();
  if (ok) {
    outValid = true;
    outFetchedMs = now;
    nextOutdoorMs = now + OUTDOOR_INTERVAL_MS;
    outdoorBackoffMs = OUTDOOR_RETRY_MS;
    Serial.printf("[out] %.1f degC  %.0f %%RH\n", outTemp, outHum);
  } else {
    nextOutdoorMs = now + outdoorBackoffMs;
    Serial.printf("[out] fetch failed (http %d), retry in %lu s\n", code,
                  (unsigned long)(outdoorBackoffMs / 1000));
    outdoorBackoffMs = min(outdoorBackoffMs * 2, OUTDOOR_INTERVAL_MS);
  }
}

// ---------------------------------------------------------------- flash log
void refreshFsInfo() {
  FSInfo info;
  if (LittleFS.info(info)) {
    fsTotal = info.totalBytes;
    fsUsed = info.usedBytes;
  }
}

uint32_t fsFree() { return fsTotal > fsUsed ? fsTotal - fsUsed : 0; }

void logSample() {
  if (!sensorOk) return;
  time_t now = time(nullptr);
  if (now < TIME_VALID_AFTER) return;  // wait for NTP
  loggedOnce = true;
  if (fsFree() < LOG_FS_MARGIN) {  // keep room for rotation and event edits
    Serial.println(F("[log] filesystem full, sample skipped"));
    refreshFsInfo();
    return;
  }
  bool fresh = outdoorFresh();
  LogRec r = {(uint32_t)now, (int16_t)lroundf(lastTemp * 10), (int16_t)lroundf(lastHum * 10),
              fresh ? (int16_t)lroundf(outTemp * 10) : NO_DATA,
              fresh ? (int16_t)lroundf(outHum * 10) : NO_DATA};
  bool rotated = false;
  if (logAppend(LittleFS, r, &rotated) != LOG_OK) Serial.println(F("[log] append failed"));
  if (rotated) Serial.println(F("[log] rotated"));
  refreshFsInfo();
}

// After a reboot, refill the 3 h RAM ring from the flash log so the live
// chart isn't empty. 5-min log samples step-fill their minute slots.
void seedHistoryFromLog() {
  time_t now = time(nullptr);
  if (now < TIME_VALID_AFTER) return;
  uint16_t seeded = 0;
  logForEach(LittleFS, (uint32_t)now - HISTORY_LEN * 60, 0, [&](const LogRec& r) {
    int32_t ageMin = (int32_t)((now - (time_t)r.ts) / 60);
    if (ageMin < 0 || ageMin >= HISTORY_LEN) return;
    for (int k = 0; k < 5; k++) {
      int32_t m = ageMin - k;
      if (m < 0) break;
      uint16_t idx = (histHead + (HISTORY_LEN - 1 - m)) % HISTORY_LEN;
      histTemp[idx] = r.t10;
      histHum[idx] = r.h10;
      seeded++;
    }
  });
  if (seeded) Serial.printf("[log] seeded %u history slots from flash\n", seeded);
}

// Boot: repair a torn tail, migrate fw-1.3.0 v1 files, drop unfinished edits.
void storageBegin() {
  logRepair(LittleFS);
  refreshFsInfo();
  int32_t m = logMigrateV1(LittleFS, fsFree());
  if (m > 0) Serial.printf("[log] migrated %ld v1 records to %s\n", (long)m, LOG_PATH);
  else if (m < 0) Serial.printf("[log] v1 migration failed (%ld), still serving v1 files\n", (long)m);
  evRecover(LittleFS);
  refreshFsInfo();
  Serial.printf("[fs] %lu / %lu bytes used, %u events\n", (unsigned long)fsUsed,
                (unsigned long)fsTotal, evCount(LittleFS));
}

// ---------------------------------------------------------------- MQTT
String mqttStatusTopic() { return String(cfg.topic) + "/status"; }

void mqttEnsureConnected() {
  if (!cfg.enabled || cfg.host[0] == '\0' || WiFi.status() != WL_CONNECTED) return;
  if (mqtt.connected()) { mqttBackoffMs = 5000; return; }
  uint32_t now = millis();
  if ((int32_t)(now - nextMqttAttemptMs) < 0) return;

  mqtt.setServer(cfg.host, cfg.port);
  String clientId = String(cfg.name) + "-" + String(ESP.getChipId(), HEX);
  String willTopic = mqttStatusTopic();
  bool ok;
  if (cfg.user[0])
    ok = mqtt.connect(clientId.c_str(), cfg.user, cfg.pass,
                      willTopic.c_str(), 0, true, "offline");
  else
    ok = mqtt.connect(clientId.c_str(), willTopic.c_str(), 0, true, "offline");

  if (ok) {
    Serial.printf("[mqtt] connected to %s:%u\n", cfg.host, cfg.port);
    mqtt.publish(willTopic.c_str(), "online", true);
    mqttBackoffMs = 5000;
    lastPublishMs = 0;  // publish promptly after (re)connect
  } else {
    Serial.printf("[mqtt] connect failed rc=%d, retry in %lu s\n",
                  mqtt.state(), (unsigned long)(mqttBackoffMs / 1000));
    nextMqttAttemptMs = now + mqttBackoffMs;
    mqttBackoffMs = min(mqttBackoffMs * 2, (uint32_t)60000);
  }
}

void mqttPub(const String& base, const char* sub, float v) {
  if (isnan(v)) return;
  char buf[16];
  snprintf(buf, sizeof(buf), "%.1f", v);
  mqtt.publish((base + sub).c_str(), buf, true);
}

void mqttPublishReadings() {
  if (!mqtt.connected() || !sensorOk) return;
  uint32_t now = millis();
  if (lastPublishMs != 0 && now - lastPublishMs < cfg.interval * 1000UL) return;
  lastPublishMs = now;
  String base(cfg.topic);
  mqttPub(base, "/temperature", lastTemp);
  mqttPub(base, "/humidity", lastHum);
  mqttPub(base, "/dewpoint", dewPointC(lastTemp, lastHum));
  if (outdoorFresh()) {
    mqttPub(base, "/outdoor/temperature", outTemp);
    mqttPub(base, "/outdoor/humidity", outHum);
    mqttPub(base, "/outdoor/dewpoint", dewPointC(outTemp, outHum));
  }
  Serial.println(F("[mqtt] published readings"));
}

// ---------------------------------------------------------------- HTTP
void sendError(int code, const __FlashStringHelper* msg) {
  String out = F("{\"error\":\"");
  out += msg;
  out += F("\"}");
  server.send(code, "application/json", out);
}

// Chunked JSON response through a small buffer: big responses can't fit in RAM.
struct ChunkedJson {
  String buf;
  ChunkedJson() {
    buf.reserve(CHUNK_LEN + LOG_ROW_MAX);
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "application/json", "");
  }
  void add(const char* s) {
    buf += s;
    if (buf.length() >= CHUNK_LEN) flush();
  }
  void add(char c) { buf += c; }
  void flush() {
    if (buf.length()) server.sendContent(buf);
    buf = "";
  }
  void end() {
    flush();
    server.sendContent("");  // terminate chunked response
  }
};

// ?since=&until= (unix ts, inclusive). False (400 sent) if malformed.
bool rangeArgs(uint32_t& since, uint32_t& until) {
  since = 0;
  until = 0;
  if ((server.hasArg("since") && !parseTs(server.arg("since").c_str(), since)) ||
      (server.hasArg("until") && !parseTs(server.arg("until").c_str(), until))) {
    sendError(400, F("since/until must be unix timestamps"));
    return false;
  }
  return true;
}

void handleRoot() {
  // Every browser accepts gzip; a quarter of the bytes on a weak link.
  server.sendHeader(F("Content-Encoding"), F("gzip"));
  server.send_P(200, "text/html", (const char*)INDEX_HTML_GZ, INDEX_HTML_GZ_LEN);
}

void putTenths(JsonDocument& doc, const char* key, float v) {
  if (isnan(v)) doc[key] = nullptr;
  else doc[key] = serialized(String(v, 1));
}

void handleStatus() {
  JsonDocument doc;
  doc["ok"] = sensorOk;
  putTenths(doc, "temp", sensorOk ? lastTemp : NAN);
  putTenths(doc, "hum", sensorOk ? lastHum : NAN);
  putTenths(doc, "dew", sensorOk ? dewPointC(lastTemp, lastHum) : NAN);
  doc["sensor"] = SENSOR_NAME;
  doc["rssi"] = WiFi.RSSI();
  doc["uptime"] = millis() / 1000;
  doc["time"] = (uint32_t)time(nullptr);
  doc["heap"] = ESP.getFreeHeap();
  doc["name"] = cfg.name;
  doc["host"] = String(cfg.name) + ".local";
  doc["version"] = FW_VERSION;
  JsonObject m = doc["mqtt"].to<JsonObject>();
  m["enabled"] = cfg.enabled;
  m["connected"] = mqtt.connected();
  if (outdoorFresh()) {
    JsonObject o = doc["outdoor"].to<JsonObject>();
    o["temp"] = serialized(String(outTemp, 1));
    o["hum"] = serialized(String(outHum, 1));
    float d = dewPointC(outTemp, outHum);
    if (isnan(d)) o["dew"] = nullptr;
    else o["dew"] = serialized(String(d, 1));
    o["age_s"] = (millis() - outFetchedMs) / 1000;
    o["place"] = cfg.place;
  } else {
    doc["outdoor"] = nullptr;
  }
  JsonObject fs = doc["fs"].to<JsonObject>();
  fs["total"] = fsTotal;
  fs["used"] = fsUsed;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleHistory() {
  // {"interval":60,"temp":[...],"hum":[...],"dew":[...]}, oldest -> newest,
  // null where no sample.
  ChunkedJson out;
  out.add("{\"interval\":60");
  char num[8];
  for (int s = 0; s < 3; s++) {
    out.add(s == 0 ? ",\"temp\":[" : s == 1 ? "],\"hum\":[" : "],\"dew\":[");
    for (uint16_t i = 0; i < HISTORY_LEN; i++) {
      uint16_t k = (histHead + i) % HISTORY_LEN;
      int16_t v = s == 0 ? histTemp[k] : s == 1 ? histHum[k] : dewPoint10(histTemp[k], histHum[k]);
      if (i) out.add(',');
      fmtTenths(num, v);
      out.add(num);
    }
  }
  out.add("]}");
  out.end();
}

void handleLog() {
  // Streams [[ts,temp,hum,dew,out_temp,out_hum,out_dew],...] oldest first,
  // optionally limited to ?since=&until=. Dew points are derived on the fly.
  uint32_t since, until;
  if (!rangeArgs(since, until)) return;
  ChunkedJson out;
  out.add('[');
  bool first = true;
  char row[LOG_ROW_MAX];
  logForEach(LittleFS, since, until, [&](const LogRec& r) {
    if (!first) out.add(',');
    first = false;
    fmtLogRow(row, r);
    out.add(row);
  });
  out.add(']');
  out.end();
}

void handleConfigGet() {
  JsonDocument doc;
  doc["name"] = cfg.name;
  doc["enabled"] = cfg.enabled;
  doc["host"] = cfg.host;
  doc["port"] = cfg.port;
  doc["user"] = cfg.user;
  doc["hasPass"] = cfg.pass[0] != '\0';
  doc["topic"] = cfg.topic;
  doc["interval"] = cfg.interval;
  if (isnan(cfg.lat)) doc["lat"] = nullptr;
  else doc["lat"] = serialized(String(cfg.lat, 5));
  if (isnan(cfg.lon)) doc["lon"] = nullptr;
  else doc["lon"] = serialized(String(cfg.lon, 5));
  doc["place"] = cfg.place;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

// hostname-safe: lowercase alnum and dashes only
void sanitizeName(const char* in, char* out, size_t outLen) {
  size_t o = 0;
  for (size_t i = 0; in[i] && o < outLen - 1; i++) {
    char c = in[i];
    if (c >= 'A' && c <= 'Z') c += 32;
    if (c == ' ' || c == '_') c = '-';
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') out[o++] = c;
  }
  out[o] = '\0';
  if (o == 0) strlcpy(out, "mycasita", outLen);
}

// lat/lon in the body: number = set, null = clear (outdoor off), omitted = keep.
bool coordArg(JsonDocument& doc, const char* key, float limit, float& out) {
  if (doc[key].isUnbound()) return true;
  if (doc[key].isNull()) { out = NAN; return true; }
  if (!doc[key].is<float>()) return false;
  float f = doc[key].as<float>();
  if (isnan(f) || f < -limit || f > limit) return false;
  out = f;
  return true;
}

void handleConfigPost() {
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) != DeserializationError::Ok) {
    server.send(400, "application/json", F("{\"error\":\"bad json\"}"));
    return;
  }
  float lat = cfg.lat, lon = cfg.lon;
  if (!coordArg(doc, "lat", 90, lat) || !coordArg(doc, "lon", 180, lon)) {
    sendError(400, F("lat must be -90..90 and lon -180..180, or null"));
    return;
  }
  // Every field only changes when present in the body (the UI sends all).
  bool rename = false;
  if (doc["name"].is<const char*>()) {
    char newName[32];
    sanitizeName(doc["name"] | "", newName, sizeof(newName));
    if (strcmp(newName, cfg.name) != 0) {
      strlcpy(cfg.name, newName, sizeof(cfg.name));
      rename = true;
    }
  }
  if (!doc["enabled"].isNull()) cfg.enabled = doc["enabled"] | false;
  if (!doc["host"].isNull()) strlcpy(cfg.host, doc["host"] | "", sizeof(cfg.host));
  if (!doc["port"].isNull()) cfg.port = doc["port"] | 1883;
  if (!doc["user"].isNull()) strlcpy(cfg.user, doc["user"] | "", sizeof(cfg.user));
  const char* pass = doc["pass"] | "";
  if (pass[0]) strlcpy(cfg.pass, pass, sizeof(cfg.pass));  // empty = keep old
  if (!doc["topic"].isNull()) strlcpy(cfg.topic, doc["topic"] | "mycasita", sizeof(cfg.topic));
  if (!doc["interval"].isNull()) cfg.interval = constrain((int)(doc["interval"] | 60), 5, 3600);
  if (!doc["place"].isNull()) {
    strlcpy(cfg.place, doc["place"] | "", sizeof(cfg.place));
    utf8Trim(cfg.place);
  }
  bool moved = !(lat == cfg.lat || (isnan(lat) && isnan(cfg.lat))) ||
               !(lon == cfg.lon || (isnan(lon) && isnan(cfg.lon)));
  cfg.lat = lat;
  cfg.lon = lon;
  if (moved) {  // new location: old values no longer apply, fetch now
    outValid = false;
    nextOutdoorMs = millis();
    outdoorBackoffMs = OUTDOOR_RETRY_MS;
  }
  saveConfig();
  mqtt.disconnect();          // reconnect with the new settings
  nextMqttAttemptMs = 0;
  mqttBackoffMs = 5000;
  if (rename) {
    server.send(200, "application/json", F("{\"ok\":true,\"reboot\":true}"));
    Serial.printf("[cfg] renamed to '%s', restarting\n", cfg.name);
    delay(300);  // let the response flush
    ESP.restart();
  }
  server.send(200, "application/json", F("{\"ok\":true}"));
}

// ---------------------------------------------------------------- events
void sendEvResult(EvResult r) {
  switch (r) {
    case EV_OK: server.send(200, "application/json", F("{\"ok\":true}")); break;
    case EV_EMPTY: sendError(400, F("text must not be empty")); break;
    case EV_TOO_LONG: sendError(400, F("text longer than 100 bytes")); break;
    case EV_BAD_UTF8: sendError(400, F("text is not valid UTF-8")); break;
    case EV_NOT_FOUND: sendError(404, F("no such event")); break;
    case EV_FULL: sendError(409, F("event limit reached (500), delete some first")); break;
    default: sendError(500, F("flash write failed")); break;
  }
}

// A rewrite needs room for a full temp copy of the events file.
bool evHaveSpace() {
  if (fsFree() >= evFileSize(LittleFS) + sizeof(EventRec) + LOG_FS_MARGIN) return true;
  sendError(507, F("filesystem full"));
  return false;
}

// Optional "ts" in a body: absent = ok (hasTs false), else a sane unix time.
bool evTsArg(JsonDocument& doc, bool& hasTs, uint32_t& ts) {
  hasTs = !doc["ts"].isUnbound();
  if (!hasTs) return true;
  if (!doc["ts"].is<uint32_t>() || doc["ts"].as<uint32_t>() < TIME_VALID_AFTER) return false;
  ts = doc["ts"].as<uint32_t>();
  return true;
}

bool evIdArg(uint32_t& id) {
  if (parseTs(server.pathArg(0).c_str(), id) && id) return true;
  sendError(400, F("bad event id"));
  return false;
}

// User events from flash merged in time order with sunrise/sunset events
// generated for the configured location (kind "sunrise"/"sunset", id null;
// never stored). ?auto=0 leaves the sun events out. Without since/until they
// cover the span of the log up to now; any range is capped to its last
// 400 days so a careless query can't stream decades of them.
void handleEventsGet() {
  uint32_t since, until;
  if (!rangeArgs(since, until)) return;
  bool sunOn = outdoorConfigured() && server.arg("auto") != "0";
  uint32_t a0 = since, a1 = until;
  if (sunOn) {
    if (!a0) a0 = logFirstTs(LittleFS);
    if (!a1) {
      time_t now = time(nullptr);
      a1 = now >= TIME_VALID_AFTER ? (uint32_t)now : logLastTs(LittleFS);
    }
    if (a1 > SUN_MAX_SPAN_S && a0 < a1 - SUN_MAX_SPAN_S) a0 = a1 - SUN_MAX_SPAN_S;
    sunOn = a0 && a0 <= a1;
  }
  SunEvents sun(cfg.lat, cfg.lon, a0, a1);
  SunEvt se;
  bool haveSun = sunOn && sun.next(se);

  ChunkedJson out;
  out.add('[');
  bool first = true;
  char* row = new char[EVENT_JSON_MAX];  // ~670 B: too big for the 4 kB stack
  auto emitSun = [&]() {
    if (!first) out.add(',');
    first = false;
    fmtSunEventJson(row, EVENT_JSON_MAX, se);
    out.add(row);
    haveSun = sun.next(se);
  };
  evForEach(LittleFS, since, until, [&](const EventRec& e) {
    while (haveSun && se.ts <= e.ts) emitSun();
    if (!first) out.add(',');
    first = false;
    fmtEventJson(row, EVENT_JSON_MAX, e);
    out.add(row);
  });
  while (haveSun) emitSun();
  delete[] row;
  out.add(']');
  out.end();
}

void handleEventGet() {
  uint32_t id;
  if (!evIdArg(id)) return;
  EventRec e;
  if (!evFind(LittleFS, id, e)) { sendEvResult(EV_NOT_FOUND); return; }
  String out;
  out.reserve(EVENT_JSON_MAX);
  char* row = new char[EVENT_JSON_MAX];
  fmtEventJson(row, EVENT_JSON_MAX, e);
  out = row;
  delete[] row;
  server.send(200, "application/json", out);
}

void handleEventPost() {
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) != DeserializationError::Ok ||
      !doc.is<JsonObject>()) {
    sendError(400, F("bad json"));
    return;
  }
  if (!doc["text"].is<const char*>()) { sendError(400, F("text is required")); return; }
  bool hasTs;
  uint32_t ts = 0;
  if (!evTsArg(doc, hasTs, ts)) { sendError(400, F("ts must be a unix timestamp")); return; }
  if (!hasTs) {
    time_t now = time(nullptr);
    if (now < TIME_VALID_AFTER) { sendError(503, F("clock not synced yet, send ts")); return; }
    ts = (uint32_t)now;
  }
  char text[EVENT_TEXT_MAX];
  uint8_t len;
  EvResult r = evNormalizeText(doc["text"].as<const char*>(), text, &len);
  if (r != EV_OK) { sendEvResult(r); return; }
  if (!evHaveSpace()) return;
  uint32_t id = 0;
  r = evAdd(LittleFS, ts, text, len, &id);
  refreshFsInfo();
  if (r != EV_OK) { sendEvResult(r); return; }
  char out[64];
  snprintf(out, sizeof(out), "{\"ok\":true,\"id\":%lu,\"ts\":%lu}", (unsigned long)id,
           (unsigned long)ts);
  server.send(201, "application/json", out);
}

void handleEventPut() {
  uint32_t id;
  if (!evIdArg(id)) return;
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) != DeserializationError::Ok ||
      !doc.is<JsonObject>()) {
    sendError(400, F("bad json"));
    return;
  }
  bool hasTs;
  uint32_t ts = 0;
  if (!evTsArg(doc, hasTs, ts)) { sendError(400, F("ts must be a unix timestamp")); return; }
  bool hasText = !doc["text"].isUnbound();
  if (hasText && !doc["text"].is<const char*>()) { sendError(400, F("text must be a string")); return; }
  if (!hasTs && !hasText) { sendError(400, F("nothing to update: send text and/or ts")); return; }
  char text[EVENT_TEXT_MAX];
  uint8_t len = 0;
  if (hasText) {
    EvResult r = evNormalizeText(doc["text"].as<const char*>(), text, &len);
    if (r != EV_OK) { sendEvResult(r); return; }
  }
  if (!evHaveSpace()) return;
  EvResult r = evUpdate(LittleFS, id, hasTs, ts, hasText ? text : nullptr, len);
  refreshFsInfo();
  sendEvResult(r);
}

void handleEventDelete() {
  uint32_t id;
  if (!evIdArg(id)) return;
  if (!evHaveSpace()) return;
  EvResult r = evDelete(LittleFS, id);
  refreshFsInfo();
  sendEvResult(r);
}

// ---------------------------------------------------------------- setup/loop
void setup() {
  Serial.begin(115200);
#if defined(SENSOR_SHT30)
  Serial.printf("\n\nMyCasita v%s (SHT30 at I2C 0x%02X)\n", FW_VERSION, SHT30_ADDR);
#else
  Serial.printf("\n\nMyCasita v%s (%s on pin %d)\n", FW_VERSION, SENSOR_NAME, SENSOR_PIN);
#endif

  for (uint16_t i = 0; i < HISTORY_LEN; i++) histTemp[i] = histHum[i] = INT16_MIN;

  if (!LittleFS.begin()) {
    Serial.println(F("[fs] mount failed, formatting"));
    LittleFS.format();
    LittleFS.begin();
  }
  loadConfig();
  storageBegin();

  sensorBegin();

  WiFi.hostname(cfg.name);

#if defined(WIFI_SSID) && defined(WIFI_PASS)
  // Seed credentials whenever the build flags change; the portal owns them otherwise.
  {
    String want = String(WIFI_SSID) + "\n" + WIFI_PASS;
    String have;
    File m = LittleFS.open("/wifi_seeded", "r");
    if (m) { have = m.readString(); m.close(); }
    if (have != want) {
      Serial.println(F("[wifi] seeding credentials from build flags"));
      WiFi.persistent(true);
      WiFi.mode(WIFI_STA);
      WiFi.begin(WIFI_SSID, WIFI_PASS);
      m = LittleFS.open("/wifi_seeded", "w");
      if (m) { m.print(want); m.close(); }
    }
  }
#endif

  wifiDiscHandler = WiFi.onStationModeDisconnected(
      [](const WiFiEventStationModeDisconnected& e) {
        Serial.printf("[wifi] disconnected from '%s', reason %d\n",
                      e.ssid.c_str(), (int)e.reason);
      });

  WiFi.mode(WIFI_STA);
  // No modem sleep: the radio stays awake, so requests are answered at once
  // instead of after the next DTIM beacon. Costs ~70 mA, fine on USB power.
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  Serial.println(F("[wifi] visible networks:"));
  int n = WiFi.scanNetworks(false, true);  // include hidden SSIDs
  for (int i = 0; i < n; i++)
    Serial.printf("[wifi]   %-28s ch%-2d %d dBm%s\n", WiFi.SSID(i).c_str(),
                  WiFi.channel(i), WiFi.RSSI(i),
                  WiFi.encryptionType(i) == ENC_TYPE_NONE ? " (open)" : "");
  WiFi.scanDelete();

  WiFiManager wm;
  wm.setConfigPortalTimeout(180);
  wm.setConnectTimeout(25);
  wm.setTitle("MyCasita");
  char apName[32];
  snprintf(apName, sizeof(apName), "%.20s-Setup-%04X", cfg.name,
           (uint16_t)(ESP.getChipId() & 0xFFFF));
  if (!wm.autoConnect(apName)) {
    Serial.println(F("[wifi] portal timed out, restarting"));
    ESP.restart();
  }
  Serial.printf("[wifi] connected to %s, IP %s\n",
                WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());

  if (MDNS.begin(cfg.name)) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("[mdns] http://%s.local\n", cfg.name);
  }

  configTime(0, 0, "pool.ntp.org", "time.google.com");
  Serial.print(F("[ntp] syncing"));
  for (int i = 0; i < 32 && time(nullptr) < TIME_VALID_AFTER; i++) {
    delay(250);
    Serial.print('.');
  }
  Serial.printf("\n[ntp] %s, epoch %lu\n",
                time(nullptr) >= TIME_VALID_AFTER ? "synced" : "NOT synced (will retry in background)",
                (unsigned long)time(nullptr));
  seedHistoryFromLog();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/history", HTTP_GET, handleHistory);
  server.on("/api/log", HTTP_GET, handleLog);
  server.on("/openapi.json", HTTP_GET,
            []() { server.send_P(200, "application/json", OPENAPI_JSON); });
  server.on("/api/config", HTTP_GET, handleConfigGet);
  server.on("/api/config", HTTP_POST, handleConfigPost);
  server.on("/api/events", HTTP_GET, handleEventsGet);
  server.on("/api/events", HTTP_POST, handleEventPost);
  server.on(UriBraces("/api/events/{}"), HTTP_GET, handleEventGet);
  server.on(UriBraces("/api/events/{}"), HTTP_PUT, handleEventPut);
  server.on(UriBraces("/api/events/{}"), HTTP_DELETE, handleEventDelete);
  server.onNotFound([]() { server.send(404, "text/plain", F("not found")); });
  server.begin();
  Serial.println(F("[http] server started"));

  ArduinoOTA.setHostname(cfg.name);
#ifdef OTA_PASS
  ArduinoOTA.setPassword(OTA_PASS);
#endif
  ArduinoOTA.onStart([]() {
    LittleFS.end();  // don't let an update race the filesystem
    Serial.println(F("[ota] update starting"));
  });
  ArduinoOTA.onEnd([]() { Serial.println(F("\n[ota] done, rebooting")); });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    Serial.printf("[ota] %u%%\r", done * 100 / total);
  });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("[ota] error %u\n", e); });
  ArduinoOTA.begin();
  Serial.println(F("[ota] ready"));

  readSensor();
  lastSensorMs = millis();
  lastHistoryMs = millis();
}

void loop() {
  uint32_t now = millis();

  if (now - lastSensorMs >= SENSOR_INTERVAL_MS) {
    lastSensorMs = now;
    readSensor();
  }
  if (now - lastHistoryMs >= HISTORY_INTERVAL_MS) {
    lastHistoryMs = now;
    recordHistory();
  }
  if ((!loggedOnce && sensorOk) || now - lastLogMs >= LOG_INTERVAL_MS) {
    lastLogMs = now;
    logSample();
  }

  server.handleClient();
  MDNS.update();
  ArduinoOTA.handle();

  fetchOutdoor();

  if (cfg.enabled) {
    mqttEnsureConnected();
    mqtt.loop();
    mqttPublishReadings();
  }
}
