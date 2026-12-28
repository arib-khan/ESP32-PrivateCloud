<div align="center">

# ESP32Cloud

**A personal file server that fits on an ESP32-S3.**

Upload from your laptop, open files on your phone, and keep the originals on the external drive.

[How it works](#how-it-works) · [Quick start](#quick-start) · [SD card](#sd-card) · [Remote access](#remote-access) · [Troubleshooting](#troubleshooting) · [Development](#development)

![ESP Cloud uploading Trail map.pdf and adding it to My files](docs/images/upload.gif)

<sub>Project web interface with sample files and simulated device responses. Upload speed is illustrative.</sub>

</div>

## How it works

The ESP32-S3 serves the file manager and stores your files. On home Wi-Fi, open `http://esp-cloud.local` in a browser. For access away from home, you can connect through Tailscale.

### From browser to SD card

Watch a **64 KiB PDF** travel over Wi-Fi in two requests. The ESP32-S3 writes each chunk to the card over SPI and tells the browser how many bytes it has received.

![Animated upload showing HTTP requests from a laptop, SPI writes from the ESP32-S3 to an SD card, and byte counts returned to the browser](docs/images/sd-upload.gif)

*Illustration with simplified timing. This example uses the [SD card configuration](#sd-card). The default build uses a USB pendrive.*

<details>
<summary>Follow the HTTP requests and file writes in the source code</summary>

1. **Send the first chunk.** After sign-in, [web/app.js](web/app.js) sends the first 32,768 bytes as the raw request body. The browser includes the session cookie. The `size` parameter describes the entire file, while `Content-Length` describes this chunk.

   ```http
   POST /api/upload?path=%2Fmap.pdf&offset=0&size=65536 HTTP/1.1
   Host: esp-cloud.local
   Cookie: sid=<session-id>
   X-NAS: 1
   Content-Length: 32768
   ```

2. **Write to the card.** The `hUpload` handler in [web.cpp](web.cpp) checks the session, path, request size and available space. It reads up to 4 KiB at a time and writes to `/sdcard/map.pdf.part`. [storage.cpp](storage.cpp) mounts the card at `/sdcard`, so the temporary file appears in the card’s root directory.
3. **Continue from the confirmed byte count.** The board closes the file and replies with `{"received":32768}`. The browser sends the next chunk to the same endpoint with `offset=32768`. The board checks that the temporary file is exactly that long before appending.
4. **Publish the completed file.** Once all 65,536 bytes are written, the board closes the file, renames `map.pdf.part` to `map.pdf`, and replies with `{"received":65536}`. The browser refreshes the file list.

If a later chunk arrives at the wrong offset, the board can return HTTP `409` with the actual byte count. The active upload uses that count to retry from the correct position.

</details>

### File manager features

| In the browser | On the board |
| --- | --- |
| Drag in several files and track each upload | Receives 32 KiB chunks so the browser can retry interrupted transfers |
| Browse in list or grid view, create folders, move and rename files | Stores files in the ESP32Cloud folder on a FAT32 USB drive or on an optional SD card |
| Check free space before uploading | Reports storage usage and reserves 16 KiB for filesystem operations |

<details>
<summary>View a still screenshot of the file manager</summary>

![List view showing folders, files, and storage usage with sample data](docs/images/files.png)

</details>

## Quick start

You’ll need an **ESP32-S3**, a USB data cable, and a **2.4 GHz Wi-Fi network**. Bring a FAT32 USB drive. For local use only, set `REMOTE_ACCESS` to `0` in [config.h](config.h) before compiling. Remote access is enabled by default and may need PSRAM.

### 1. Install the Arduino tools

1. Install Arduino IDE 2.x.
2. In Preferences, add this Boards Manager URL:
   `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
3. In Boards Manager, install **esp32 by Espressif Systems**, version **3.3.12** (the version this was compiled with).
4. Copy both `libraries/MicroLink` and `libraries/USBHostMSC` into the `libraries` folder of your Arduino sketchbook (usually `Documents/Arduino/libraries`), then restart the IDE. Python is needed only if you edit the UI.

### 2. Connect a USB drive

USB is the default. Select STORAGE_LITTLEFS in config.h to use the original internal filesystem instead. There is no automatic fallback or migration. Keep your original partition layout when reusing LittleFS. Only the LittleFS build accepts the serial command `format yes` for an unmounted internal volume. It erases that volume.

Use the USB-to-UART port for power, flashing and Serial Monitor. Check your board schematic for native USB host support and 5 V VBUS power. If needed, use a powered OTG adapter with upstream backfeed protection. Connect one FAT32 pendrive to native USB before reset. Back up the drive first and reserve the ESP32Cloud folder for this application. Mount cleanup can delete unfinished .part files there.

The firmware detects one drive at a time, including through compatible external hubs. It mounts automatically on connection and releases the volume on removal. Never unplug during I/O. No USB format command exists. See [USB setup and diagnostic tests](docs/usb.md).

The default partitions.csv is the original 4 MB layout and also fits larger modules. For a new LittleFS setup, choose the matching table from partitions/ before storing data. Changing layouts can make existing files inaccessible.

### 3. Flash the board

Open `ESP32Cloud.ino` (the folder must be named `ESP32Cloud`). Under Tools set:

- Board: **ESP32S3 Dev Module**
- Flash Size: your real size
- USB CDC On Boot: **Disabled**. Disable USB MSC and DFU on boot as well. The sketch uses `build_opt.h` to force all three options off even when the IDE remembers different settings. Use UART for serial output in both USB and SD builds.
- Erase All Flash Before Sketch Upload: **Disabled** (enabling it destroys your files and settings)
- PSRAM: **OPI PSRAM** for R8 modules (N8R8, N16R8), **QSPI PSRAM** for R2 modules
- Partition Scheme: **Huge APP (3MB No OTA/1MB SPIFFS)**. This only raises the IDE's size limit; `partitions.csv` in the sketch folder is what gets flashed.

Press Upload. If the port does not connect, hold BOOT, tap RESET, release BOOT, then upload again.

<details>
<summary>Arduino CLI alternative for an N16R8 board using UART</summary>

Run from the parent directory of `ESP32Cloud`. Replace `<PORT>` with your serial port.

    arduino-cli compile --libraries ESP32Cloud/libraries --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=huge_app,CDCOnBoot=default ESP32Cloud
    arduino-cli upload --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=huge_app,CDCOnBoot=default -p <PORT> ESP32Cloud

</details>

### 4. Connect for the first time


1. Open Serial Monitor at **115200** baud with line ending "Newline". Press RESET.
2. Wait for the USB mount message and send `info` to check capacity.
3. Note the **setup code / AP password**. It is random for each board.
4. Join the Wi-Fi network `ESP-Cloud-Setup` with that password, then open `http://192.168.4.1`. Stay connected if your phone warns there is no internet.
5. Enter the setup code, a new admin password, and your home Wi-Fi details (2.4 GHz only).
6. Rejoin your home Wi-Fi and open `http://esp-cloud.local`, or use the IP address printed in Serial Monitor. Sign in.

In your router, reserve that IP address for the board so it does not change.

### 5. Verify your first upload

Choose **Upload files**, select a small file, and wait for **Done**. Download it from the file menu and compare it with the original. Restart the board and sign in again to check that the file is still there.

## SD card

Use a 3.3 V SPI module. These are the defaults in [config.h](config.h).

| Signal | CS | MOSI | SCK | MISO |
| --- | --- | --- | --- | --- |
| GPIO | 10 | 11 | 12 | 13 |

1. Format the card as FAT32.
2. Wire a 3.3 V SPI SD module and set the pins in `config.h`. Check your board's pinout first; some pins are used by flash or PSRAM.
3. Set `STORAGE_BACKEND` to `STORAGE_SD_SPI` and upload the sketch again.

Files are not copied from internal flash, so download them first. Remove the card only with the power off.



## Remote access

> [!IMPORTANT]
> Keep port 80 closed to the internet. The board serves plain HTTP on your LAN. Use a trusted network for local access.

The board joins your private Tailscale network. It works without port forwarding or a public IP, including behind CGNAT. Traffic between your devices and the board is encrypted by WireGuard.

1. Create an account at [Tailscale](https://tailscale.com).
2. Finish the first run above so the board is on home Wi-Fi.
3. Serial Monitor prints a login link. Open it and approve the board. Do not share the link. (Or put an auth key in `TAILSCALE_AUTH_KEY` in `config.h`.)
4. Review key expiry for `esp-cloud` in the admin console. If you leave expiry enabled, plan to reauthorize the board when its key expires.
5. Install the Tailscale app on your phone and laptop and sign in to the same account.
6. Serial Monitor prints **Remote access ready: http://100.x.y.z**. Bookmark it. It works at home and away, while Tailscale is on.

Test it with your phone on mobile data, Wi-Fi off: sign in, upload a file, download it again.

- The browser may say "Not secure" because the address is `http`. On the 100.x address the connection runs inside the encrypted tunnel. Your LAN address is still unencrypted.
- The remote address requires Tailscale access. There are no public share links.
- When a direct path is not possible, traffic goes through Tailscale's relays and is slower. The relay region is set to Bangalore (6). Elsewhere, change `CONFIG_ML_DERP_REGION` in `libraries/MicroLink/src/ml_arduino_config.h`.
- MicroLink is an unofficial, beta client, not made by Tailscale. Its keys are stored unencrypted on the external drive. If you lose the board, remove it in the admin console.
- A board without PSRAM may run out of memory. Set `REMOTE_ACCESS 0` to turn this off.

## Troubleshooting

If home Wi-Fi is unreachable for 30 seconds, the setup network comes back while the board keeps retrying. To fix a wrong Wi-Fi password, join it, sign in, and open Wi-Fi settings.

Open Serial Monitor at **115200 baud** with **Newline** selected.

| Command | Effect |
| --- | --- |
| `info` | Show device and storage information |
| `reset yes` | Forget passwords and Wi-Fi settings while keeping files |

## Security and limits

- On the home network, traffic is unencrypted HTTP. Use it only on a Wi-Fi network you trust.
- The admin password is stored as a salted PBKDF2 hash. The Wi-Fi password and files are not encrypted on the chip, so anyone holding the board can read them.
- One request is served at a time. A long download makes other requests wait.
- Names can be up to 58 bytes and full paths 150 bytes. Non-English characters use 2 to 4 bytes each.
- Files must be under 2 GB. There is no folder upload, folder download, or download resume, and video seeking is not supported.
- Keep another copy of anything important.

## Development

### Editing the web interface
Edit files in `web/`, run `python tools/build_assets.py`, then upload the sketch again.

Keep `CHUNK` in [web/app.js](web/app.js) aligned with `MAX_CHUNK` in [config.h](config.h).

<details>
<summary>Project layout</summary>

```text
ESP32Cloud/
  ESP32Cloud.ino       startup and serial commands
  config.h             storage choice, pins, names, limits
  storage.h/.cpp       storage backends (USB mass storage, LittleFS, SD over SPI)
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
```

</details>

<details>
<summary>Manual test checklist</summary>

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

</details>
