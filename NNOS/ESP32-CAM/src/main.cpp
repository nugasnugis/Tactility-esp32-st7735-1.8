#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include "esp_camera.h"
#include "esp_system.h"
#include "spi_transport.h"

// AI-Thinker ESP32-CAM with OV2640.
static constexpr int CAM_PWDN = 32;
static constexpr int CAM_RESET = -1;
static constexpr int CAM_XCLK = 0;
static constexpr int CAM_SIOD = 26;
static constexpr int CAM_SIOC = 27;
static constexpr int CAM_Y9 = 35;
static constexpr int CAM_Y8 = 34;
static constexpr int CAM_Y7 = 39;
static constexpr int CAM_Y6 = 36;
static constexpr int CAM_Y5 = 21;
static constexpr int CAM_Y4 = 19;
static constexpr int CAM_Y3 = 18;
static constexpr int CAM_Y2 = 5;
static constexpr int CAM_VSYNC = 25;
static constexpr int CAM_HREF = 23;
static constexpr int CAM_PCLK = 22;
static constexpr int FLASH_LED = 4;

namespace {
WebServer server(80);
Preferences preferences;
bool cameraReady = false;
bool setupMode = false;
uint32_t captureCount = 0;
uint32_t streamFrameCount = 0;

String jsonEscape(const String& value) {
  String out;
  out.reserve(value.length() + 8);
  for (char c : value) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<uint8_t>(c) >= 0x20) out += c;
  }
  return out;
}

bool startCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = CAM_Y2;
  config.pin_d1 = CAM_Y3;
  config.pin_d2 = CAM_Y4;
  config.pin_d3 = CAM_Y5;
  config.pin_d4 = CAM_Y6;
  config.pin_d5 = CAM_Y7;
  config.pin_d6 = CAM_Y8;
  config.pin_d7 = CAM_Y9;
  config.pin_xclk = CAM_XCLK;
  config.pin_pclk = CAM_PCLK;
  config.pin_vsync = CAM_VSYNC;
  config.pin_href = CAM_HREF;
  config.pin_sccb_sda = CAM_SIOD;
  config.pin_sccb_scl = CAM_SIOC;
  config.pin_pwdn = CAM_PWDN;
  config.pin_reset = CAM_RESET;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = FRAMESIZE_QQVGA; // 160x120 live source; matches the ST7735 width.
  config.jpeg_quality = 14;
  config.fb_count = psramFound() ? 2 : 1;

  const esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    return false;
  }
  return true;
}

void sendSetupPage() {
  const String page =
      "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>NNOS Camera Setup</title></head><body><h2>NNOS Camera Setup</h2>"
      "<p>Masukkan Wi-Fi yang sama dengan perangkat NNOS.</p>"
      "<form method='post' action='/configure'>"
      "<label>SSID <input name='ssid' maxlength='32' required></label><br>"
      "<label>Password <input name='password' type='password' maxlength='64'></label><br>"
      "<button type='submit'>Simpan dan sambungkan</button></form></body></html>";
  server.send(200, "text/html; charset=utf-8", page);
}

void handleConfigure() {
  if (!server.hasArg("ssid")) {
    server.send(400, "application/json", "{\"error\":\"ssid_required\"}");
    return;
  }
  String ssid = server.arg("ssid");
  String password = server.arg("password");
  ssid.trim();
  if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 64) {
    server.send(400, "application/json", "{\"error\":\"invalid_credentials\"}");
    return;
  }
  preferences.begin("nnos-cam", false);
  preferences.putString("ssid", ssid);
  preferences.putString("password", password);
  preferences.end();
  server.send(200, "text/plain; charset=utf-8",
              "Wi-Fi tersimpan. Kamera akan restart dan mencoba tersambung.");
  delay(700);
  ESP.restart();
}

void handleStatus() {
  const String ip = setupMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
  String body = "{";
  body += "\"device\":\"nnos-esp32cam-ai-thinker\",";
  body += "\"camera_ready\":" + String(cameraReady ? "true" : "false") + ",";
  body += "\"wifi_connected\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + ",";
  body += "\"setup_mode\":" + String(setupMode ? "true" : "false") + ",";
  body += "\"ip\":\"" + jsonEscape(ip) + "\",";
  body += "\"rssi_dbm\":" + String(WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0) + ",";
  body += "\"captures\":" + String(captureCount) + ",";
  body += "\"stream_frames\":" + String(streamFrameCount) + ",";
  body += "\"stream_path\":\"/stream.mjpg\"";
  body += "}";
  server.send(200, "application/json", body);
}

