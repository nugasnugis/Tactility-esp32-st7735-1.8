// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <tactility/error.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize the wired SPI3 camera master. Safe to call more than once. */
error_t nnos_camera_spi_init(void);

/** Verify that the connected camera speaks the expected NNOS SPI protocol. */
error_t nnos_camera_spi_ping(void);

/** Capture one JPEG frame into caller-owned memory. This call blocks on the caller's task. */
error_t nnos_camera_spi_capture_jpeg(
    uint8_t* output,
    size_t output_capacity,
    size_t* output_size,
    uint16_t* width,
    uint16_t* height
);

#ifdef __cplusplus
}
#endif
