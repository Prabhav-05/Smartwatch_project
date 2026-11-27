# Power and Battery Life

**2026-10-31 audit:** the owner reports about 18 hours with Smart AOD.
The previous 3–6 day estimate below was not measured and did not match that
experience. See [the current audit](SOFTWARE_POWER_AUDIT_2026-10-31.md) for
confirmed faults, installed fixes, device evidence and the measurement plan.

The watch runs on a 450 mAh, 3.7 V LiPo. Before this rework a charge lasted
**under 12 hours**, which means it averaged more than 37 mA. This page explains
where that went, how commercial watches avoid it, what the firmware does now,
and how to measure the result.

## Where the current went

| Cause | Why it cost so much |
|---|---|
| The CPU never slept | `loop()` ran every 10–25 ms and the Arduino core has power management compiled out, so the ESP32-C3 sat at 80 MHz around the clock: roughly 13–18 mA before anything else (Espressif's modem-sleep figures). |
| "Wrist raise" was really "any motion" | The MPU6050 motion interrupt fired on any jolt above ~80 mg and woke the screen to full brightness, re-armed every 2 s. Walking, typing or gesturing kept the OLED bright all day. |
| Full brightness by default | The app's default brightness was 100 % (contrast 255), and OLED current scales with it. |
| Long bright phase | 7 s bright, then dim until 20 s, after every wake. |
| Constant sensor polling | The accelerometer was read over I2C 25 times a second, which kept the CPU busy. The MPU was also clocked from a gyro, which can keep that gyro's drive running in standby. |
| Smaller leaks | The MPU interrupt line was configured active-low into a pull-down (~70 µA all day), and the phone asked for the fastest connection interval (7.5–15 ms) after every single write. |

## How commercial watches do it

Every long-lasting watch follows the same pattern. The main processor is off
almost all the time, and the always-on jobs are handed to hardware that sips
microamps.

- **Sleep between events, never poll.** Firmware is event-driven on an RTOS
  with tickless idle, so the CPU sleeps until the next interrupt or timer.
  PineTime's own docs boil it down to "enable only what you need when you
  need it… put the MCU to sleep as often as possible."
  [PineTime wiki](https://wiki.pine64.org/wiki/PineTime_Development)
- **The display holds its image and updates rarely when idle.**
  - Bangle.js 2 uses a memory LCD and idles at 0.15–0.3 mA with the clock
    showing, which gives about a month on 175 mAh. A face that updates every
    second costs more: 0.5 mA. [espruino.com](https://www.espruino.com/Bangle.js2)
  - Apple's always-on mode drops the panel from 60 Hz to 1 Hz.
    [Gizmodo](https://gizmodo.com/the-clever-tech-powering-the-new-apple-watchs-always-on-1838350997)
  - Wear OS ambient mode updates about once a minute, keeps the screen mostly
    black, and shifts pixels against burn-in.
    [Android docs](https://developer.android.com/reference/androidx/wear/ambient/AmbientLifecycleObserver.AmbientDetails)
- **Dedicated hardware for always-on jobs.**
  - Accelerometers count steps and detect wrist tilt themselves. Bosch's
    BMA400 counts steps at under 4 µA, and the BMA423 has a wrist-wear
    wake-up feature.
    [Bosch](https://www.bosch-sensortec.com/products/motion-sensors/accelerometers/bma400/)
  - Qualcomm's W5+ hands the always-on display, notifications and sensors to
    a separate low-power co-processor and claims 30–60 % lower power.
    [Qualcomm](https://www.qualcomm.com/content/dam/qcomm-martech/dm-assets/documents/Snapdragon-W5%2BW5-Gen1-platform-product-brief.pdf)
- **Bluetooth stays connected, but slowly.**
  - The watch, as the peripheral, asks for a long connection interval plus
    peripheral latency, and speeds up only for bursts.
  - Android's own "low power" setting is 100–125 ms with latency 2.
    [AOSP config](https://android.googlesource.com/platform/packages/apps/Bluetooth/+/0ec1e3f%5E%21/)
  - Apple's accessory rules cap the effective interval at 2 s.
    [Silicon Labs on Apple's rules](https://docs.silabs.com/bluetooth/8.3.0/mobile-apps-suitable-connection-parameters)
- **A Bluetooth chip built for coin-cell sleep currents.**
  - The new Pebble 2 Duo moved to Nordic's nRF52840 and went from about
    7 days to a claimed 30.
    [Notebookcheck](https://www.notebookcheck.net/The-Core-2-Duo-is-a-149-PebbleOS-smartwatch-with-a-month-of-battery-life.981483.0.html)
  - PineTime and Bangle.js 2 use the same family.

**ESP32-C3 limits.** With Bluetooth connected, the C3's best light sleep is
about **2.3 mA** when it has to keep its 40 MHz crystal running (the XIAO has
no 32 kHz crystal). With a 32 kHz crystal it would be 140 µA. Its internal RC
oscillator can't hold a connection at all.
[Espressif power-save example](https://github.com/espressif/esp-idf/tree/master/examples/bluetooth/nimble/power_save),
[ESP32-C3 BLE low-power guide](https://docs.espressif.com/projects/esp-idf/en/v5.3.6/esp32c3/api-guides/ble/ble-low-power-mode.html)

That floor is fine for days of battery, not weeks (see
[Hardware upgrades](#hardware-upgrades)).

## What the firmware does now

| Layer | What happens | Code |
|---|---|---|
| Automatic light sleep | The PlatformIO build (`env:xiao`) rebuilds the Arduino core with ESP-IDF power management, tickless idle and Bluetooth modem sleep. Whenever every task is waiting, the chip light-sleeps, and the radio wakes it for each connection event. | `platformio.ini`, `power.cpp` |
| No polling | Each module asks for its next turn with `powerWakeWithin(ms)`. `loop()` sleeps in `powerIdle()` until then, or until a button, the motion interrupt or a phone message wakes it. | `power.cpp` |
| Buttons | Level interrupts that are also light-sleep wake sources. The 100 Hz polling task is gone. | `button.cpp` |
| Motion | The MPU6050 buffers accelerometer samples at 25 Hz in its own FIFO. The ESP32 reads them in batches: every 250 ms while moving, every 4 s while still (the motion interrupt wakes it early). The gyro is parked and the MPU runs on its internal clock. | `motion.cpp` |
| Raise to wake | The screen lights only when the watch turns into the position you read it in and settles there. That position is learned from your button presses, so it works on either wrist. Walking and typing no longer light the screen. | `motion.cpp` |
| Screen | 5 s bright, 2 s dim, then AOD or off. The default brightness is 70 % on both the watch and the app. Faces without seconds (Minimal, Bold) and all other pages redraw once a minute, and AOD redraws on the minute. | `display.cpp`, `screen.cpp` |
| Bluetooth | Once the link has been quiet for 25 s, the watch asks for 240–300 ms with latency 2, so the radio wakes about every 0.8 s. The phone speeds up only for bursts (BALANCED, never HIGH). Advertising slows to about 1 s once the phone has been gone 15 min. | `ble_notify.cpp`, `WatchBleManager.kt` |
| Deep sleep when not worn | After 30 min completely still, or 10 min still inside the DND window, the watch disconnects and deep-sleeps. Only the RTC and the MPU's motion detector keep running, about 0.5 mA in total. The bottom button or movement wakes it. A movement wake that nobody looks at goes back to sleep after 2 min. The phone holds up to 5 notifications and delivers them on reconnect. | `power.cpp` |

### Rough budget (estimates; measure yours)

| State | Before | After |
|---|---|---|
| Chip + Bluetooth, idle | ~15–20 mA, always | ~2.6–3.3 mA (2.3 mA floor + wakeups) |
| MPU6050 | ~0.5–3.9 mA + 70 µA leak | ~0.5 mA (accelerometer only) |
| Screen | bright most of the time while moving | lit only on raise, press or notification, 5 s |
| Not worn / night | same as worn | ~0.5 mA, deep sleep |

A typical day is about 16 h worn with Smart AOD and 8 h asleep on the
nightstand. The earlier **3–6 day** projection was unverified and must not be used as an
expected runtime. The owner currently reports roughly **18 hours**. Firmware
fixes require a repeatable discharge/current test before stating an improvement.

## Measuring

1. **Battery life.** Charge to 100 % and note the time it takes to reach 20 %.
   The watch reports its battery to the app.

   For a repeatable test, run `tools/battery_test/battery_test.py` on a PC
   with Bluetooth (`pip install bleak`; turn the phone's Bluetooth off so the
   PC can connect, and unplug the watch's USB).
   - The PC plays the phone and a wearer in a 3-hour cycle: 2 h worn
     (glances, notifications, page browsing, steps), then 1 h resting.
   - Every minute it asks the watch for its power stats (`PWR|`) and appends
     them to a CSV.
   - `analyze.py` turns the CSV into a battery-life estimate.
   - The wearer's actions go through the same code a real raise or press
     does, using the watch's `SIM|` test commands.
2. **Current.** Put a multimeter, set to mA, in series with the battery's red
   wire.
   - Read it in each state: screen bright, AOD, screen off, and deep sleep (lay
     the watch still for 30 min).
   - The radio draws short pulses, so a slow multimeter shows an average.
     That's what you want.
   - USB must be unplugged. While a computer is attached, the watch stays awake
     on purpose.
3. **Bench test commands.** Type these in the serial monitor (115200 baud):

   | Key | Does |
   |---|---|
   | `P` | Print the power stats line (also printed every 30 min) |
   | `z` | Light-sleep test: sleep for 60 s even with USB attached. The serial port drops meanwhile and may need a replug. Send a notification from the phone during it. |
   | `Z` | Deep sleep now. The bottom button, movement or RESET wakes it. |
   | `i` | I2C check: a real transfer to the display and the MPU, the devices that answer, and the SDA/SCL levels |
   | `m` | Motion sensor: INT pin level and interrupt count, still/moving, gravity vector, FIFO fill, steps |
   | `b` | Battery: the raw D1 voltage, what it works out to, and whether it looks like a LiPo |
   | `r` / `x` / `y` | Motion recorder: start (up to 6.7 min of raw accelerometer data in RAM), stop, dump as CSV. See "Tuning steps and raise to wake" below |
   | `s` `d` `l` `h` `u` | Top press, bottom press, top hold, bottom hold, both held |

   The stats line looks like this:
   ```
   [Power] up 5400s | screen bright 210s dim 80s aod 4900s off 210s | loop wakes 21000 | battery 3954 mV | light sleep on | deep sleeps 2
   ```
   At boot, check for `[Power] PM on, light sleep ON`. This confirms configuration,
   not measured sleep residency. The added render counter and motor/USB/OTA lock
   flags help identify software activity; they are not current measurements. The stock-core build
   prints `Stock core: no light sleep` instead.

## Living with light sleep

- **USB.** The C3's USB port only works while the chip is awake. The watch
  stays awake in these cases:
  - For 15 s after every boot.
  - While a computer is attached.
  - For 10 s after a possible plug-in: a sudden voltage jump between
    adjacent readings at a stable OLED load. Checks run every 2 s, and
    discovery windows are rate limited to once per 2 min. Voltage recovery
    after dimming is not proof of a charger and does not renew the USB lock.
    The updated firmware enumerated again after a live unplug/replug check.
    Full-battery and different-charger conditions still need testing; hold both
    buttons or press RESET if a computer does not enumerate the watch.
  - For 10 min after you **hold both buttons for 2 s** ("USB mode"). If the
    computer still doesn't see the watch, press RESET on the XIAO.
- **Waking from deep sleep.** Only the **bottom** button and movement can wake
  the watch. The top button is on GPIO10, and only GPIO0–5 can wake the C3 from
  deep sleep.
- **Time.** The system time keeps running through light and deep sleep on the
  RTC timer. It may drift a few seconds, and the phone corrects it on every
  connect and every 6 h.
- **Raise to wake.** Raise to wake learns from button presses, so press a
  button a few times in the first days while looking at the watch the way you
  normally would. After a raise wake, lowering the wrist puts the screen back
  to sleep after half a second; a button press keeps it on.

## Tuning steps and raise to wake

The step counter and raise to wake live in `motion_algo.cpp`, which builds
both for the watch and for the PC. The watch records raw sessions; the PC
replays them through the same code and searches for the best settings.

1. Plug the watch in, open the serial monitor and send `r`.
2. Unplug it and do **one** session, counting as you go:
   - walk exactly 100 steps at your normal pace,
   - or about 15 deliberate raise-to-look movements with ordinary arm
     movement in between,
   - or about 5 minutes of desk work and typing (expect 0 steps, 0 raises).
3. Plug it back in (no reboot needed), send `y` and save everything from
   `# motion recording` to `# end` as a `.csv`. Repeat for each session.
4. Build the replay tool (`make -C firmware/test motion_replay`) and run:
   ```
   python tools/motion_tune.py firmware/test/motion_replay \
       walk.csv:steps=100,raises=0 raise.csv:raises=15 desk.csv:steps=0,raises=0
   ```
   It prints how the current settings do, the best ones found and the
   `config.h` lines to paste. `motion_replay -v rec.csv` lists every wake and
   wrist-down with its time; `--selftest` checks the code on synthetic data.

## Hardware upgrades

Biggest payoff first. None of these is needed for the gains above.

1. **A Bluetooth chip made for wearables.**
   - The XIAO nRF52840 Sense has the same size and pinout and a built-in
     LSM6DS3TR-C motion sensor with a hardware step counter and tilt
     detection.
   - nRF52 watches idle connected in the tens of µA (Bangle.js 2: 0.15–0.3 mA
     *including* its always-on screen). That means weeks instead of days.
   - The catch is porting: the BLE layer (NimBLE to Bluefruit, or NimBLE's
     nRF52 port), the motion driver, NVS storage and the PWM motor driver.
2. **A 32 kHz crystal for the C3.**
   - This drops the connected sleep floor from ~2.3 mA to ~0.14 mA with the
     same firmware. Only the sdkconfig changes:
     `CONFIG_RTC_CLK_SRC_EXT_CRYS`, `CONFIG_BT_CTRL_LPCLK_SEL_EXT_32K_XTAL`.
   - The crystal goes on GPIO0/GPIO1, which the XIAO ESP32C3 doesn't break
     out, so it needs a C3 board that does.
3. **A low-power accelerometer with a step counter and wrist tilt in
   hardware.** For example a Bosch BMA4xx/BMA400 or an ST LSM6DSO. That's
   about 4–30 µA instead of ~500 µA, and the raise gesture is done by the
   sensor itself.
4. **A MOSFET to cut OLED power.** Only worth it if your module draws a lot
   with the panel "off". Measure that state first.
5. **Battery divider.** Swap 68 k + 68 k (31 µA) for 1 M + 1 M with a 100 nF
   capacitor across the bottom resistor (about 2 µA). This is small.
