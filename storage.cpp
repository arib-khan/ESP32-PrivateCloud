#include "storage.h"
#include "config.h"

#if STORAGE_BACKEND == STORAGE_LITTLEFS
#include <LittleFS.h>
#include <esp_littlefs.h>

class LittleFsStorage : public Storage {
 public:
  bool begin() override {
    mounted_ = LittleFS.begin(false /* no auto-format */, root(), 8, "littlefs");
    return mounted_;
  }
  bool format() override { return esp_littlefs_format("littlefs") == ESP_OK; }
  bool usage(uint64_t &total, uint64_t &used) override {
    if (!mounted_) return false;
    total = LittleFS.totalBytes();
    used = LittleFS.usedBytes();
    return true;
  }
  const char *root() const override { return "/littlefs"; }
  const char *name() const override { return "Internal flash"; }
};
static LittleFsStorage instance;

#elif STORAGE_BACKEND == STORAGE_SD_SPI
#include <SD.h>
#include <SPI.h>

class SdSpiStorage : public Storage {
 public:
  bool begin() override {
    SPI.begin(SD_PIN_SCK, SD_PIN_MISO, SD_PIN_MOSI, SD_PIN_CS);
    mounted_ = SD.begin(SD_PIN_CS, SPI, 20000000, root(), 8, false /* no auto-format */);
    return mounted_;
  }
  bool usage(uint64_t &total, uint64_t &used) override {
    if (!mounted_) return false;
    total = SD.totalBytes();
    used = SD.usedBytes();
    return true;
  }
  const char *root() const override { return "/sdcard"; }
  const char *name() const override { return "SD card"; }
  bool renameReplaces() const override { return false; }  // FAT
};
static SdSpiStorage instance;
#else
#error "Unknown STORAGE_BACKEND"
#endif

Storage &storage() { return instance; }
