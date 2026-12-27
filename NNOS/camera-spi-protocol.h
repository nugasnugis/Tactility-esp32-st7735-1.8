// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * NNOS wired camera transport protocol, version 1.
 *
 * One fixed-size full-duplex SPI transaction carries one request and the
 * response staged by the previous transaction. The READY line is asserted
 * while a response is available. The master waits for READY, clocks one
 * transaction, then waits again before reading the response to its request.
 */
#define NNOS_CAM_SPI_MAGIC 0x53434E4Eu /* "NNCS" little-endian */
#define NNOS_CAM_SPI_VERSION 1u
#define NNOS_CAM_SPI_TRANSFER_SIZE 1024u
#define NNOS_CAM_SPI_HEADER_SIZE 20u
#define NNOS_CAM_SPI_PAYLOAD_SIZE (NNOS_CAM_SPI_TRANSFER_SIZE - NNOS_CAM_SPI_HEADER_SIZE)

#if defined(__GNUC__)
#define NNOS_CAM_SPI_PACKED __attribute__((packed))
#else
#define NNOS_CAM_SPI_PACKED
#endif

enum NnosCamSpiType {
    NNOS_CAM_SPI_CMD_NOP = 0x00,
    NNOS_CAM_SPI_CMD_PING = 0x01,
    NNOS_CAM_SPI_CMD_CAPTURE_NEXT = 0x02,
    NNOS_CAM_SPI_CMD_READ_CHUNK = 0x03,
    NNOS_CAM_SPI_CMD_RELEASE_FRAME = 0x04,

    NNOS_CAM_SPI_RSP_HELLO = 0x81,
    NNOS_CAM_SPI_RSP_ACK = 0x82,
    NNOS_CAM_SPI_RSP_FRAME_INFO = 0x83,
    NNOS_CAM_SPI_RSP_FRAME_DATA = 0x84,
    NNOS_CAM_SPI_RSP_ERROR = 0xFF,
};

enum NnosCamSpiError {
    NNOS_CAM_SPI_ERROR_NONE = 0,
    NNOS_CAM_SPI_ERROR_BAD_PACKET = 1,
    NNOS_CAM_SPI_ERROR_CAMERA_UNAVAILABLE = 2,
    NNOS_CAM_SPI_ERROR_CAPTURE_FAILED = 3,
    NNOS_CAM_SPI_ERROR_NO_FRAME = 4,
    NNOS_CAM_SPI_ERROR_BAD_OFFSET = 5,
    NNOS_CAM_SPI_ERROR_BUSY = 6,
};

struct NNOS_CAM_SPI_PACKED NnosCamSpiHeader {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint16_t payload_length;
    uint32_t sequence;
    uint32_t frame_id;
    uint32_t payload_crc32;
};

struct NNOS_CAM_SPI_PACKED NnosCamSpiFrameInfo {
    uint16_t width;
    uint16_t height;
    uint32_t jpeg_size;
    uint8_t pixel_format; /* 1 = JPEG */
    uint8_t reserved[3];
};

struct NNOS_CAM_SPI_PACKED NnosCamSpiChunkRequest {
    uint32_t offset;
    uint16_t length;
    uint16_t reserved;
};

struct NNOS_CAM_SPI_PACKED NnosCamSpiErrorPayload {
    uint8_t code;
    uint8_t reserved[3];
};

struct NNOS_CAM_SPI_PACKED NnosCamSpiHello {
    uint16_t protocol_version;
    uint16_t max_payload;
    uint32_t capabilities; /* bit 0: still capture, bit 1: JPEG chunk read */
};

#if defined(__cplusplus)
static_assert(sizeof(NnosCamSpiHeader) == NNOS_CAM_SPI_HEADER_SIZE, "NNOS camera SPI header size mismatch");
static_assert(sizeof(NnosCamSpiFrameInfo) == 12, "NNOS camera frame info size mismatch");
static_assert(sizeof(NnosCamSpiChunkRequest) == 8, "NNOS camera chunk request size mismatch");
#endif

#ifdef __cplusplus
}
#endif
