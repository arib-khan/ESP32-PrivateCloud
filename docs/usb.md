# ESP32-S3 USB host diagnostics

## What the original log establishes

The previous "Waiting" message followed successful host and MSC driver installation. The application only listened for the MSC callback. In the bundled Espressif usb_host_msc 1.3.1 driver, is_mass_storage_device checks for class 08, SCSI subclass 06 and bulk-only protocol 50 (hex). A hub alone never passes that check. A device that never reaches configuration also produces no MSC arrival. No FAT operation has started at this point. The missing core dump partition message is unrelated.

The installed Arduino-ESP32 3.3.12 ESP32-S3 SDK uses ESP-IDF 5.5.5 with CONFIG_USB_HOST_HUBS_SUPPORTED, CONFIG_USB_HOST_HUB_MULTI_LEVEL and CONFIG_USB_HOST_ENABLE_ENUM_FILTER_CALLBACK enabled. No additional hub driver is needed. The host library [consumes hub events internally](https://github.com/espressif/esp-idf/blob/v5.5.5/components/usb/usb_host.c). The firmware captures early descriptors and checks the [configured address list](https://github.com/espressif/esp-idf/blob/v5.5.5/components/usb/usbh.c) to detect hubs. The observer never claims interfaces. ESP32-S3 is a full-speed host with eight host channels. A laptop can provide different bus speeds, USB-C role negotiation, power and controller resources. See [Espressif USB Host hardware and hub notes](https://docs.espressif.com/projects/esp-usb/en/latest/esp32s3/usb_host.html).

## Arduino IDE

1. Install esp32 by Espressif Systems 3.3.12. Copy the project libraries/MicroLink and libraries/USBHostMSC folders to Documents/Arduino/libraries. Restart Arduino IDE if installing them for the first time.
2. Select ESP32S3 Dev Module, COM9 (USB-to-UART), Upload Mode UART0 / Hardware CDC, USB Mode Hardware CDC and JTAG. Disable USB CDC On Boot, USB Firmware MSC On Boot and USB DFU On Boot. The project also forces these three boot flags off. The native port is reserved for host mode. It should not appear as a serial port during normal operation.
3. Flash Size 16MB (128Mb), Partition Scheme Huge APP, Erase All Flash Before Sketch Upload Disabled. Keep the existing partitions.csv. The app slot is 0x1E0000 bytes regardless of the IDE size limit. PSRAM OPI matches the previous build for R8 modules. Verify the module marking if uncertain. Leave other settings at their existing working defaults.
4. Keep STORAGE_BACKEND set to STORAGE_USB_MSC. Upload and open Serial Monitor at 115200 baud with Newline. Avoid sharing setup codes, passwords or Tailscale login URLs when reporting results.

## Test with the existing hub

1. Back up important data. Start with COM9 providing power and the other port empty. Reset and wait 15 seconds. Confirm host, MSC and root port startup followed by the device count. Confirm the sign-in page works and remote access comes up without a drive.
2. Connect the hub alone using its upstream laptop plug. Remove other detachable accessories. Wait 15 seconds. Record every [USB] line. Some hubs have built-in Ethernet or card readers, so check VID/PID and interface class for each device.
3. Insert the drive into one data port. Try another data port if needed. Compare with booting with the hub and drive already attached. A USB-C charging or PD input on a dock is generally not a downstream data port.
4. After mount, send info. Check free space against the drive on the laptop. The browser shows the entire volume capacity and exposes only /ESP32Cloud. Reserve this directory for the app. Its cleanup removes unfinished .part files on mount. Refresh the page if needed. The visible file manager checks for media changes every four seconds when no dialog is open. These background checks do not renew the session.
5. Upload a disposable file larger than 32 KiB, download it and compare both copies with Get-FileHash. Test listing, moving and deleting that test file. Check local Wi-Fi and remote access before and after insertion. The USB worker is independent of networking. Actual file I/O and slow HTTP clients can still occupy the single HTTP server task.
6. Finish transfers and close downloads before unplugging the drive. Expect MSC disconnected and Storage released. Leave the hub attached, reconnect the drive and verify a new mount generation. Repeat with the entire hub removed and reattached, and test cold boot. Use disposable media for interrupted-write tests. Software cannot guarantee FAT integrity after an unexpected power loss.

## Reading the results

| Last event | Interpretation and next check |
| --- | --- |
| Host, observer, queue, driver or root port error | Capture the exact step and error code. These are firmware initialization failures. |
| attached=0, devices=0 and no enumeration descriptor | No successful descriptor read was seen. Check the upstream plug and try reversing the USB-C plug. Possible causes include absent VBUS, Type-C role negotiation, cabling or early enumeration failure. Firmware cannot measure VBUS on an unspecified board. |
| attached=1, devices=0 | The controller sees the upstream connection. If enabled stays 0, the port has not reached the enabled state. If enabled is 1, look for descriptor or configuration errors. |
| Enumerating but no Connected line | The device supplied a descriptor. Configuration may have failed. Check subsequent host errors, load and the hub model. |
| Hub detected with no new downstream VID/PID | The hub itself enumerated. Try another downstream port and remove other peripherals. A powered hub or a direct USB data OTG adapter is a useful isolation test if available. |
| Device connected without 08/06/50 | The selected configuration has no compatible SCSI bulk-only interface. Formatting cannot change this. |
| MSC install error | Review the error code. Interface claim, available channels, SCSI readiness or transport may be involved. Disconnect and reconnect after correcting the cause. |
| FAT mount error | Back up the drive on a computer and check partition and filesystem health. Use a known readable FAT32 volume for the test. Never reformat to troubleshoot missing USB enumeration. |

The attached and enabled bits are read-only samples of the ESP32-S3 root port, taken roughly every 200 ms outside storage operations. Short transitions can be missed. These bits describe the hub when a hub is connected, never its individual downstream ports. Neither measures supply voltage. Check the exact board schematic for a 5 V supply path to native USB VBUS and appropriate Type-C host role support. An LED is only a clue. If the board cannot supply VBUS, a plain passive adapter will not generate power. Use a host-compatible externally powered arrangement with upstream backfeed prevention, following both manufacturers' instructions. Do not inject 5 V into the board or assume that a dock PD input is safe to use while COM9 supplies power. No extra hardware is proven necessary by the old log.

## Example only

Addresses, IDs, counts and callback order vary. An empty hub is expected to have no MSC interface of its own.

```text
[USB] Host installed
[USB] MSC driver installed
[USB] Root port enabled. External 5V VBUS is not measured.
[USB] Native port attached=1 enabled=1
[USB] Enumerating VID=1234 PID=0001 class=09 hub
[USB] External hub detected addr=1
[USB] Connected addr=2 VID=1234 PID=0002 USB=0200 class=00/00/00 configs=1
[USB] Interface 0 alt=0 08/06/50 endpoints=2 MSC SCSI/BOT
[USB] MSC connected addr=2, installing device
[USB] Sectors=15633408 bytes/sector=512
[USB] Mounting /usb (format disabled)
[USB] Mounted /usb/ESP32Cloud generation=1
```
