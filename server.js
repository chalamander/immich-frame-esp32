const http = require("http");
const { chromium } = require("playwright");

const width = Number(process.env.WIDTH || 1024);
const height = Number(process.env.HEIGHT || 600);
const targetUrl = process.env.TARGET_URL || "http://192.168.4.69:3000/";
const port = Number(process.env.PORT || 3000);
const fps = Math.min(30, Math.max(1, Number(process.env.FPS || 10)));
const jpegQuality = Math.min(100, Math.max(40, Number(process.env.JPEG_QUALITY || 100)));
const intervalMs = Math.floor(1000 / fps);

let browser;
let page;
let latestFrame;
let frameGeneration = 0;
const clients = new Set();

async function captureLoop() {
  while (true) {
    const started = Date.now();
    try {
      latestFrame = await page.screenshot({
        type: "jpeg",
        quality: jpegQuality,
        animations: "allow"
      });
      frameGeneration++;
      for (const client of clients) {
        client.write(
          `--esp32frame\r\nContent-Type: image/jpeg\r\nContent-Length: ${latestFrame.length}\r\n\r\n`
        );
        client.write(latestFrame);
        client.write("\r\n");
      }
    } catch (error) {
      console.error(`Capture failed: ${error.message}`);
    }

    const elapsed = Date.now() - started;
    await new Promise(resolve => setTimeout(resolve, Math.max(0, intervalMs - elapsed)));
  }
}

function writeFrame(response) {
  if (!latestFrame) {
    response.statusCode = 503;
    response.setHeader("Content-Type", "text/plain");
    response.end("The first frame is not ready yet");
    return;
  }
  response.statusCode = 200;
  response.setHeader("Content-Type", "image/jpeg");
  response.setHeader("Cache-Control", "no-store");
  response.setHeader("X-Frame-Generation", String(frameGeneration));
  response.end(latestFrame);
}

const server = http.createServer((request, response) => {
  const pathname = new URL(request.url, `http://${request.headers.host}`).pathname;

  if (pathname === "/health") {
    response.setHeader("Content-Type", "application/json");
    response.end(JSON.stringify({
      ok: Boolean(latestFrame),
      targetUrl,
      width,
      height,
      fps,
      frameGeneration
    }));
    return;
  }

  if (pathname === "/" || pathname === "/frame.jpg" || pathname === "/snapshot") {
    writeFrame(response);
    return;
  }

  if (pathname === "/stream") {
    response.writeHead(200, {
      "Content-Type": "multipart/x-mixed-replace; boundary=esp32frame",
      "Cache-Control": "no-store, no-cache, must-revalidate",
      "Connection": "keep-alive",
      "X-Accel-Buffering": "no"
    });
    clients.add(response);
    response.on("close", () => clients.delete(response));
    if (latestFrame) {
      response.write(
        `--esp32frame\r\nContent-Type: image/jpeg\r\nContent-Length: ${latestFrame.length}\r\n\r\n`
      );
      response.write(latestFrame);
      response.write("\r\n");
    }
    return;
  }

  response.statusCode = 404;
  response.setHeader("Content-Type", "text/plain");
  response.end("Not found");
});

async function main() {
  browser = await chromium.launch({
    headless: true,
    args: ["--no-sandbox", "--disable-dev-shm-usage"]
  });
  page = await browser.newPage({
    viewport: { width, height },
    deviceScaleFactor: 1,
    isMobile: false
  });

  console.log(`Loading ${targetUrl}`);
  await page.goto(targetUrl, { waitUntil: "networkidle", timeout: 60000 });
  await page.waitForTimeout(1000);

  server.listen(port, "0.0.0.0", () => {
    console.log(`Listening on port ${port}`);
  });
  captureLoop();
}

async function shutdown() {
  server.close();
  if (browser) await browser.close();
  process.exit(0);
}

process.on("SIGINT", shutdown);
process.on("SIGTERM", shutdown);

main().catch(error => {
  console.error(error);
  process.exit(1);
});
