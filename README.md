# Immich Frame ESP32-P4

Monorepo for the ESP32-P4 client and the browser-based image-stream service.

## Project layout

- `esp32-firmware/` - ESP-IDF firmware project for the display
- Repository root - Docker Compose image-stream service

This container renders a local web page in Chromium at 1024x600 and exposes JPEG/MJPEG endpoints for an ESP32-P4 display.

## Deploy with Docker Compose

```yaml
services:
  image-stream:
    build:
      context: .
    ports:
      - "3001:3000"
    environment:
      TARGET_URL: "http://192.168.4.69:3000/"
      WIDTH: "1024"
      HEIGHT: "600"
      FPS: "1"
      JPEG_QUALITY: "80"
    restart: unless-stopped
```

Endpoints:

- `http://HOST_IP:3001/stream` - MJPEG stream
- `http://HOST_IP:3001/frame.jpg` - latest JPEG frame
- `http://HOST_IP:3001/health` - stream status

Run locally:

```sh
docker compose up --build
```

## ESP32-P4 firmware

The firmware targets the Elecrow CrowPanel Advanced 10.1-inch display
(DHE04310D, 1024×600). It initializes the EK79007 MIPI-DSI panel and connects
through the board's ESP32-C6 Wi-Fi coprocessor.

In the ESP-IDF project configuration for `esp32-firmware`, set **Immich Frame**
Wi-Fi SSID/password and the JPEG frame URL. The default URL is
`http://192.168.4.69:3001/frame.jpg`; change the host address if Docker Compose
runs on a different machine. The board and Docker host must be reachable on the
same LAN. The firmware polls the latest JPEG once per second by default and
decodes it for the 1024×600 display.

Build and flash the `esp32-firmware/` ESP-IDF project with the ESP-IDF extension.
Use a suitable 5 V power supply for the display; USB power alone may not be
sufficient at full brightness.
