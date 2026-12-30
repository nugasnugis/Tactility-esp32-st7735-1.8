// SPDX-License-Identifier: Apache-2.0
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#include <tactility/drivers/gpio.h>

struct ButtonControlConfig {
    struct GpioPinSpec pin_primary;
    // GPIO_PIN_SPEC_NONE selects one-button mode; see the binding description for the
    // resulting short/long press key mapping in each mode.
    struct GpioPinSpec pin_secondary;

    // Supplying all six pins enables direct directional navigation mode.
    struct GpioPinSpec pin_up;
    struct GpioPinSpec pin_down;
    struct GpioPinSpec pin_left;
    struct GpioPinSpec pin_right;
    struct GpioPinSpec pin_enter;
    struct GpioPinSpec pin_back;

    bool active_low;
    uint32_t debounce_ms;
    uint32_t long_press_ms;
    uint32_t repeat_delay_ms;
    uint32_t repeat_interval_ms;
};

#ifdef __cplusplus
}
#endif
