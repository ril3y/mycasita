// MyCasita — Wemos D1 mini + DHT shield temperature/humidity logger.
// Web UI on http://mycasita.local, optional MQTT publishing (configured via UI).
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <ArduinoOTA.h>
#include <WiFiManager.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <DHT.h>
#include <time.h>
#include "web_ui.h"
#include "openapi.h"

#ifndef SENSOR_PIN
#define SENSOR_PIN D4
#endif
#ifndef SENSOR_TYPE
#define SENSOR_TYPE DHT11
#endif

static const char FW_VERSION[] = "1.3.0";
static const char CONFIG_PATH[] = "/config.json";

static const uint32_t SENSOR_INTERVAL_MS  = 5000;   // DHT11 minimum is ~2 s
static const uint32_t HISTORY_INTERVAL_MS = 60000;  // one point per minute
static const uint16_t HISTORY_LEN         = 180;    // 3 hours

// Persistent log: one record / 5 min into LittleFS, two-file ring.
// 2016 records = 1 week per file -> 1-2 weeks retained in ~32 kB.
static const char LOG_PATH[]     = "/log.bin";
static const char LOG_OLD_PATH[] = "/log.old.bin";
static const uint32_t LOG_INTERVAL_MS   = 300000;
static const uint16_t LOG_ROTATE_RECORDS = 2016;
static const time_t   TIME_VALID_AFTER  = 1600000000;  // sanity floor for NTP time

struct __attribute__((packed)) LogRec {
  uint32_t ts;   // unix epoch, UTC
  int16_t  t10;  // temperature * 10
  int16_t  h10;  // humidity * 10
};

DHT dht(SENSOR_PIN, SENSOR_TYPE);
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

uint32_t lastPublishMs = 0;
uint32_t nextMqttAttemptMs = 0;
uint32_t mqttBackoffMs = 5000;

WiFiEventHandler wifiDiscHandler;

// ---------------------------------------------------------------- config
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
  File f = LittleFS.open(CONFIG_PATH, "w");
  if (!f) { Serial.println(F("[cfg] save failed")); return; }
  serializeJson(doc, f);
  f.close();
  Serial.println(F("[cfg] saved"));
}

// ---------------------------------------------------------------- sensor
void readSensor() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) {
    sensorOk = false;
    Serial.println(F("[dht] read failed"));
    return;
  }
  lastTemp = t;
  lastHum = h;
  sensorOk = true;
  Serial.printf("[dht] %.1f degC  %.0f %%RH\n", t, h);
}

void recordHistory() {
  histTemp[histHead] = sensorOk ? (int16_t)lroundf(lastTemp * 10) : INT16_MIN;
  histHum[histHead]  = sensorOk ? (int16_t)lroundf(lastHum * 10)  : INT16_MIN;
  histHead = (histHead + 1) % HISTORY_LEN;
}

// ---------------------------------------------------------------- flash log
void logSample() {
  if (!sensorOk) return;
  time_t now = time(nullptr);
  if (now < TIME_VALID_AFTER) return;  // wait for NTP
  LogRec r = {(uint32_t)now, (int16_t)lroundf(lastTemp * 10),
              (int16_t)lroundf(lastHum * 10)};
  File f = LittleFS.open(LOG_PATH, "a");
  if (!f) { Serial.println(F("[log] append failed")); return; }
  f.write((uint8_t*)&r, sizeof(r));
  size_t records = f.size() / sizeof(LogRec);
  f.close();
  loggedOnce = true;
  if (records >= LOG_ROTATE_RECORDS) {
    LittleFS.remove(LOG_OLD_PATH);
    LittleFS.rename(LOG_PATH, LOG_OLD_PATH);
    Serial.println(F("[log] rotated"));
  }
}