void handleCapture() {
  if (!cameraReady) {
    server.send(503, "application/json", "{\"error\":\"camera_unavailable\"}");
    return;
  }
  camera_fb_t* frame = esp_camera_fb_get();
  if (!frame) {
    server.send(500, "application/json", "{\"error\":\"capture_failed\"}");
    return;
  }

  WiFiClient client = server.client();
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Content-Disposition", "inline; filename=nnos-capture.jpg");
  server.setContentLength(frame->len);
  server.send(200, "image/jpeg", "");
  size_t offset = 0;
  uint32_t lastProgress = millis();
  while (offset < frame->len && client.connected()) {
    const size_t written = client.write(frame->buf + offset, frame->len - offset);
    if (written > 0) {
      offset += written;
      lastProgress = millis();
    } else {
      if (millis() - lastProgress > 3000) break;
      delay(1);
    }
  }
  if (offset == frame->len) ++captureCount;
  esp_camera_fb_return(frame);
}


bool writeAll(WiFiClient& client, const uint8_t* data, size_t length) {
  size_t offset = 0;
  uint32_t lastProgress = millis();
  while (offset < length && client.connected()) {
    const size_t written = client.write(data + offset, length - offset);
    if (written > 0) {
      offset += written;
      lastProgress = millis();
    } else {
      if (millis() - lastProgress > 3000) return false;
      delay(1);
    }
  }
  return offset == length;
}

void handleStream() {
  if (!cameraReady || WiFi.status() != WL_CONNECTED) {
    server.send(503, "application/json", "{\"error\":\"camera_or_wifi_unavailable\"}");
    return;
  }

  WiFiClient client = server.client();
  client.setNoDelay(true);
  client.print(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: multipart/x-mixed-replace; boundary=nnosframe\r\n"
      "Cache-Control: no-store, no-cache, must-revalidate\r\n"
      "Pragma: no-cache\r\n"
      "Connection: close\r\n\r\n");

  // Continuous live frames: no recording and no SD access on this camera board.
  // QQVGA JPEG keeps latency and bandwidth low; it maps directly to 160 px display width.
  while (client.connected()) {
    camera_fb_t* frame = esp_camera_fb_get();
    if (!frame) {
      delay(2);
      continue;
    }

    char partHeader[96];
    const int headerLength = snprintf(
        partHeader, sizeof(partHeader),
        "--nnosframe\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
        static_cast<unsigned>(frame->len));

    const bool sent =
        headerLength > 0 &&
        writeAll(client, reinterpret_cast<const uint8_t*>(partHeader),
                 static_cast<size_t>(headerLength)) &&
        writeAll(client, frame->buf, frame->len) &&
        writeAll(client, reinterpret_cast<const uint8_t*>("\r\n"), 2);
    esp_camera_fb_return(frame);

    if (!sent) break;
    ++streamFrameCount;
    delay(1);
  }
  client.stop();
}

void handleNotFound() {
  server.send(404, "application/json", "{\"error\":\"not_found\"}");
}

void startSetupAccessPoint() {
  const uint64_t mac = ESP.getEfuseMac();
  char suffix[9];
  snprintf(suffix, sizeof(suffix), "%08X", static_cast<uint32_t>(mac));
  const String ssid = String("NNOS-CAM-") + String(suffix).substring(4);
  const String password = String("NNOS") + String(suffix).substring(4);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(ssid.c_str(), password.c_str());
  setupMode = true;
  Serial.printf("Setup Wi-Fi: %s\n", ssid.c_str());
  Serial.printf("Setup password: %s\n", password.c_str());
  Serial.printf("Open http://%s/\n", WiFi.softAPIP().toString().c_str());
}

void connectWiFi() {
  preferences.begin("nnos-cam", true);
  String ssid = preferences.getString("ssid", "");
  String password = preferences.getString("password", "");
  preferences.end();

  if (ssid.isEmpty()) {
    startSetupAccessPoint();
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), password.c_str());
  Serial.printf("Connecting to Wi-Fi: %s\n", ssid.c_str());
  const uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - started < 15000) {
    delay(250);
    Serial.print('.');
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("NNOS-CAM IP: %s\n", WiFi.localIP().toString().c_str());
    setupMode = false;
  } else {
    Serial.println("Wi-Fi connection failed; entering setup AP.");
    startSetupAccessPoint();
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  pinMode(FLASH_LED, OUTPUT);
  digitalWrite(FLASH_LED, LOW);

  cameraReady = startCamera();
  if (!nnos_camera_spi_start(cameraReady)) {
    Serial.println("NNOS SPI transport failed to start");
  }
  connectWiFi();

  server.on("/", HTTP_GET, sendSetupPage);
  server.on("/setup", HTTP_GET, sendSetupPage);
  server.on("/configure", HTTP_POST, handleConfigure);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/capture", HTTP_GET, handleCapture);
  server.on("/stream.mjpg", HTTP_GET, handleStream);
  server.onNotFound(handleNotFound);
  server.begin();
  Serial.println("NNOS ESP32-CAM HTTP service ready.");
}

void loop() {
  server.handleClient();
  delay(2);
}
