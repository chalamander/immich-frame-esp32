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
      FPS: "10"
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
