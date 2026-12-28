#include "storage.h"
#include "config.h"

#if STORAGE_BACKEND == STORAGE_USB_MSC
#if ARDUINO_USB_CDC_ON_BOOT || ARDUINO_USB_MSC_ON_BOOT || ARDUINO_USB_DFU_ON_BOOT
#error "Disable USB CDC, MSC and DFU on boot. Use UART for Serial."
#endif
#include <CloudUSBHostMSC.h>
#include <usb/usb_host.h>
#include <usb/usb_helpers.h>
#include <esp_arduino_version.h>
#include <sys/stat.h>
#include "web.h"

extern "C" unsigned cloud_usb_root_state(void);

namespace {
constexpr const char *waiting = "No USB device enumerated. Check native USB data and hub power.";
constexpr const char *hubWaiting = "USB hub detected. Waiting for a compatible mass-storage drive.";
constexpr const char *other = "USB device detected without a supported MSC interface (08/06/50).";
constexpr const char *removed = "USB drive disconnected. Waiting for reconnection.";
constexpr const char *mounting = "USB drive detected. Checking the filesystem...";
QueueHandle_t descriptors;

bool describe(const usb_device_desc_t *d, uint8_t *configuration) {
  // Called in the host daemon. Never wait, print, or issue USB transfers here.
  *configuration = 1;
  xQueueSend(descriptors, d, 0);
  return true;
}

bool checked(const char *step, esp_err_t err) {
  if (err == ESP_OK) return true;
  Serial.printf("[USB] %s failed: %s (0x%x)\n", step, esp_err_to_name(err), (unsigned)err);
  return false;
}

class UsbStorage : public Storage {
  usb_host_client_handle_t observer = nullptr;
  msc_host_device_handle_t device = nullptr;
  msc_host_vfs_handle_t volume = nullptr;
  QueueHandle_t arrivals = nullptr;
  std::atomic<bool> gone{false}, overflow{false};
  std::atomic<const char *> issue{waiting};
  // Only the observer task accesses this table. IDF consumes hub events
  // internally, so reconcile its configured address list as well.
  struct Seen {
    usb_device_handle_t handle = nullptr;
    bool pending = false, lost = false, hub = false, msc = false;
  } seen[128]{};
  bool failed = false;
  bool descriptorPending = false;
  unsigned rootState = 0;
  uint8_t active = 0;

  static void observe(const usb_host_client_event_msg_t *e, void *arg) {
    auto &s = *static_cast<UsbStorage *>(arg);
    if (e->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
      if (e->new_dev.address < 128) s.seen[e->new_dev.address].pending = true;
    } else if (e->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
      for (auto &item : s.seen)
        if (item.handle == e->dev_gone.dev_hdl) item.lost = true;
    }
  }

  static void events(const msc_host_event_t *e, void *arg) {
    auto &s = *static_cast<UsbStorage *>(arg);
    if (e->event == msc_host_event_t::MSC_DEVICE_CONNECTED) {
      if (!xQueueSend(s.arrivals, &e->device.address, 0)) s.overflow = true;
    } else if (e->event == msc_host_event_t::MSC_DEVICE_DISCONNECTED) {
      // One installed drive. Reject new requests immediately. Never wait for
      // file I/O in this callback: the MSC task also completes those transfers.
      s.gone = true;
      s.mounted_ = false;
    }
  }

  static void daemon(void *) {
    for (;;) {
      uint32_t flags = 0;
      esp_err_t err = usb_host_lib_handle_events(portMAX_DELAY, &flags);
      if (!checked("host events", err)) delay(100);
      if (flags) Serial.printf("[USB] Host event flags=0x%x\n", (unsigned)flags);
    }
  }

  void inspect(uint8_t addr, Seen &item) {
    if (!checked("observer open", usb_host_device_open(observer, addr, &item.handle))) return;
    const usb_device_desc_t *d = nullptr;
    const usb_config_desc_t *cfg = nullptr;
    if (!checked("device descriptor", usb_host_get_device_descriptor(item.handle, &d))) return;
    item.hub = d->bDeviceClass == 9;
    Serial.printf("[USB] Connected addr=%u VID=%04x PID=%04x USB=%04x class=%02x/%02x/%02x configs=%u\n",
                  addr, d->idVendor, d->idProduct, d->bcdUSB, d->bDeviceClass,
                  d->bDeviceSubClass, d->bDeviceProtocol, d->bNumConfigurations);
    if (!checked("configuration", usb_host_get_active_config_descriptor(item.handle, &cfg))) return;
    Serial.printf("[USB] Config=%u interfaces=%u declared max=%u mA\n",
                  cfg->bConfigurationValue, cfg->bNumInterfaces, 2U * cfg->bMaxPower);
    int offset = 0;
    auto desc = reinterpret_cast<const usb_standard_desc_t *>(cfg);
    while ((desc = usb_parse_next_descriptor(desc, cfg->wTotalLength, &offset))) {
      if (desc->bDescriptorType != 4 || desc->bLength < sizeof(usb_intf_desc_t)) continue;
      auto i = reinterpret_cast<const usb_intf_desc_t *>(desc);
      bool match = i->bInterfaceClass == 8 && i->bInterfaceSubClass == 6 && i->bInterfaceProtocol == 0x50;
      item.msc |= match;
      item.hub |= i->bInterfaceClass == 9;
      Serial.printf("[USB] Interface %u alt=%u %02x/%02x/%02x endpoints=%u%s\n",
                    i->bInterfaceNumber, i->bAlternateSetting, i->bInterfaceClass,
                    i->bInterfaceSubClass, i->bInterfaceProtocol, i->bNumEndpoints,
                    match ? " MSC SCSI/BOT" : "");
    }
    if (item.hub) Serial.printf("[USB] External hub detected addr=%u\n", addr);
    if (!item.msc) Serial.printf("[USB] No MSC SCSI/BOT interface on addr=%u\n", addr);
  }

