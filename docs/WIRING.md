# Wiring Reference

## I2C Bus (shared — both devices on same bus)

| Signal | XIAO ESP32C3 Pin | GPIO |
|---|---|---|
| SDA | D4 | GPIO6 |
| SCL | D5 | GPIO7 |
| GND | GND | — |
| VCC | 3.3V | — |

The **GoldenMorning OLED (0x3C)** and the **MPU6050 (0x68)** share this I2C bus. The boot log lists every address that answers (`[I2C] Devices: …`), and the serial command `i` rescans.

A **DS3231 RTC** is optional and also uses 0x68. If you add one, set `USE_DS3231` to 1 in `config.h` and tie the MPU's AD0 to 3.3 V to move it to 0x69. The firmware looks for the MPU at both addresses.

> **Pull-ups:** the bus's 4.7 kΩ pull-up resistors live on the GY-521 (MPU6050) board. With the MPU board unplugged, the bus relies on the C3's weak internal pull-ups. The firmware's 100 kHz boot scan still works, but 400 kHz frame pushes fail now and then. If you ever run without the GY-521, add 4.7 kΩ from SDA and from SCL to 3.3 V. The serial command `i` tries a real transfer to each chip.
>
> **Boot diagnostic:** if nothing answers, the firmware prints `[I2C] Line levels: SDA=… SCL=…`. Both 0 means a module on the bus has lost power: an unpowered chip clamps the lines low through its protection diodes. A loose VCC or GND wire on the display does exactly this.

## Buttons

| Button | XIAO ESP32C3 Pin | GPIO | Notes |
|---|---|---|---|
| Top | D10 | GPIO10 | Other terminal to GND; INPUT_PULLUP, press = LOW |
| Bottom | D0 | GPIO2 | Other terminal to GND; INPUT_PULLUP, press = LOW. The only button that can wake the watch from deep sleep |

To swap them, swap `PIN_BUTTON` (top) and `PIN_BUTTON2` (bottom) in `config.h`. `PIN_WAKE_BUTTON` must stay the one on D0.

**Why GPIO2 (D0)?** Although it's a strapping pin, it's safe to use as a button because the `INPUT_PULLUP` ensures it stays HIGH during boot, which is the required state for normal operation.

> ⚠️ **Strapping-pin caution:** GPIO2 selects the boot mode at reset. If you **hold the bottom button while reconnecting/powering the battery**, the ESP32-C3 can boot into the wrong mode (download/UART boot) instead of running the firmware. Release the button before applying power, or reset once after reconnecting.

> ⚠️ GPIO9 is the onboard BOOT button — don't connect an external button to it.

## Vibration Motor Driver Circuit

> **Not fitted at the moment** (taken out for space). `MOTOR_ENABLED 0` in
> `config.h` turns every vibration into a silent no-op and leaves GPIO20
> alone. Rebuild with `MOTOR_ENABLED 1` after fitting the circuit below.

```
ESP32C3 GPIO20 (D7)
    │
   [1kΩ]
    │
   [2N2222A Base]
    │
   [2N2222A Collector] ──── [Motor +] ──── VCC (3.3V or LiPo+)
    │                               ┌──── [1N4007 Cathode]
   [2N2222A Emitter] ──── GND       └──── [1N4007 Anode] ──── [Motor -] ──── [2N2222A Collector]
```

Simplified:
- **1kΩ resistor**: Base current limiter between GPIO20 and 2N2222A base
- **1N4007 diode**: Flyback protection across motor terminals (Anode → Collector side, Cathode → VCC side)
- **Motor**: Between Collector and VCC

When GPIO20 goes HIGH → transistor saturates → motor runs.
When GPIO20 goes LOW → transistor cuts off → diode clamps the inductive spike.

Optional: 10 kΩ from D7 to GND keeps the transistor off for the instant
after reset, before the firmware drives the pin low (the pin can come up with
a weak pull-up).

## GPIO Summary

| GPIO | D-pin | Used for | Safe? |
|---|---|---|---|
| GPIO6 | D4 | I2C SDA | ✅ |
| GPIO7 | D5 | I2C SCL | ✅ |
| GPIO5 | D3 | MPU6050 INT | ✅ |
| GPIO20 | D7 | Motor driver (not fitted now; UART0 RX by default, unused since Serial is USB) | ✅ |
| GPIO10 | D10 | Top button | ✅ (can't wake from deep sleep) |
| GPIO4 | D2 | Free: one of the six deep-sleep wake pins (GPIO0–5) | ✅ |
| GPIO3 | D1 | Battery ADC | ✅ |
| GPIO2 | D0 | Bottom button | ✅ (PULLED HIGH) |
| GPIO8 | D8 | **Avoid** — strapping | ❌ |
| GPIO9 | D9 | **Avoid** — BOOT button | ❌ |

## MPU6050 Accelerometer / Gyroscope

To enable gesture-based wake (e.g. wrist raise), the MPU6050 is connected to the shared I2C bus.

| Signal | XIAO ESP32C3 Pin | GPIO | Notes |
|---|---|---|---|
| SDA | D4 | GPIO6 | Shared with OLED and RTC |
| SCL | D5 | GPIO7 | Shared with OLED and RTC |
| VCC | 3.3V | — | |
| GND | GND | — | |
| INT | D3 | GPIO5 | Wakes the ESP32-C3 from light and deep sleep (configured active-high, latched) |
| AD0 | not connected | — | The GY-521 pulls AD0 low: address `0x68`. Tie it to 3.3V (`0x69`) only if you add a DS3231, which also uses `0x68` |

## Battery Monitoring

The ESP32-C3 monitors the LiPo battery voltage using an internal ADC.

| Signal | XIAO ESP32C3 Pin | GPIO | Notes |
|---|---|---|---|
| V_BATT Divider | D1 | GPIO3 | Safe ADC1 channel (Channel 3) |

## Power

- **LiPo**: WLY52535 450mAh connected to the XIAO's onboard LiPo connector
- **DS3231** (optional): Powered from main LiPo (no coin cell). It loses time if the battery dies completely; the phone sets it again on the next connect.
- **Button/strapping pins**: see the warning above — don't hold the button while reconnecting the battery.

## Sleep and wake pins

See [POWER.md](POWER.md) for the whole power design.

| Pin | Light sleep | Deep sleep (watch not worn) |
|---|---|---|
| D0 / GPIO2 bottom button | wakes (LOW) | wakes (LOW) |
| D10 / GPIO10 top button | wakes (LOW) | **can't wake**: only GPIO0–5 can on the C3 |
| D3 / GPIO5 MPU INT | wakes (HIGH, latched until read) | wakes (HIGH) |
| D7 / GPIO20 motor | pulled down while asleep | held LOW |

During sleep the C3 isolates every other pin (left floating). That's fine for
the I2C lines, which the modules pull up.