// After a reboot, refill the 3 h RAM ring from the flash log so the live
// chart isn't empty. 5-min log samples step-fill their minute slots.
void seedHistoryFromLog() {
  time_t now = time(nullptr);
  if (now < TIME_VALID_AFTER) return;
  const char* paths[2] = {LOG_OLD_PATH, LOG_PATH};
  uint16_t seeded = 0;
  for (int p = 0; p < 2; p++) {
    File f = LittleFS.open(paths[p], "r");
    if (!f) continue;
    LogRec r;
    while (f.read((uint8_t*)&r, sizeof(r)) == sizeof(r)) {
      int32_t ageMin = (int32_t)((now - (time_t)r.ts) / 60);
      if (ageMin < 0 || ageMin >= HISTORY_LEN) continue;
      for (int k = 0; k < 5; k++) {
        int32_t m = ageMin - k;
        if (m < 0) break;
        uint16_t idx = (histHead + (HISTORY_LEN - 1 - m)) % HISTORY_LEN;
        histTemp[idx] = r.t10;
        histHum[idx] = r.h10;
        seeded++;
      }
    }
    f.close();
  }
  if (seeded) Serial.printf("[log] seeded %u history slots from flash\n", seeded);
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

void mqttPublishReadings() {
  if (!mqtt.connected() || !sensorOk) return;
  uint32_t now = millis();
  if (lastPublishMs != 0 && now - lastPublishMs < cfg.interval * 1000UL) return;
  lastPublishMs = now;
  String base(cfg.topic);
  char buf[16];
  snprintf(buf, sizeof(buf), "%.1f", lastTemp);
  mqtt.publish((base + "/temperature").c_str(), buf, true);
  snprintf(buf, sizeof(buf), "%.0f", lastHum);
  mqtt.publish((base + "/humidity").c_str(), buf, true);
  Serial.println(F("[mqtt] published readings"));
}

// ---------------------------------------------------------------- HTTP
void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleStatus() {
  JsonDocument doc;
  doc["ok"] = sensorOk;
  if (sensorOk) {
    doc["temp"] = serialized(String(lastTemp, 1));
    doc["hum"] = serialized(String(lastHum, 1));
  } else {
    doc["temp"] = nullptr;
    doc["hum"] = nullptr;
  }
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
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleHistory() {
  // Oldest -> newest; null where no sample. Built by hand to keep RAM low.
  String out;
  out.reserve(3200);
  out = F("{\"interval\":60,\"temp\":[");
  for (uint16_t i = 0; i < HISTORY_LEN; i++) {
    int16_t v = histTemp[(histHead + i) % HISTORY_LEN];
    if (i) out += ',';
    if (v == INT16_MIN) out += F("null");
    else out += String(v / 10.0f, 1);
  }
  out += F("],\"hum\":[");
  for (uint16_t i = 0; i < HISTORY_LEN; i++) {
    int16_t v = histHum[(histHead + i) % HISTORY_LEN];
    if (i) out += ',';
    if (v == INT16_MIN) out += F("null");
    else out += String(v / 10.0f, 0);
  }
  out += F("]}");
  server.send(200, "application/json", out);
}

void handleLog() {
  // Streams [[ts,temp,hum],...] from both ring files, oldest first.
  // Chunked: the full log (~95 kB of JSON) can't fit in RAM.
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  String chunk;
  chunk.reserve(2600);
  chunk = "[";
  bool first = true;
  const char* paths[2] = {LOG_OLD_PATH, LOG_PATH};
  for (int p = 0; p < 2; p++) {
    File f = LittleFS.open(paths[p], "r");
    if (!f) continue;
    LogRec r;
    while (f.read((uint8_t*)&r, sizeof(r)) == sizeof(r)) {
      if (!first) chunk += ',';
      first = false;
      chunk += '[';
      chunk += String(r.ts);
      chunk += ',';
      chunk += String(r.t10 / 10.0f, 1);
      chunk += ',';
      chunk += String(r.h10 / 10.0f, 0);
      chunk += ']';
      if (chunk.length() > 2048) {
        server.sendContent(chunk);
        chunk = "";
      }
    }
    f.close();
  }
  chunk += ']';
  server.sendContent(chunk);
  server.sendContent("");  // terminate chunked response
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

void handleConfigPost() {
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) != DeserializationError::Ok) {
    server.send(400, "application/json", F("{\"error\":\"bad json\"}"));
    return;
  }
  bool rename = false;
  if (doc["name"].is<const char*>()) {
    char newName[32];
    sanitizeName(doc["name"] | "", newName, sizeof(newName));
    if (strcmp(newName, cfg.name) != 0) {
      strlcpy(cfg.name, newName, sizeof(cfg.name));
      rename = true;
    }
  }
  cfg.enabled = doc["enabled"] | false;
  strlcpy(cfg.host, doc["host"] | "", sizeof(cfg.host));
  cfg.port = doc["port"] | 1883;
  strlcpy(cfg.user, doc["user"] | "", sizeof(cfg.user));
  const char* pass = doc["pass"] | "";
  if (pass[0]) strlcpy(cfg.pass, pass, sizeof(cfg.pass));  // empty = keep old
  strlcpy(cfg.topic, doc["topic"] | "mycasita", sizeof(cfg.topic));
  cfg.interval = constrain((int)(doc["interval"] | 60), 5, 3600);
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

// ---------------------------------------------------------------- setup/loop
void setup() {
  Serial.begin(115200);
  Serial.printf("\n\nMyCasita v%s (DHT%d on pin %d)\n", FW_VERSION, SENSOR_TYPE, SENSOR_PIN);

  for (uint16_t i = 0; i < HISTORY_LEN; i++) histTemp[i] = histHum[i] = INT16_MIN;

  if (!LittleFS.begin()) {
    Serial.println(F("[fs] mount failed, formatting"));
    LittleFS.format();
    LittleFS.begin();
  }
  loadConfig();

  dht.begin();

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

  if (cfg.enabled) {
    mqttEnsureConnected();
    mqtt.loop();
    mqttPublishReadings();
  }
}
