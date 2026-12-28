#pragma once
// ---- Storage backend: choose ONE ----
#define STORAGE_USB_MSC 1
#define STORAGE_SD_SPI   2
#define STORAGE_LITTLEFS 3
#ifndef STORAGE_BACKEND
#define STORAGE_BACKEND  STORAGE_USB_MSC
#endif

// SD card wiring (only used with STORAGE_SD_SPI). Change to match your board.
#define SD_PIN_CS   10
#define SD_PIN_MOSI 11
#define SD_PIN_SCK  12
#define SD_PIN_MISO 13

#define HOSTNAME        "esp-cloud"      // http://esp-cloud.local
#define AP_SSID         "ESP-Cloud-Setup"
#define HTTP_PORT       80

// ---- Access from anywhere (Tailscale) ----
#define REMOTE_ACCESS      1     // 0 = local network only
#define TAILSCALE_AUTH_KEY ""    // leave empty to log in with a link shown in Serial Monitor

#define MAX_CHUNK       32768            // must match CHUNK in web/app.js
#define IO_BUF          4096             // RAM used to move file data
#define SPACE_RESERVE   16384            // keep free so the filesystem can still work
#define SESSION_IDLE_MS (12UL * 60UL * 60UL * 1000UL)
#define PBKDF2_ROUNDS   10000
