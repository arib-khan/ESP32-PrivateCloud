#include "net.h"
#include "auth.h"
#include "config.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <Preferences.h>

namespace {
Preferences prefs;
String ssid, pass;
bool ap = false, wasUp = false;
uint32_t downSince = 0, upSince = 0, lastRetry = 0;
volatile uint32_t applyAt = 0;

void connectSta() {
  if (ssid.length()) WiFi.begin(ssid.c_str(), pass.c_str());
  lastRetry = millis();
}
void startAp() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.setAutoReconnect(false);  // constant scanning would disturb AP clients
  ap = WiFi.softAP(AP_SSID, Auth::apPassword().c_str());
  Serial.printf("\nSetup network: %s\nPassword / setup code: %s\nOpen http://%s\n",
                AP_SSID, Auth::apPassword().c_str(), WiFi.softAPIP().toString().c_str());
}
void stopAp() {
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  ap = false;
}
}  // namespace

namespace Net {
void begin() {  // turns the radio on so the random generator has entropy
  WiFi.persistent(false);
  WiFi.setHostname(HOSTNAME);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  prefs.begin("cloudwifi", false);
  ssid = prefs.getString("ssid", "");
  pass = prefs.getString("pass", "");
}
void startNetworking() {
  WiFi.setAutoReconnect(true);
  if (ssid.length()) connectSta();
  else startAp();
  downSince = millis();
}
void saveCredentials(const String &s, const String &p) {
  ssid = s;
  pass = p;
  prefs.putString("ssid", s);
  prefs.putString("pass", p);
  applyAt = millis() + 1500;  // let the HTTP reply reach the browser first
}
bool apActive() { return ap; }

void loop() {
  if (applyAt && (int32_t)(millis() - applyAt) >= 0) {
    applyAt = 0;
    WiFi.disconnect();
    delay(200);
    connectSta();
    wasUp = false;
    downSince = millis();
  }
  if (WiFi.status() == WL_CONNECTED) {
    if (!wasUp) {
      wasUp = true;
      upSince = millis();
      MDNS.end();
      if (MDNS.begin(HOSTNAME)) MDNS.addService("http", "tcp", HTTP_PORT);
      Serial.printf("\nConnected. Open http://%s  or  http://%s.local\n",
                    WiFi.localIP().toString().c_str(), HOSTNAME);
    }
    if (ap && millis() - upSince > 60000 && WiFi.softAPgetStationNum() == 0) stopAp();
    return;
  }
  if (wasUp) { wasUp = false; downSince = lastRetry = millis(); Serial.println("Wi-Fi lost"); }
  if (!ap && millis() - downSince > 30000) startAp();
  if (millis() - lastRetry > 30000 && (!ap || WiFi.softAPgetStationNum() == 0)) {
    WiFi.disconnect();
    connectSta();
  }
}
}  // namespace Net
