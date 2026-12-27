// SPDX-License-Identifier: Apache-2.0
#include <Arduino.h>
#include "esp_camera.h"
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

static bool startCamera() {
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
  config.frame_size = FRAMESIZE_QQVGA; // 160x120 for the 160x128 ST7735.
  config.jpeg_quality = 14;
  config.fb_count = psramFound() ? 2 : 1;

  const esp_err_t result = esp_camera_init(&config);
  if (result != ESP_OK) {
    Serial.printf("OV2640 initialization failed: 0x%x\n", result);
    return false;
  }
  sensor_t* sensor = esp_camera_sensor_get();
  if (sensor != nullptr) {
    sensor->set_framesize(sensor, FRAMESIZE_QQVGA);
  }
  Serial.println("OV2640 initialized at QQVGA JPEG");
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(400);
  pinMode(FLASH_LED, OUTPUT);
  digitalWrite(FLASH_LED, LOW);

  const bool cameraReady = startCamera();
  if (!nnos_camera_spi_start(cameraReady)) {
    Serial.println("NNOS wired SPI transport failed to start");
  } else {
    Serial.println("NNOS camera ready on wired SPI; Wi-Fi is not used");
  }
}

void loop() {
  delay(1000);
}
