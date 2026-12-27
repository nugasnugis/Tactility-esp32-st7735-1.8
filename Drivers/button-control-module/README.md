# Button Control

Kernel driver for navigating apps with GPIO buttons. It exposes a restricted `KEYBOARD_TYPE` device (`tactility/drivers/keyboard.h`) rather than an LVGL encoder input device. Text fields therefore keep the software keyboard available.

Devicetree binding: `tactility,button-control` (see `bindings/tactility,button-control.yaml`).

## Modes

- **One button:** `pin-primary` only. Short press moves focus to the next control; long press activates it.
- **Two buttons:** `pin-primary` short press activates, long press sends Escape; `pin-secondary` short press moves focus next, long press moves focus previous.
- **Six buttons:** provide all of `pin-up`, `pin-down`, `pin-left`, `pin-right`, `pin-enter`, and `pin-back`. They send the corresponding arrow keys, Enter, and Escape. Each button sends its key on release; `long-press-ms` is not used. Partial directional configurations are rejected.

Short/long press in the legacy modes is decided on release by comparing the hold duration with `long-press-ms`.

## Six-button example

```dts
buttons {
    compatible = "tactility,button-control";
    pin-up = <&gpio0 32 GPIO_FLAG_PULL_UP>;
    pin-down = <&gpio0 33 GPIO_FLAG_PULL_UP>;
    pin-left = <&gpio0 27 GPIO_FLAG_PULL_UP>;
    pin-right = <&gpio0 14 GPIO_FLAG_PULL_UP>;
    pin-enter = <&gpio0 25 GPIO_FLAG_PULL_UP>;
    pin-back = <&gpio0 26 GPIO_FLAG_PULL_UP>;
    active-low;
    debounce-ms = <20>;
};
```

## Legacy two-button example

```dts
buttons {
    compatible = "tactility,button-control";
    pin-primary = <&gpio0 37 GPIO_FLAG_NONE>;
    pin-secondary = <&gpio0 39 GPIO_FLAG_NONE>;
};
```

## License

[Apache License Version 2.0](LICENSE-Apache-2.0.md)
