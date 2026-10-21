# LCD Clock

Firmware for the birthday wall clock: an E32R40T (ESP32-WROOM-32E, 4.0" ST7796
320x480, XPT2046 resistive touch) in landscape. Plan, parts and housing live in
the vault: `Personal/Projects/LCDClock/`.

## Build and flash

```bash
cp include/secrets.example.h include/secrets.h   # then fill in Wi-Fi
pio run                      # build
pio run -t upload            # flash over USB-C
pio device monitor           # serial log, 115200
```

Stack: Arduino framework on PlatformIO, pinned in `platformio.ini`
(espressif32 7.0.1 = Arduino core 2.0.17), LovyanGFX for display and touch,
RTClib for the DS3231.

## Time

1. **NTP from kismet** (`192.168.1.115`, chrony). Each sync is written to the RTC.
2. **DS3231 RTC** (UTC) sets the clock at boot, before Wi-Fi.
3. Neither: the screen shows `--:--` instead of a wrong time.

Time zone and DST come from `TZ_POSIX` in `include/config.h`.

## Bring-up checks

| Check | Expect | If not |
|---|---|---|
| Boot color bars | Red, green, blue, each labeled correctly | Swapped red/blue: `rgb_order` in `display.h`. Negative colors: `invert` |
| Orientation | Landscape, upright in the stand | `lcd.setRotation(3)` in `main.cpp` |
| Status line | `WiFi ok`, `time NTP`, `RTC ok` | WiFi: `secrets.h`. RTC missing: check I2C wiring (SDA IO32, SCL IO25) |
| Noise on screen | Clean image | Lower `freq_write` in `display.h` to 27 MHz |

Turn the color test off with `SHOW_COLOR_TEST` in `config.h` once it's right.

## Toolchain note

Homebrew's PlatformIO lacked the `intelhex` module that esptool needs
(`ModuleNotFoundError: No module named 'intelhex'`). Fix, again after a
`brew upgrade platformio` if it comes back:

```bash
"$(brew --prefix platformio)/libexec/bin/python" -m pip install intelhex
```
