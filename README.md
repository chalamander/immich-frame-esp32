# Immich Frame ESP32-P4

A DIY digital photo frame (made as a gift for a family member). 

![CrowPanel displaying an image from the frame service](assets/photo-frame.jpg)

Custom firmware written for an ESP32-P4-based display pulls images over the local network from a lightweight backend, which serves JPEG screen captures of an [Immich Kiosk](https://github.com/damongolding/immich-kiosk) instance (to minimise processing on the client's embedded chip).
Immich Kiosk - set up separately from this project - selects random photos from a local Immich instance and displays them with styled metadata overlays.

This project contains the code for the custom ESP32 firmware and a simple web server. It can be used to serve any web page on the display, not just Immich Kiosk, just change `HOST_IP` and the port number. 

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

The following workflow builds on Linux, including over VS Code Remote SSH.
It uses ESP-IDF **v5.5.4**; the pinned Wi-Fi component does not support
ESP-IDF 6.1.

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

3. With the board connected to the build host, flash and monitor it. Replace
   `PORT` with the board's serial port:

   ```sh
   idf.py -B "$HOME/.espressif/builds/immich-frame" -p PORT flash monitor
   ```

The separate Linux build directory avoids reusing Windows CMake files. On
Windows network shares, the SDK Configuration Editor can fail because
`cmd.exe` cannot use UNC working directories. A local build directory may
help; the Linux workflow above avoids that Windows limitation.