  void topology() {
    uint8_t addresses[127];
    bool present[128]{};
    int count = 0;
    if (!checked("address list", usb_host_device_addr_list_fill(127, addresses, &count))) return;
    for (int n = 0; n < count; ++n) {
      uint8_t addr = addresses[n];
      if (addr && addr < 128) present[addr] = true;
    }
    bool hub = false, any = false, candidate = false;
    for (unsigned addr = 1; addr < 128; ++addr) {
      auto &item = seen[addr];
      if (item.lost || (!present[addr] && (item.hub || item.handle))) {
        Serial.printf("[USB] Disconnected addr=%u%s\n", addr, item.hub ? " hub" : "");
        if (item.handle) checked("observer close", usb_host_device_close(observer, item.handle));
        if (addr == active && !device) { active = 0; failed = false; }
        item = {};
      }
      if (item.pending || (present[addr] && !item.handle && !item.hub)) {
        item.pending = false;
        if (present[addr] && !item.handle && !item.hub) inspect(addr, item);
        // The hub driver owns the interfaces. Never keep a reference that
        // would prevent a removed hub from being freed.
        if (item.hub && item.handle) {
          checked("hub descriptor close", usb_host_device_close(observer, item.handle));
          item.handle = nullptr;
        }
      }
      hub |= item.hub;
      any |= item.handle != nullptr;
      candidate |= item.msc;
    }
    if (!device && !failed && !gone)
      issue = candidate ? "MSC interface detected. Waiting for the storage driver." :
              hub ? hubWaiting : any ? other : descriptorPending ?
              "USB descriptor received. No configured device yet. Check the serial log." :
              (rootState & 1) ? "Native USB detects a connection. Enumeration has not completed." : waiting;
    if (count) descriptorPending = false;
  }

  // All HTTP file handlers hold io until their FILE/DIR handles are closed.
  // Teardown waits here, never in the daemon, MSC callback or Arduino loop.
  void release() {
    mounted_ = false;
    std::lock_guard<std::recursive_mutex> guard(io);
    if (volume) {
      checked("unregister FAT", msc_host_vfs_unregister(volume));
      volume = nullptr;
    }
    if (device) {
      checked("uninstall MSC device", msc_host_uninstall_device(device));
      device = nullptr;
    }
  }

  void mountDrive(uint8_t address) {
    active = address;
    issue = mounting;
    Serial.printf("[USB] MSC connected addr=%u, installing device\n", address);
    if (!checked("MSC install device", msc_host_install_device(address, &device))) {
      issue = "MSC initialization failed. Check the serial error, then reconnect the drive.";
      failed = true;
      return;
    }
    msc_host_device_info_t info{};
    if (checked("MSC info", msc_host_get_device_info(device, &info)))
      Serial.printf("[USB] Sectors=%lu bytes/sector=%lu\n", (unsigned long)info.sector_count, (unsigned long)info.sector_size);
    esp_vfs_fat_mount_config_t fat{};
    fat.max_files = 8;
    fat.format_if_mount_failed = false;
    if (gone) return;
    Serial.println("[USB] Mounting /usb (format disabled)");
    if (!checked("FAT mount", msc_host_vfs_register(device, "/usb", &fat, &volume)) || !volume) {
      issue = "MSC detected. Cannot mount filesystem. Check for readable FAT32 and reconnect.";
      failed = true;
      release();
      return;
    }
    struct stat st{};
    if (mkdir(root(), 0775) != 0 && (stat(root(), &st) != 0 || !S_ISDIR(st.st_mode))) {
      Serial.printf("[USB] Folder unavailable errno=%d\n", errno);
      issue = "Cannot open ESP32Cloud folder. Check write protection, free space and folder name.";
      failed = true;
      release();
      return;
    }
    std::lock_guard<std::recursive_mutex> guard(io);
    if (gone) return;
    mounted_ = true;
    if (gone) { mounted_ = false; return; }
    ++generation;
    Serial.printf("[USB] Mounted %s generation=%u\n", root(), generation.load());
    cleanPartialUploads();
  }

