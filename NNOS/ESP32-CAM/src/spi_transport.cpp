// SPDX-License-Identifier: Apache-2.0
#include "spi_transport.h"

#include "../../camera-spi-protocol.h"

#include <Arduino.h>
#include "esp_camera.h"
#include "esp_attr.h"
#include "driver/gpio.h"
#include "driver/spi_slave.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rom/ets_sys.h"

#include <string.h>

namespace {
static constexpr spi_host_device_t CAMERA_SPI_HOST = VSPI_HOST;
static constexpr gpio_num_t CAMERA_SPI_MOSI = GPIO_NUM_13;
static constexpr gpio_num_t CAMERA_SPI_MISO = GPIO_NUM_12;
static constexpr gpio_num_t CAMERA_SPI_SCLK = GPIO_NUM_14;
static constexpr gpio_num_t CAMERA_SPI_CS = GPIO_NUM_15;
static constexpr gpio_num_t CAMERA_SPI_READY = GPIO_NUM_2;

DMA_ATTR uint8_t txBuffer[NNOS_CAM_SPI_TRANSFER_SIZE] __attribute__((aligned(4)));
DMA_ATTR uint8_t rxBuffer[NNOS_CAM_SPI_TRANSFER_SIZE] __attribute__((aligned(4)));

camera_fb_t* heldFrame = nullptr;
uint32_t nextFrameId = 1;
uint32_t heldFrameId = 0;
bool sensorReady = false;

uint32_t crc32(const uint8_t* data, size_t length) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < length; ++i) {
    crc ^= data[i];
    for (unsigned bit = 0; bit < 8; ++bit) {
      const uint32_t mask = 0u - (crc & 1u);
      crc = (crc >> 1u) ^ (0xEDB88320u & mask);
    }
  }
  return ~crc;
}

void stagePacket(uint8_t type, uint32_t sequence, uint32_t frameId,
                 const void* payload, uint16_t payloadLength) {
  memset(txBuffer, 0, sizeof(txBuffer));
  auto* header = reinterpret_cast<NnosCamSpiHeader*>(txBuffer);
  header->magic = NNOS_CAM_SPI_MAGIC;
  header->version = NNOS_CAM_SPI_VERSION;
  header->type = type;
  header->payload_length = payloadLength;
  header->sequence = sequence;
  header->frame_id = frameId;
  if (payload && payloadLength > 0) {
    memcpy(txBuffer + NNOS_CAM_SPI_HEADER_SIZE, payload, payloadLength);
    header->payload_crc32 = crc32(txBuffer + NNOS_CAM_SPI_HEADER_SIZE, payloadLength);
  }
}

void stageError(uint32_t sequence, uint32_t frameId, uint8_t code) {
  NnosCamSpiErrorPayload payload{};
  payload.code = code;
  stagePacket(NNOS_CAM_SPI_RSP_ERROR, sequence, frameId, &payload, sizeof(payload));
}

bool requestIsValid(const NnosCamSpiHeader* header) {
  if (header->magic != NNOS_CAM_SPI_MAGIC ||
      header->version != NNOS_CAM_SPI_VERSION ||
      header->payload_length > NNOS_CAM_SPI_PAYLOAD_SIZE) {
    return false;
  }
  const uint8_t* payload = rxBuffer + NNOS_CAM_SPI_HEADER_SIZE;
  return crc32(payload, header->payload_length) == header->payload_crc32;
}

