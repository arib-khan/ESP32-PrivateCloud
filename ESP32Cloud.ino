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
  else Serial.println("Storage NOT mounted. Nothing was erased.\n"
                      "On a new board type:  format yes   (erases the storage area)");
  Serial.printf("Setup code / AP password: %s\n", Auth::apPassword().c_str());
}

static void command(const String &c) {
  if (c == "info") { printInfo(); Remote::printStatus(); }
  else if (c == "format yes") {
    if (storage().mounted()) Serial.println("Refused: storage is mounted and healthy.");
    else if (storage().format()) { Serial.println("Formatted. Restarting."); delay(500); ESP.restart(); }
    else Serial.println("Format failed or not supported for this storage.");
  } else if (c == "reset yes") {
    Auth::factoryReset();
    Serial.println("Passwords and Wi-Fi erased (files kept). Restarting.");
    delay(500);
    ESP.restart();
  } else if (c.length()) Serial.println("Commands: info | format yes | reset yes");
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Net::begin();
  Auth::begin();
  if (storage().begin()) cleanPartialUploads();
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
