# Immich Frame ESP32

A compact, always-on photo frame that captures a web page and streams it to an ESP32-P4 display. It is designed around [Immich Kiosk](https://github.com/damongolding/immich-kiosk), but can display any web page reachable from the image-stream container.

![CrowPanel displaying an image from the frame service](assets/photo-frame.jpg)

## How it works

1. Docker runs Chromium and captures the configured web page at 1024 x 600.
2. Node.js exposes the latest JPEG as `frame.jpg` and a continuous MJPEG stream.
3. ESP-IDF firmware on the display downloads frames over Wi-Fi and renders them locally.

The repository contains:

- `esp32-firmware/` - firmware for the Elecrow CrowPanel Advanced 10.1-inch ESP32-P4 display (DHE04310D, 1024 x 600)
- `compose.yaml` - Docker Compose configuration for the image-stream service
- `server.js` - Chromium capture server and HTTP/MJPEG endpoints

## Requirements

- Docker with Docker Compose
- An [Immich Kiosk](https://github.com/damongolding/immich-kiosk) instance, or another web page to display
- A compatible ESP32-P4 panel
- Linux with ESP-IDF v5.5.4 for firmware builds
- A 2.4 GHz Wi-Fi network shared by the ESP32-C6 and Docker host

## Start the image service

1. Install and start Immich Kiosk separately, then copy its local URL.
2. Set `TARGET_URL` to the page URL. The URL must be reachable by the Docker container, not only by a browser on the Docker host:

   ```sh
   export TARGET_URL="http://YOUR_KIOSK_IP:3000/"
   ```

   Alternatively, set `TARGET_URL` in a `.env` file next to [`compose.yaml`](compose.yaml).
3. From the repository root, start the service:

   ```sh
   docker compose up -d --build
   docker compose ps
   ```

4. Open `http://HOST_IP:3002/health` from another device. Replace `HOST_IP` with the Docker host's LAN address. The response should contain `"ok":true` once the first frame is ready.

The default host port is `3002`. The service exposes:

| Endpoint | Purpose |
| --- | --- |
| `/health` | JSON status and capture settings |
| `/frame.jpg` | Latest JPEG frame |
| `/stream` | Continuous MJPEG stream |

Useful Compose settings are:

| Setting | Default | Purpose |
| --- | --- | --- |
| `TARGET_URL` | Required | Kiosk or web page URL Chromium renders |
| `WIDTH` / `HEIGHT` | `1024` / `600` | Browser and capture size |
| `FPS` | `1` | Capture rate, from 1 to 30 |
| `JPEG_QUALITY` | `100` | JPEG quality, from 40 to 100 |

If port `3002` is in use, change only the host side of `3002:3000` in [`compose.yaml`](compose.yaml).

## Build and flash the firmware

The firmware uses ESP-IDF v5.5.4. The pinned Wi-Fi components do not support ESP-IDF 6.1. The steps below use a Linux environment; the same build and configuration process can be achieved in Windows with an appropriate ESP-IDF terminal environment.

1. In Linux, first install the ESP-IDF Installation Manager (`eim`) package with `apt`, then install ESP-IDF v5.5.4 and activate it:

   ```sh
   sudo apt install eim
   eim install -i v5.5.4
   find "$HOME/.espressif" -name 'activate_idf*5.5.4*.sh' -print
   source /path/to/activate_idf_v5.5.4.sh
   idf.py --version
   ```

   In Windows, install EIM and ESP-IDF v5.5.4 using its supported Windows installer or terminal workflow, then activate ESP-IDF in an ESP-IDF command prompt before running the commands below.

2. Configure and build from the firmware directory:

   ```sh
   cd /path/to/immich-frame-esp32-p4/esp32-firmware
   export IDF_TARGET=esp32p4
   idf.py -B "$HOME/.espressif/builds/immich-frame" menuconfig
   idf.py -B "$HOME/.espressif/builds/immich-frame" build
   ```

   `menuconfig` opens a terminal-based configuration interface. In the **Immich Frame** section, enter:

   - **Wi-Fi SSID** - your 2.4 GHz network
   - **Wi-Fi password** - leave empty for an open network
   - **JPEG frame URL** - for example, `http://192.168.1.25:3002/frame.jpg`
   - **Frame refresh interval** - `1000` ms by default

   Save and exit `menuconfig`. This stores the configuration in `sdkconfig` and loads the credentials into the firmware build for the ESP32 device. Changes to the default URL do not overwrite an existing `sdkconfig`.

3. Connect the board and replace `PORT` with its serial device:

   ```sh
   idf.py -B "$HOME/.espressif/builds/immich-frame" -p PORT flash monitor
   ```

## Security and generated files

Wi-Fi credentials and the frame URL are compiled into the firmware and stored in `sdkconfig`. `sdkconfig` is Git-ignored, but both the file and generated firmware may contain credentials. Do not publish or distribute them without removing private values.
