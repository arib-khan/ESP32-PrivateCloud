# ESP32-S3 personal cloud

A password-protected file server that runs entirely on the ESP32-S3. Remote access uses Tailscale through the bundled MicroLink library.

## Project layout

    ESP32Cloud/
      ESP32Cloud.ino       startup and serial commands
      config.h             storage choice, pins, names, limits
      storage.h/.cpp       storage backends (LittleFS, SD over SPI)
      remote.h/.cpp        access from anywhere (Tailscale)
      libraries/MicroLink/ Tailscale client, repackaged for Arduino IDE
      web.h/.cpp           HTTP API: list, upload, download, file operations
      auth.h/.cpp          password hashing, sessions, lockout
      net.h/.cpp           Wi-Fi, reconnection, fallback access point, mDNS
      paths.h              file name and path validation
      web_assets.h         generated, gzipped web UI (stored with the program)
      partitions.csv       active partition table (4 MB version)
      partitions/          4MB.csv, 8MB.csv, 16MB.csv
      web/                 index.html, style.css, app.js (UI source)
      tools/build_assets.py  regenerates web_assets.h after UI edits

## 1. Install

1. Install Arduino IDE 2.x.
2. In Preferences, add this Boards Manager URL:
   `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
3. In Boards Manager, install **esp32 by Espressif Systems**, version **3.3.13** (the version this was compiled with).
4. Copy the folder `libraries/MicroLink` into the `libraries` folder of your Arduino sketchbook (usually `Documents/Arduino/libraries`), then restart the IDE. Python is needed only if you edit the UI.

## 2. Match your flash size

Check the module marking (N4 = 4 MB, N8 = 8 MB, N16 = 16 MB) or run `esptool --port <PORT> flash-id`.

| Flash | File to copy over `partitions.csv` | File storage (before filesystem overhead) |
|-------|------------------------------------|-------------------------------------------|
| 4 MB  | keep as is                         | about 2 MB  |
| 8 MB  | `partitions/8MB.csv`               | about 6 MB  |
| 16 MB | `partitions/16MB.csv`              | about 14 MB |

**Choose before storing files.** Changing the partition table later means reformatting. Download your files first.

## 3. Compile and flash

Open `ESP32Cloud.ino` (the folder must be named `ESP32Cloud`). Under Tools set:

- Board: **ESP32S3 Dev Module**
- Flash Size: your real size
- USB CDC On Boot: **Enabled** if you use the native USB port, **Disabled** if you use the UART port
- Erase All Flash Before Sketch Upload: **Disabled** (enabling it destroys your files and settings)
- PSRAM: **OPI PSRAM** for R8 modules (N8R8, N16R8), **QSPI PSRAM** for R2 modules
- Partition Scheme: **Huge APP (3MB No OTA/1MB SPIFFS)**. This only raises the IDE's size limit; `partitions.csv` in the sketch folder is what gets flashed.

Press Upload. If the port does not connect, hold BOOT, tap RESET, release BOOT, then upload again.

With arduino-cli instead (8 MB example):

    arduino-cli compile --libraries ESP32Cloud/libraries --fqbn esp32:esp32:esp32s3:FlashSize=8M,PSRAM=opi,PartitionScheme=huge_app,CDCOnBoot=cdc ESP32Cloud
    arduino-cli upload --fqbn esp32:esp32:esp32s3:FlashSize=8M,PSRAM=opi,PartitionScheme=huge_app,CDCOnBoot=cdc -p <PORT> ESP32Cloud

## 4. First run

1. Open Serial Monitor at **115200** baud with line ending "Newline". Press RESET.
2. A new board reports **Storage NOT mounted**. Type `format yes`. The firmware never does this on its own. If a previously working board shows this message, think before formatting: it erases the stored files.
3. Note the **setup code / AP password**. It is random for each board.
4. Join the Wi-Fi network `ESP-Cloud-Setup` with that password, then open `http://192.168.4.1`. Stay connected if your phone warns there is no internet.
5. Enter the setup code, a new admin password, and your home Wi-Fi details (2.4 GHz only).
6. Rejoin your home Wi-Fi and open `http://esp-cloud.local`, or use the IP address printed in Serial Monitor. Sign in.

