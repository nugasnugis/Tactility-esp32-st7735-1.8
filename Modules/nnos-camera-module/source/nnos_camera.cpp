// SPDX-License-Identifier: Apache-2.0
#include <nnos_camera/nnos_camera.h>

#include "../../../NNOS/camera-spi-protocol.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "rom/ets_sys.h"

#include <string.h>

namespace {
static constexpr spi_host_device_t CAMERA_HOST = SPI3_HOST;
static constexpr gpio_num_t CAMERA_SCLK = GPIO_NUM_13;
static constexpr gpio_num_t CAMERA_MOSI = GPIO_NUM_21;
static constexpr gpio_num_t CAMERA_MISO = GPIO_NUM_34;
static constexpr gpio_num_t CAMERA_CS = GPIO_NUM_15;
static constexpr gpio_num_t CAMERA_READY = GPIO_NUM_35;
static constexpr uint32_t CAMERA_SPI_HZ = 8000000;
static constexpr uint32_t READY_TIMEOUT_MS = 1500;

DMA_ATTR uint8_t txBuffer[NNOS_CAM_SPI_TRANSFER_SIZE] __attribute__((aligned(4)));
DMA_ATTR uint8_t rxBuffer[NNOS_CAM_SPI_TRANSFER_SIZE] __attribute__((aligned(4)));
spi_device_handle_t cameraDevice = nullptr;
SemaphoreHandle_t cameraMutex = nullptr;
uint32_t nextSequence = 1;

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

void makePacket(uint8_t type, uint32_t sequence, uint32_t frameId,
                const void* payload, uint16_t payloadLength) {
    memset(txBuffer, 0, sizeof(txBuffer));
    auto* header = reinterpret_cast<NnosCamSpiHeader*>(txBuffer);
    header->magic = NNOS_CAM_SPI_MAGIC;
    header->version = NNOS_CAM_SPI_VERSION;
    header->type = type;
    header->payload_length = payloadLength;
    header->sequence = sequence;
    header->frame_id = frameId;
    if (payload != nullptr && payloadLength > 0) {
        memcpy(txBuffer + NNOS_CAM_SPI_HEADER_SIZE, payload, payloadLength);
        header->payload_crc32 = crc32(txBuffer + NNOS_CAM_SPI_HEADER_SIZE, payloadLength);
    }
}

error_t waitForReady() {
    const TickType_t started = xTaskGetTickCount();
    const TickType_t timeout = pdMS_TO_TICKS(READY_TIMEOUT_MS);
    while (gpio_get_level(CAMERA_READY) == 0) {
        if ((xTaskGetTickCount() - started) >= timeout) {
            return ERROR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return ERROR_NONE;
}

error_t waitForReadyLow() {
    const TickType_t started = xTaskGetTickCount();
    const TickType_t timeout = pdMS_TO_TICKS(READY_TIMEOUT_MS);
    while (gpio_get_level(CAMERA_READY) != 0) {
        if ((xTaskGetTickCount() - started) >= timeout) {
            return ERROR_TIMEOUT;
        }
        ets_delay_us(10);
    }
    return ERROR_NONE;
}

error_t transferPacket(uint8_t type, uint32_t sequence, uint32_t frameId,
                       const void* requestPayload, uint16_t requestLength,
                       NnosCamSpiHeader* responseHeader, uint8_t* responsePayload) {
    if (requestLength > NNOS_CAM_SPI_PAYLOAD_SIZE) {
        return ERROR_INVALID_ARGUMENT;
    }
    makePacket(type, sequence, frameId, requestPayload, requestLength);
    error_t readyError = waitForReady();
    if (readyError != ERROR_NONE) {
        return readyError;
    }

    spi_transaction_t transaction{};
    transaction.length = NNOS_CAM_SPI_TRANSFER_SIZE * 8u;
    transaction.tx_buffer = txBuffer;
    transaction.rx_buffer = rxBuffer;
    const esp_err_t result = spi_device_transmit(cameraDevice, &transaction);
    if (result != ESP_OK) {
        return ERROR_IO;
    }

    // Do not start another transaction while READY is still HIGH for this one.
    // The slave drops READY after consuming the request and only raises it again
    // once the next DMA transaction has been queued.
    const error_t readyLowResult = waitForReadyLow();
    if (readyLowResult != ERROR_NONE) {
        return readyLowResult;
    }

    const auto* received = reinterpret_cast<const NnosCamSpiHeader*>(rxBuffer);
    if (received->magic != NNOS_CAM_SPI_MAGIC ||
        received->version != NNOS_CAM_SPI_VERSION ||
        received->payload_length > NNOS_CAM_SPI_PAYLOAD_SIZE) {
        return ERROR_IO;
    }
    const uint8_t* payload = rxBuffer + NNOS_CAM_SPI_HEADER_SIZE;
    if (crc32(payload, received->payload_length) != received->payload_crc32) {
        return ERROR_IO;
    }
    if (responseHeader != nullptr) {
        memcpy(responseHeader, received, sizeof(*responseHeader));
    }
    if (responsePayload != nullptr && received->payload_length > 0) {
        memcpy(responsePayload, payload, received->payload_length);
    }
    return ERROR_NONE;
}

/* One command response is clocked in the following NOP transaction. */
error_t commandExchange(uint8_t command, uint32_t frameId,
                        const void* requestPayload, uint16_t requestLength,
                        NnosCamSpiHeader* responseHeader, uint8_t* responsePayload) {
    NnosCamSpiHeader previousResponse{};
    const uint32_t commandSequence = nextSequence++;
    error_t result = transferPacket(command, commandSequence, frameId,
                                    requestPayload, requestLength, &previousResponse, nullptr);
    if (result != ERROR_NONE) {
        return result;
    }

    NnosCamSpiHeader response{};
    const uint32_t nopSequence = nextSequence++;
    result = transferPacket(NNOS_CAM_SPI_CMD_NOP, nopSequence, frameId,
                            nullptr, 0, &response, responsePayload);
    if (result != ERROR_NONE) {
        return result;
    }
    if (response.sequence != commandSequence) {
        return ERROR_IO;
    }
    if (responseHeader != nullptr) {
        memcpy(responseHeader, &response, sizeof(response));
    }
    if (response.type == NNOS_CAM_SPI_RSP_ERROR) {
        return ERROR_IO;
    }
    return ERROR_NONE;
}

error_t releaseFrame(uint32_t frameId) {
    NnosCamSpiHeader response{};
    const error_t result = commandExchange(NNOS_CAM_SPI_CMD_RELEASE_FRAME, frameId,
                                            nullptr, 0, &response, nullptr);
    if (result != ERROR_NONE) {
        return result;
    }
    return response.type == NNOS_CAM_SPI_RSP_ACK ? ERROR_NONE : ERROR_IO;
}

} // namespace

extern "C" {

error_t nnos_camera_spi_init(void) {
    if (cameraDevice != nullptr) {
        return ERROR_NONE;
    }
    if (cameraMutex == nullptr) {
        cameraMutex = xSemaphoreCreateMutex();
        if (cameraMutex == nullptr) {
            return ERROR_OUT_OF_MEMORY;
        }
    }

    gpio_config_t readyConfig{};
    readyConfig.pin_bit_mask = 1ULL << CAMERA_READY;
    readyConfig.mode = GPIO_MODE_INPUT;
    readyConfig.pull_up_en = GPIO_PULLUP_DISABLE;
    readyConfig.pull_down_en = GPIO_PULLDOWN_DISABLE;
    readyConfig.intr_type = GPIO_INTR_DISABLE;
    if (gpio_config(&readyConfig) != ESP_OK) {
        return ERROR_RESOURCE;
    }

    spi_bus_config_t busConfig{};
    busConfig.mosi_io_num = CAMERA_MOSI;
    busConfig.miso_io_num = CAMERA_MISO;
    busConfig.sclk_io_num = CAMERA_SCLK;
    busConfig.quadwp_io_num = -1;
    busConfig.quadhd_io_num = -1;
    busConfig.max_transfer_sz = NNOS_CAM_SPI_TRANSFER_SIZE;

    const esp_err_t busResult = spi_bus_initialize(CAMERA_HOST, &busConfig, SPI_DMA_CH_AUTO);
    if (busResult != ESP_OK) {
        return ERROR_RESOURCE;
    }

    spi_device_interface_config_t deviceConfig{};
    deviceConfig.clock_speed_hz = CAMERA_SPI_HZ;
    deviceConfig.mode = 0;
    deviceConfig.spics_io_num = CAMERA_CS;
    deviceConfig.queue_size = 1;

    if (spi_bus_add_device(CAMERA_HOST, &deviceConfig, &cameraDevice) != ESP_OK) {
        cameraDevice = nullptr;
        // Do not leave SPI3 reserved if device registration fails; the caller
        // may retry initialization after correcting a transient resource issue.
        spi_bus_free(CAMERA_HOST);
        return ERROR_RESOURCE;
    }
    return ERROR_NONE;
}

error_t nnos_camera_spi_ping(void) {
    const error_t initResult = nnos_camera_spi_init();
    if (initResult != ERROR_NONE) {
        return initResult;
    }
    xSemaphoreTake(cameraMutex, portMAX_DELAY);
    NnosCamSpiHeader response{};
    NnosCamSpiHello hello{};
    uint8_t payload[NNOS_CAM_SPI_PAYLOAD_SIZE]{};
    const error_t result = commandExchange(NNOS_CAM_SPI_CMD_PING, 0, nullptr, 0,
                                            &response, payload);
    if (result == ERROR_NONE && response.payload_length == sizeof(hello)) {
        memcpy(&hello, payload, sizeof(hello));
    }
    xSemaphoreGive(cameraMutex);
    if (result != ERROR_NONE) {
        return result;
    }
    if (response.type != NNOS_CAM_SPI_RSP_HELLO ||
        response.payload_length != sizeof(hello) ||
        hello.protocol_version != NNOS_CAM_SPI_VERSION) {
        return ERROR_NOT_SUPPORTED;
    }
    return ERROR_NONE;
}

error_t nnos_camera_spi_capture_jpeg(uint8_t* output, size_t outputCapacity,
                                     size_t* outputSize, uint16_t* width, uint16_t* height) {
    if (output == nullptr || outputSize == nullptr || width == nullptr || height == nullptr) {
        return ERROR_INVALID_ARGUMENT;
    }
    *outputSize = 0;
    *width = 0;
    *height = 0;

    const error_t initResult = nnos_camera_spi_init();
    if (initResult != ERROR_NONE) {
        return initResult;
    }

    xSemaphoreTake(cameraMutex, portMAX_DELAY);
    NnosCamSpiHeader response{};
    uint8_t payload[NNOS_CAM_SPI_PAYLOAD_SIZE]{};
    error_t result = commandExchange(NNOS_CAM_SPI_CMD_CAPTURE_NEXT, 0, nullptr, 0,
                                     &response, payload);
    if (result != ERROR_NONE || response.type != NNOS_CAM_SPI_RSP_FRAME_INFO ||
        response.payload_length != sizeof(NnosCamSpiFrameInfo)) {
        xSemaphoreGive(cameraMutex);
        return result == ERROR_NONE ? ERROR_IO : result;
    }

    NnosCamSpiFrameInfo info{};
    memcpy(&info, payload, sizeof(info));
    const uint32_t frameId = response.frame_id;
    if (frameId == 0 || info.jpeg_size == 0 || info.pixel_format != 1) {
        releaseFrame(frameId);
        xSemaphoreGive(cameraMutex);
        return ERROR_IO;
    }
    *width = info.width;
    *height = info.height;
    if (info.jpeg_size > outputCapacity) {
        releaseFrame(frameId);
        xSemaphoreGive(cameraMutex);
        return ERROR_BUFFER_OVERFLOW;
    }

    uint32_t offset = 0;
    while (offset < info.jpeg_size) {
        NnosCamSpiChunkRequest chunk{};
        chunk.offset = offset;
        const uint32_t remaining = info.jpeg_size - offset;
        chunk.length = static_cast<uint16_t>(
            remaining < NNOS_CAM_SPI_PAYLOAD_SIZE ? remaining : NNOS_CAM_SPI_PAYLOAD_SIZE);
        memset(payload, 0, sizeof(payload));
        result = commandExchange(NNOS_CAM_SPI_CMD_READ_CHUNK, frameId,
                                 &chunk, sizeof(chunk), &response, payload);
        if (result != ERROR_NONE || response.type != NNOS_CAM_SPI_RSP_FRAME_DATA ||
            response.frame_id != frameId || response.payload_length == 0 ||
            response.payload_length > chunk.length) {
            releaseFrame(frameId);
            xSemaphoreGive(cameraMutex);
            return result == ERROR_NONE ? ERROR_IO : result;
        }
        memcpy(output + offset, payload, response.payload_length);
        offset += response.payload_length;
    }

    result = releaseFrame(frameId);
    xSemaphoreGive(cameraMutex);
    if (result != ERROR_NONE) {
        return result;
    }
    *outputSize = offset;
    return ERROR_NONE;
}

} // extern "C"