void processRequest() {
  const auto* request = reinterpret_cast<const NnosCamSpiHeader*>(rxBuffer);
  if (!requestIsValid(request)) {
    stageError(0, 0, NNOS_CAM_SPI_ERROR_BAD_PACKET);
    return;
  }

  const uint8_t* payload = rxBuffer + NNOS_CAM_SPI_HEADER_SIZE;
  switch (request->type) {
    case NNOS_CAM_SPI_CMD_NOP:
      stagePacket(NNOS_CAM_SPI_RSP_ACK, request->sequence, request->frame_id, nullptr, 0);
      break;

    case NNOS_CAM_SPI_CMD_PING: {
      // A new master session may follow a reset in the middle of a frame transfer.
      // Release any orphaned camera buffer before announcing the new session.
      if (heldFrame != nullptr) {
        esp_camera_fb_return(heldFrame);
        heldFrame = nullptr;
        heldFrameId = 0;
      }
      NnosCamSpiHello hello{};
      hello.protocol_version = NNOS_CAM_SPI_VERSION;
      hello.max_payload = NNOS_CAM_SPI_PAYLOAD_SIZE;
      hello.capabilities = sensorReady ? 0x03u : 0u;
      stagePacket(NNOS_CAM_SPI_RSP_HELLO, request->sequence, 0, &hello, sizeof(hello));
      break;
    }

    case NNOS_CAM_SPI_CMD_CAPTURE_NEXT: {
      if (!sensorReady) {
        stageError(request->sequence, 0, NNOS_CAM_SPI_ERROR_CAMERA_UNAVAILABLE);
        break;
      }
      if (heldFrame != nullptr) {
        stageError(request->sequence, heldFrameId, NNOS_CAM_SPI_ERROR_BUSY);
        break;
      }
      heldFrame = esp_camera_fb_get();
      if (heldFrame == nullptr || heldFrame->format != PIXFORMAT_JPEG) {
        if (heldFrame != nullptr) {
          esp_camera_fb_return(heldFrame);
          heldFrame = nullptr;
        }
        stageError(request->sequence, 0, NNOS_CAM_SPI_ERROR_CAPTURE_FAILED);
        break;
      }
      const uint32_t frameId = nextFrameId++;
      heldFrameId = frameId;
      NnosCamSpiFrameInfo info{};
      info.width = heldFrame->width;
      info.height = heldFrame->height;
      info.jpeg_size = heldFrame->len;
      info.pixel_format = 1;
      stagePacket(NNOS_CAM_SPI_RSP_FRAME_INFO, request->sequence, frameId, &info, sizeof(info));
      break;
    }

    case NNOS_CAM_SPI_CMD_READ_CHUNK: {
      if (heldFrame == nullptr || request->frame_id == 0 || request->frame_id != heldFrameId) {
        stageError(request->sequence, request->frame_id, NNOS_CAM_SPI_ERROR_NO_FRAME);
        break;
      }
      if (request->payload_length != sizeof(NnosCamSpiChunkRequest)) {
        stageError(request->sequence, request->frame_id, NNOS_CAM_SPI_ERROR_BAD_PACKET);
        break;
      }
      NnosCamSpiChunkRequest chunk{};
      memcpy(&chunk, payload, sizeof(chunk));
      if (chunk.length == 0 || chunk.length > NNOS_CAM_SPI_PAYLOAD_SIZE ||
          chunk.offset >= heldFrame->len) {
        stageError(request->sequence, request->frame_id, NNOS_CAM_SPI_ERROR_BAD_OFFSET);
        break;
      }
      const size_t remaining = heldFrame->len - chunk.offset;
      const size_t count = remaining < chunk.length ? remaining : chunk.length;
      stagePacket(NNOS_CAM_SPI_RSP_FRAME_DATA, request->sequence, request->frame_id,
                  heldFrame->buf + chunk.offset, static_cast<uint16_t>(count));
      break;
    }

    case NNOS_CAM_SPI_CMD_RELEASE_FRAME:
      if (heldFrame != nullptr) {
        esp_camera_fb_return(heldFrame);
        heldFrame = nullptr;
        heldFrameId = 0;
      }
      stagePacket(NNOS_CAM_SPI_RSP_ACK, request->sequence, request->frame_id, nullptr, 0);
      break;

    default:
      stageError(request->sequence, request->frame_id, NNOS_CAM_SPI_ERROR_BAD_PACKET);
      break;
  }
}

