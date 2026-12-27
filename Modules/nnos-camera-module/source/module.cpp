// SPDX-License-Identifier: Apache-2.0
#include <tactility/error.h>
#include <tactility/module.h>

extern "C" {

static error_t start() {
    return ERROR_NONE;
}

static error_t stop() {
    return ERROR_NONE;
}

Module nnos_camera_module = {
    .name = "nnos-camera",
    .start = start,
    .stop = stop,
    .drivers = nullptr,
    .symbols = nullptr,
    .internal = nullptr,
};

}