  void run() {
    usb_host_client_config_t config{};
    config.max_num_event_msg = 16;
    config.async.client_event_callback = observe;
    config.async.callback_arg = this;
    if (!checked("observer registration", usb_host_client_register(&config, &observer))) {
      issue = "USB observer initialization failed.";
      return;
    }
    if (!checked("root port enable", usb_host_lib_set_root_port_power(true))) {
      issue = "Cannot enable USB host port.";
      return;
    }
    Serial.println("[USB] Root port enabled. External 5V VBUS is not measured.");
    uint32_t last = millis();
    unsigned previous = ~0U;
    for (;;) {
      esp_err_t err = usb_host_client_handle_events(observer, pdMS_TO_TICKS(200));
      if (err != ESP_ERR_TIMEOUT && !checked("observer events", err)) delay(100);
      rootState = cloud_usb_root_state();
      if (previous != rootState) {
        Serial.printf("[USB] Native port attached=%u enabled=%u\n", rootState & 1, rootState >> 1);
        previous = rootState;
        if (!(rootState & 1)) descriptorPending = false;
      }
      usb_device_desc_t d;
      while (xQueueReceive(descriptors, &d, 0)) {
        descriptorPending = true;
        Serial.printf("[USB] Enumerating VID=%04x PID=%04x class=%02x%s\n",
                      d.idVendor, d.idProduct, d.bDeviceClass, d.bDeviceClass == 9 ? " hub" : "");
      }
      if (overflow.exchange(false)) Serial.println("[USB] MSC arrival queue full. Reconnect drive.");
      if (gone.exchange(false)) {
        Serial.println("[USB] MSC disconnected, draining open files");
        issue = removed;
        release();
        failed = false;
        active = 0;
        Serial.println("[USB] Storage released");
      }
      topology();
      uint8_t address;
      if (!gone && xQueueReceive(arrivals, &address, 0)) {
        if (!device) { failed = false; mountDrive(address); }
        else Serial.printf("[USB] Ignoring additional drive addr=%u while mounted\n", address);
      }
      if (!mounted_ && millis() - last >= 15000) {
        last = millis();
        usb_host_lib_info_t info{};
        if (checked("host status", usb_host_lib_info(&info)))
          Serial.printf("[USB] 15s without mount: devices=%d clients=%d attached=%u enabled=%u. %s\n",
                        info.num_devices, info.num_clients, rootState & 1, rootState >> 1, problem());
      }
    }
  }

 public:
  const char *problem() const override {
    if (gone) return removed;
    if (mounted_) return "USB storage busy or capacity unavailable.";
    return issue.load();
  }

  bool begin() override {
    issue = "USB host initialization failed. Check Serial Monitor.";
    Serial.printf("[USB] Arduino %s IDF %s. Native host, UART console\n", ESP_ARDUINO_VERSION_STR, esp_get_idf_version());
#if CONFIG_USB_HOST_HUBS_SUPPORTED
    Serial.println("[USB] External hub support enabled");
#else
    Serial.println("[USB] External hubs disabled in SDK. Direct drive required.");
#endif
    descriptors = xQueueCreate(12, sizeof(usb_device_desc_t));
    arrivals = xQueueCreate(12, sizeof(uint8_t));
    if (!descriptors || !arrivals) return checked("event queues", ESP_ERR_NO_MEM);
    usb_host_config_t host{};
    host.intr_flags = ESP_INTR_FLAG_LEVEL1;
    host.root_port_unpowered = true;  // Register both clients before enumeration.
#if CONFIG_USB_HOST_ENABLE_ENUM_FILTER_CALLBACK
    host.enum_filter_cb = describe;
#endif
    if (!checked("host install", usb_host_install(&host))) return false;
    Serial.println("[USB] Host installed");
    if (xTaskCreate(daemon, "usb-host", 4096, nullptr, 5, nullptr) != pdPASS)
      return checked("host task", ESP_ERR_NO_MEM);
    msc_host_driver_config_t driver{};
    driver.create_backround_task = true;
    driver.task_priority = 5;
    driver.stack_size = 4096;
    driver.core_id = tskNO_AFFINITY;
    driver.callback = events;
    driver.callback_arg = this;
    if (!checked("MSC driver install", msc_host_install(&driver))) return false;
    Serial.println("[USB] MSC driver installed");
    issue = waiting;
    if (xTaskCreate([](void *arg) { static_cast<UsbStorage *>(arg)->run(); vTaskDelete(nullptr); },
                    "usb-storage", 10240, this, 3, nullptr) != pdPASS) {
      issue = "USB storage worker allocation failed.";
      return checked("storage task", ESP_ERR_NO_MEM);
    }
    return true;
  }

  bool usage(uint64_t &total, uint64_t &used) override {
    std::unique_lock<std::recursive_mutex> guard(io, std::try_to_lock);
    if (!guard || !mounted_) return false;
    uint64_t freeBytes = 0;
    if (!checked("FAT capacity", esp_vfs_fat_info("/usb", &total, &freeBytes)) || freeBytes > total) return false;
    used = total - freeBytes;
    return mounted_;
  }
  const char *root() const override { return "/usb/ESP32Cloud"; }
  const char *name() const override { return "USB drive"; }
  bool renameReplaces() const override { return false; }
};
UsbStorage instance;
}  // namespace

#elif STORAGE_BACKEND == STORAGE_LITTLEFS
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
