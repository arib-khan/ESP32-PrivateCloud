#pragma once
#include <Arduino.h>

namespace Net {
void begin();
void startNetworking();
void loop();
void saveCredentials(const String &ssid, const String &pass);  // applied shortly after
bool apActive();
}
