// ESP32-S3 personal cloud. Arduino-ESP32 core 3.x, remote access via the bundled MicroLink library.
#include "auth.h"
#include "config.h"
#include "net.h"
#include "remote.h"
#include "storage.h"
#include "web.h"
#include <esp_flash.h>

static String line;

static void printInfo() {
  uint32_t flash = 0;
  esp_flash_get_physical_size(nullptr, &flash);
  uint64_t total = 0, used = 0;
  bool m = storage().usage(total, used);
  Serial.printf("\nFlash chip: %u MB (firmware configured for %u MB)\n", (unsigned)(flash >> 20),
                (unsigned)(ESP.getFlashChipSize() >> 20));
  if (m) Serial.printf("%s: %llu KB used of %llu KB\n", storage().name(), used / 1024, total / 1024);
  else Serial.println(storage().problem());
  Serial.printf("Setup code / AP password: %s\n", Auth::apPassword().c_str());
}

static void command(const String &c) {
  if (c == "info") { printInfo(); Remote::printStatus(); }
#if STORAGE_BACKEND == STORAGE_LITTLEFS
  else if (c == "format yes") {
    if (storage().mounted()) Serial.println("Refused: storage is mounted.");
    else if (storage().format()) ESP.restart();
    else Serial.println("LittleFS format failed.");
  }
#endif
  else if (c == "reset yes") {
    Auth::factoryReset();
    Serial.println("Passwords and Wi-Fi erased (files kept). Restarting.");
    delay(500);
    ESP.restart();
  } else if (c.length()) Serial.println("Commands: info | reset yes");
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Net::begin();
  Auth::begin();
  storage().begin();
#if STORAGE_BACKEND != STORAGE_USB_MSC
  cleanPartialUploads();
#endif
  printInfo();
  Net::startNetworking();
  if (!startWebServer()) Serial.println("Web server failed to start");
}

void loop() {

  Net::loop();
  Remote::loop();
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') { line.trim(); command(line); line = ""; }
    else if (line.length() < 40) line += c;
  }
  delay(10);
}