void spiTransportTask(void*) {
  for (;;) {
    memset(rxBuffer, 0, sizeof(rxBuffer));

    spi_slave_transaction_t transaction{};
    transaction.length = NNOS_CAM_SPI_TRANSFER_SIZE * 8u;
    transaction.tx_buffer = txBuffer;
    transaction.rx_buffer = rxBuffer;

    // Queue the DMA transaction before asserting READY, so the master can never
    // clock the bus before the slave peripheral is armed.
    esp_err_t result = spi_slave_queue_trans(CAMERA_SPI_HOST, &transaction, portMAX_DELAY);
    if (result == ESP_OK) {
      gpio_set_level(CAMERA_SPI_READY, 1);
      spi_slave_transaction_t* completed = nullptr;
      result = spi_slave_get_trans_result(CAMERA_SPI_HOST, &completed, portMAX_DELAY);
    }
    gpio_set_level(CAMERA_SPI_READY, 0);
    // Keep a measurable low phase between transactions. The master observes
    // this before accepting the next READY-high edge.
    ets_delay_us(100);

    if (result == ESP_OK) {
      processRequest();
    } else {
      stageError(0, 0, NNOS_CAM_SPI_ERROR_BAD_PACKET);
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }
}
}  // namespace

bool nnos_camera_spi_start(bool camera_ready) {
  sensorReady = camera_ready;

  gpio_config_t readyConfig{};
  readyConfig.pin_bit_mask = 1ULL << CAMERA_SPI_READY;
  readyConfig.mode = GPIO_MODE_OUTPUT;
  readyConfig.pull_up_en = GPIO_PULLUP_DISABLE;
  readyConfig.pull_down_en = GPIO_PULLDOWN_ENABLE;
  readyConfig.intr_type = GPIO_INTR_DISABLE;
  if (gpio_config(&readyConfig) != ESP_OK) {
    Serial.println("NNOS SPI: READY GPIO configuration failed");
    return false;
  }
  gpio_set_level(CAMERA_SPI_READY, 0);

  spi_bus_config_t busConfig{};
  busConfig.mosi_io_num = CAMERA_SPI_MOSI;
  busConfig.miso_io_num = CAMERA_SPI_MISO;
  busConfig.sclk_io_num = CAMERA_SPI_SCLK;
  busConfig.quadwp_io_num = -1;
  busConfig.quadhd_io_num = -1;
  busConfig.max_transfer_sz = NNOS_CAM_SPI_TRANSFER_SIZE;

  spi_slave_interface_config_t slaveConfig{};
  slaveConfig.spics_io_num = CAMERA_SPI_CS;
  slaveConfig.flags = 0;
  slaveConfig.queue_size = 1;
  slaveConfig.mode = 0;

  const esp_err_t initResult =
      spi_slave_initialize(CAMERA_SPI_HOST, &busConfig, &slaveConfig, SPI_DMA_CH_AUTO);
  if (initResult != ESP_OK) {
    Serial.printf("NNOS SPI: slave initialization failed: 0x%x\n", initResult);
    return false;
  }

  NnosCamSpiHello hello{};
  hello.protocol_version = NNOS_CAM_SPI_VERSION;
  hello.max_payload = NNOS_CAM_SPI_PAYLOAD_SIZE;
  hello.capabilities = sensorReady ? 0x03u : 0u;
  stagePacket(NNOS_CAM_SPI_RSP_HELLO, 0, 0, &hello, sizeof(hello));

  const BaseType_t taskResult =
      xTaskCreatePinnedToCore(spiTransportTask, "nnos-cam-spi", 6144, nullptr, 4, nullptr, 0);
  if (taskResult != pdPASS) {
    spi_slave_free(CAMERA_SPI_HOST);
    Serial.println("NNOS SPI: could not create transport task");
    return false;
  }

  Serial.println("NNOS SPI: slave ready (SCLK=14 MOSI=13 MISO=12 CS=15 READY=2)");
  return true;
}
