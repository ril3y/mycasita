// Temporary WiFi diagnostic: tries connect strategies against the IoT AP
// and logs disconnect reasons. Built only by the wifitest env.
#include <Arduino.h>
#include <ESP8266WiFi.h>

#if !defined(WIFI_SSID) || !defined(WIFI_PASS)
#error "wifitest needs WIFI_SSID and WIFI_PASS in secrets.ini"
#endif
static const char* SSID = WIFI_SSID;
static const char* PASS = WIFI_PASS;
// AP to pin in the BSSID attempts; set WIFI_BSSID in secrets.ini build_flags,
// e.g. -D WIFI_BSSID=0xAA,0xBB,0xCC,0xDD,0xEE,0xFF
#ifndef WIFI_BSSID
#define WIFI_BSSID 0, 0, 0, 0, 0, 0
#endif
static uint8_t BSSID[6] = {WIFI_BSSID};

WiFiEventHandler h;

bool tryConnect(const char* label, bool pin, WiFiPhyMode_t phy) {
  Serial.printf("\n--- %s ---\n", label);
  WiFi.disconnect(true);
  delay(300);
  WiFi.mode(WIFI_STA);
  WiFi.setPhyMode(phy);
  if (pin) WiFi.begin(SSID, PASS, 1, BSSID);
  else     WiFi.begin(SSID, PASS);
  uint32_t t0 = millis();
  while (millis() - t0 < 20000) {
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("CONNECTED in %lu ms, IP %s, RSSI %d dBm\n",
                    (unsigned long)(millis() - t0),
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
      return true;
    }
    delay(100);
  }
  Serial.printf("failed (status %d)\n", (int)WiFi.status());
  return false;
}

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println(F("\n\nwifi diagnostic"));
  WiFi.persistent(false);  // don't clobber the saved credentials
  h = WiFi.onStationModeDisconnected(
      [](const WiFiEventStationModeDisconnected& e) {
        Serial.printf("  reason %d\n", (int)e.reason);
      });
  if (tryConnect("plain, 11N", false, WIFI_PHY_MODE_11N)) return;
  if (tryConnect("pinned BSSID ch1, 11N", true, WIFI_PHY_MODE_11N)) return;
  if (tryConnect("plain, 11G", false, WIFI_PHY_MODE_11G)) return;
  if (tryConnect("pinned BSSID ch1, 11G", true, WIFI_PHY_MODE_11G)) return;
  Serial.println(F("\nALL ATTEMPTS FAILED"));
}

void loop() { delay(1000); }
