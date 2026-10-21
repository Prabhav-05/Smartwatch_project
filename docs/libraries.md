# Build Setup and Libraries

## PlatformIO (the supported build)

`firmware/platformio.ini` pins the platform and libraries, so there is
nothing to install by hand.

1. Install PlatformIO: the **PlatformIO IDE** extension for VS Code, or
   `pip install platformio` for the command line.
2. Open the `firmware/` folder, or `cd firmware` in a terminal.
3. Build and flash:
   ```bash
   pio run -e xiao -t upload
   pio device monitor        # 115200 baud
   ```

| Environment | What it is |
|---|---|
| `xiao` (default) | pioarduino (Arduino-ESP32 3.3.12 on ESP-IDF 5.5.5), with the Arduino core **recompiled** through `custom_sdkconfig`: power management, FreeRTOS tickless idle and Bluetooth modem sleep switched on. This is the build that light-sleeps. The first build compiles ESP-IDF and takes a long time (budget 15–30 min and a few GB of disk); after that it's normal speed. |
| `xiao_stock` | The same firmware on the prebuilt Arduino core, with no light sleep (~20 mA idle). Only a fallback for telling a light-sleep problem apart from a code problem. `xiao` swaps its rebuilt libraries into the shared framework folder, so switching between the two environments costs a re-download or a recompile each time. Stick to `xiao`. |

**Why not the Arduino IDE?**
- Espressif's prebuilt Arduino core has `CONFIG_PM_ENABLE` and tickless idle
  switched off, so `esp_pm_configure()` can't enable light sleep.
  [Lib-builder config](https://github.com/espressif/esp32-arduino-lib-builder/blob/master/configs/defconfig.common);
  the pull request adding it is still a draft:
  [arduino-esp32#9083](https://github.com/espressif/arduino-esp32/pull/9083).
- The sketch still compiles in the Arduino IDE (board **XIAO_ESP32C3**).
  It just runs awake, like `xiao_stock`.

**On Windows** run `pio` from PowerShell or cmd. ESP-IDF's tool installer
refuses to run inside Git Bash/MSYS ("MSys/Mingw is not supported").

## Libraries (installed by PlatformIO)

| Library | Author | What it does |
|---|---|---|
| **NimBLE-Arduino** 2.x | h2zero | Lightweight BLE stack (less RAM than Bluedroid) |
| **U8g2** | olikraus | Fonts and drawing for the SSD1327 OLED |
| **RTClib** | Adafruit | `DateTime` and the optional DS3231 |

The watch drives the MPU6050 registers directly (FIFO batches, internal
clock), so it no longer needs Adafruit MPU6050. The separate test sketches
(`firmware/mpu6050_test` and others) still use it in the Arduino IDE.

There is no WiFi code in the watch. The phone provides time and weather over
BLE.

## Notes

- **U8g2 constructor.** The firmware uses `U8G2_SSD1327_MIDAS_128X128_F_HW_I2C`.
  That's nominally 128×128, but this panel is 128×96, so keep Y coordinates
  within 0–95. If your OLED uses a different controller (check the marking on
  the back; sometimes it's an SH1106 or SSD1306), swap the constructor in
  `display.cpp`.
- **Light sleep and USB.** The C3's USB serial port stops while the chip
  sleeps. The firmware stays awake while a computer is attached, for 15 s
  after boot, and in "USB mode" (both buttons held 2 s). See
  [POWER.md](POWER.md).

## Host unit tests

The pure firmware logic (CONFIG payload parsing, shake freshness, step-goal
clamp, midnight rollover) is tested on the host, without an Arduino
toolchain:

```
make -C firmware/test test
```

This needs a C++ compiler (`g++`/`clang++`). The Android DND window math has
a JVM test:

```
cd android/SmartWatchCompanion && ./gradlew testDebugUnitTest
```
