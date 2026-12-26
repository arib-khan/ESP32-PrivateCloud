#include "remote.h"
#include "config.h"
#include <Arduino.h>

#if REMOTE_ACCESS
#include <WiFi.h>
#include <microlink.h>

namespace {
microlink_t *ml = nullptr;
bool failed = false, wasOnline = false;
int last = -1;
String lastIp;

void report() {
  microlink_state_t s = microlink_get_state(ml);
  if (s == ML_STATE_CONNECTED) {
    char ip[16];
    microlink_ip_to_str(microlink_get_vpn_ip(ml), ip);
    Serial.printf("\nRemote access ready: http://%s  (from devices signed in to your Tailscale account)\n", ip);
  } else if (s == ML_STATE_NEEDS_LOGIN) {
    static char url[MICROLINK_AUTH_URL_MAX];
    if (microlink_get_auth_url(ml, url, sizeof url) == ESP_OK)
      Serial.printf("\nOpen this link to add the board to YOUR Tailscale account:\n%s\n", url);
  } else if (s == ML_STATE_AUTH_FAILED) {
    Serial.println("Remote access: Tailscale rejected the key or it expired.");
  } else {
    Serial.println("Remote access: connecting...");
  }
}
bool start() {
  if (!psramFound()) Serial.println("Warning: no PSRAM detected. Set Tools > PSRAM; remote access may fail without it.");
  static microlink_config_t cfg = {};
  cfg.auth_key = TAILSCALE_AUTH_KEY;
  cfg.device_name = HOSTNAME;
  ml = microlink_init(&cfg);
  return ml && microlink_start(ml) == ESP_OK;
}
}  // namespace

namespace Remote {
void loop() {
  if (failed) return;
  bool online = WiFi.status() == WL_CONNECTED;
  if (!ml) {
    if (online && !start()) { failed = true; Serial.println("Remote access could not start."); }
    wasOnline = online;
    return;
  }
  String ip = online ? WiFi.localIP().toString() : String();
  if (online && lastIp.length() && (!wasOnline || ip != lastIp)) microlink_rebind(ml);
  if (online) lastIp = ip;
  wasOnline = online;
  int s = microlink_get_state(ml);
  if (s != last) { last = s; report(); }
}
void printStatus() {
  if (ml) report();
  else Serial.println("Remote access: waiting for Wi-Fi.");
}
}  // namespace Remote
#else
namespace Remote {
void loop() {}
void printStatus() {}
}
#endif
