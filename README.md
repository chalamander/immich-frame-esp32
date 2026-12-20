# Immich Frame ESP32-P4

A DIY digital photo frame (made as a gift for a family member). 

![CrowPanel displaying an image from the frame service](assets/photo-frame.jpg)

Custom firmware written for an ESP32-P4-based display pulls images over the local network from a lightweight backend, which captures JPEG
screenshots of an [Immich Kiosk](https://github.com/damongolding/immich-kiosk) instance.
Immich Kiosk selects random photos from a local Immich instance and displays them with styled metadata overlays.

## Project layout

- `esp32-firmware/` - ESP-IDF firmware project for the display
- Repository root - Docker Compose image-stream service

The container renders a web page in Chromium at 1024x600 and exposes
JPEG/MJPEG endpoints for an ESP32-P4 display.

## Image service

Edit [compose.yaml](compose.yaml) to set `TARGET_URL` to the page to display.
The URL must be reachable from the container. Start the service from the
repository root:

```sh
docker compose up -d --build
docker compose ps
```

JPEG quality defaults to `100` and can be changed with `JPEG_QUALITY`.
The default published port is `3002` (`3002:3000` in Compose). If that port
is already in use, change the host side of the mapping. From a device on the
same network, check:

- `http://HOST_IP:3002/health` - JSON status; `ok` is true when a frame is available.
- `http://HOST_IP:3002/frame.jpg` - latest JPEG frame.
- `http://HOST_IP:3002/stream` - MJPEG stream.

Replace `HOST_IP` and the port with the Docker host's reachable address and
published port. Make sure `/health` returns this service's JSON, not another
application.

## Firmware setup and build

The firmware targets the [Elecrow CrowPanel Advanced 10.1-inch display](https://www.elecrow.com/crowpanel-advanced-10-1inch-esp32-p4-hmi-ai-display-1024x600-ips-touch-screen-wifi-6.html#section4)
(DHE04310D, 1024×600), using the onboard ESP32-C6 for Wi-Fi. Use a suitable
5 V power supply; USB alone may not be sufficient at full brightness.

The following workflow builds on Linux, including over VS Code Remote SSH,
and flashes a board connected to Windows. It uses ESP-IDF **v5.5.4**; the
pinned Wi-Fi component does not support ESP-IDF 6.1.

1. Install ESP-IDF on the Linux host and activate its environment:

   ```sh
   eim install -i v5.5.4
   find "$HOME/.espressif" -name 'activate_idf*5.5.4*.sh' -print
   # Source the script printed above, for example:
   source /path/to/activate_idf_v5.5.4.sh
   idf.py --version
   ```

2. In the firmware directory, configure the board and build:

   ```sh
   cd /path/to/immich-frame-esp32-p4/esp32-firmware
   export IDF_TARGET=esp32p4
   idf.py -B "$HOME/.espressif/builds/immich-frame" menuconfig
   idf.py -B "$HOME/.espressif/builds/immich-frame" build
   ```

   In **Immich Frame**, set the 2.4 GHz **Wi-Fi SSID**, **Wi-Fi password**,
   and **JPEG frame URL** to the reachable `/frame.jpg` endpoint. Save before
   exiting. The default refresh interval is one second. Existing `sdkconfig`
   values are not changed when the default URL changes.

   The Linux user needs write access to the project directory and `sdkconfig`.
   `sdkconfig` is Git-ignored, but it and the compiled firmware contain the
   credentials; keep them private.

The separate Linux build directory avoids reusing Windows CMake files. On
Windows network shares, the SDK Configuration Editor can fail because
`cmd.exe` cannot use UNC working directories. A local build directory may
help; the Linux workflow above avoids that Windows limitation.

## Flash and monitor from Windows

After the Linux build succeeds, copy the generated flash files to Windows.
In PowerShell, replace `chalamander@hs2` with your SSH login and host:

```powershell
$remote = 'chalamander@hs2'
$src = '/home/chalamander/.espressif/builds/immich-frame'
$dest = Join-Path $env:USERPROFILE ("esp32-linux-flash-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path "$dest\bootloader", "$dest\partition_table" -Force | Out-Null

scp "${remote}:${src}/flash_args" "${remote}:${src}/sample_project.bin" $dest
if ($LASTEXITCODE -ne 0) { throw 'Copy failed' }
scp "${remote}:${src}/bootloader/bootloader.bin" "$dest\bootloader"
if ($LASTEXITCODE -ne 0) { throw 'Copy failed' }
scp "${remote}:${src}/partition_table/partition-table.bin" "$dest\partition_table"
if ($LASTEXITCODE -ne 0) { throw 'Copy failed' }
```

Replace `$src` if the Linux build directory differs. Close any serial monitor,
then flash using the generated `flash_args`; replace `COM8` with the board's
port:

```powershell
Set-Location $dest
& 'C:\Espressif\tools\python\v5.5.4\venv\Scripts\python.exe' -m esptool --chip esp32p4 --port COM8 --baud 460800 write_flash '@flash_args'
```

Monitor the device with:

```powershell
& 'C:\Espressif\tools\python\v5.5.4\venv\Scripts\python.exe' -m serial.tools.miniterm COM8 115200
```

Press **Ctrl+]** to exit the monitor. If Wi-Fi connects but HTTP requests
time out, check the configured URL, published port, and network/firewall
access from the board's network.