In your router, reserve that IP address for the board so it does not change.

If home Wi-Fi is unreachable for 30 seconds, the setup network comes back while the board keeps retrying. To fix a wrong Wi-Fi password, join it, sign in, and open Wi-Fi settings.

Serial commands: `info`, `reset yes` (forgets passwords and Wi-Fi, keeps files), `format yes` (only works when storage is not mounted).

## 5. Test it

| Test | Expected result |
|------|-----------------|
| Upload a photo, a PDF and a large text file, then download them | Identical files (compare with `certutil -hashfile <file> SHA256` or `sha256sum`) |
| Create a folder, move a file into it, rename it, delete the folder | Each change appears at once |
| Restart the board | Files remain; you sign in again |
| Upload a file bigger than the free space | "Not enough free space" |
| Switch Wi-Fi off on your computer briefly during an upload | It retries and resumes |
| Cancel an upload | No partial file, space returns |
| Open `/api/list?path=/` in a private window | "Sign in again" |
| While signed in, open `/api/list?path=/../` | "Invalid path" |
| Enter 5 wrong passwords | Sign-in blocked for one minute |
| Turn the router off for a minute, then on | Board reconnects |

## 6. Switching to an SD card

1. Format the card as FAT32.
2. Wire a 3.3 V SPI SD module and set the pins in `config.h`. Check your board's pinout first; some pins are used by flash or PSRAM.
3. Set `STORAGE_BACKEND` to `STORAGE_SD_SPI` and upload.

Files are not copied from internal flash, so download them first. Remove the card only with the power off.

**USB pen drive:** not implemented. The S3 can act as a USB host, but this needs Espressif's `usb_host_msc` component, a 5 V supply to the drive, and the UART port for programming and logs. To add it, subclass `Storage`, mount the drive at `/usb`, and return its capacity from `usage()`. The file handlers can stay as they are.

## 7. Access from anywhere

The board joins your private Tailscale network. It works without port forwarding or a public IP, including behind CGNAT. Traffic between your devices and the board is encrypted by WireGuard. The Personal plan is free.

1. Create an account at tailscale.com.
2. Finish the first run above so the board is on home Wi-Fi.
3. Serial Monitor prints a login link. Open it and approve the board. Do not share the link. (Or put an auth key in `TAILSCALE_AUTH_KEY` in `config.h`.)
4. In the Tailscale admin console, open the `esp-cloud` machine's menu and choose **Disable key expiry**, or it will drop off later.
5. Install the Tailscale app on your phone and laptop and sign in to the same account.
6. Serial Monitor prints **Remote access ready: http://100.x.y.z**. Bookmark it. It works at home and away, while Tailscale is on.

Test it with your phone on mobile data, Wi-Fi off: sign in, upload a file, download it again.

- The browser may say "Not secure" because the address is `http`. On the 100.x address the connection runs inside the encrypted tunnel. Your LAN address is still unencrypted.
- Devices without Tailscale cannot open it. There are no public share links.
- When a direct path is not possible, traffic goes through Tailscale's relays and is slower. The relay region is set to Bangalore (6). Elsewhere, change `CONFIG_ML_DERP_REGION` in `libraries/MicroLink/src/ml_arduino_config.h`.
- MicroLink is an unofficial, beta client, not made by Tailscale. Its keys are stored unencrypted on the board. If you lose the board, remove it in the admin console.
- A board without PSRAM may run out of memory. Set `REMOTE_ACCESS 0` to turn this off.

**Never port-forward port 80 to the board.**

## Security and limits

- On the home network, traffic is unencrypted HTTP. Use it only on a Wi-Fi network you trust.
- The admin password is stored as a salted PBKDF2 hash. The Wi-Fi password and files are not encrypted on the chip, so anyone holding the board can read them.
- One request is served at a time. A long download makes other requests wait.
- Names can be up to 58 bytes and full paths 150 bytes. Non-English characters use 2 to 4 bytes each.
- Files must be under 2 GB. There is no folder upload, folder download, or download resume, and video seeking is not supported.
- Internal flash is small and wears with repeated writes. Keep another copy of anything important.

## Editing the UI

Edit files in `web/`, run `python tools/build_assets.py`, then upload the sketch again.
