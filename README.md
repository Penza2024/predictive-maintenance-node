# ESP32 Predictive Maintenance Node

Real-time sensor node built on an ESP32 (38-pin, USB-C). Reads temperature, humidity, vibration and sound, computes a weighted health score, and serves a live web dashboard + JSON API over WiFi.

---

## Hardware required

| Part | Model | Notes |
|---|---|---|
| Microcontroller | ESP32-WROOM-32 (38-pin, USB-C) | Any 38-pin ESP32 DevKit works |
| Temp & humidity | DHT11 (HW-481 module) | 3-pin module with onboard decoupling |
| Vibration | SW-420 | LM393-based, 3-pin |
| Sound | KY-038 | LM393-based, 4-pin (analog only used) |
| Resistor | 10 kΩ (or 4.7 kΩ) | Pull-up for DHT11 data line — **required** |
| Breadboard + jumper wires | — | |

---

## Wiring

All sensors run on **3.3 V**. Do not use 5 V — GPIO34+ is 3.3 V max.

### Board pinout (USB-C on the right)

```
◄── far end                                        USB-C ──►
TOP: D23  D22  TX0  RX0  D21  D19  D18  D5  D17  D16 [D4] D2  D15  GND [3V3]
BOT: GND  D13  D12 [D14] D27  D26  D25  D33  D32  D35 [D34] VP   VN   EN
```

### DHT11 — GPIO 4 (top row, 5th pin from right)

```
DHT11 pin    →   ESP32 pin
─────────────────────────────
  + (VCC)    →   3V3   (top row, rightmost)
  - (GND)    →   GND   (top row, 2nd from right)
  S (DATA)   →   D4    (top row, 5th from right)

Pull-up resistor:  3V3 ──[ 10 kΩ ]──► D4
                   (bridge the two columns on your breadboard)
```

> **Without the pull-up resistor the DHT11 always returns NaN.**
> The firmware correctly shows `--` and a ⚠ banner on the dashboard until a valid reading arrives.

### SW-420 Vibration — GPIO 14 (bottom row, 4th from left)

```
SW-420 pin   →   ESP32 pin
─────────────────────────────
  VCC        →   3V3
  GND        →   GND
  DO         →   D14   (bottom row, 4th from left)
```

### KY-038 Sound — GPIO 34 (bottom row, 5th from right)

```
KY-038 pin   →   ESP32 pin
─────────────────────────────
  VCC        →   3V3
  GND        →   GND
  AO         →   D34   (bottom row, 5th from right)
  DO         →   not connected
```

---

## Software setup

### 1 — Install Arduino IDE

Download from [arduino.cc/en/software](https://www.arduino.cc/en/software) (v2.x recommended).

### 2 — Add the ESP32 board package

1. Open **File → Preferences**
2. Paste into *Additional boards manager URLs*:
   ```
   https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
   ```
3. Open **Tools → Board → Boards Manager**, search `esp32`, install **esp32 by Espressif Systems**

### 3 — Install libraries

Open **Tools → Manage Libraries** and install:

| Library | Author |
|---|---|
| DHT sensor library | Adafruit |
| Adafruit Unified Sensor | Adafruit |
| ArduinoJson | Benoit Blanchon (v7.x) |

### 4 — Create `secrets.h`

This file is **gitignored** — you must create it yourself. In the same folder as `predictive_maintenance.ino`, create a file named `secrets.h` with this content:

```cpp
#pragma once

constexpr char WIFI_SSID[]     = "your-wifi-network-name";
constexpr char WIFI_PASSWORD[] = "your-wifi-password";

// WPA2 password for the on-device hotspot (8–63 characters)
constexpr char AP_PASSWORD[]   = "maint1234";
```

Replace the values with your actual credentials. This file is never committed.

### 5 — Board settings in Arduino IDE

| Setting | Value |
|---|---|
| Board | ESP32 Dev Module |
| Upload Speed | 115200 |
| CPU Frequency | 240 MHz |
| Flash Frequency | 80 MHz |
| Flash Mode | DIO |
| Partition Scheme | Default 4MB with spiffs |
| Port | your ESP32 COM/tty port |

### 6 — Flash

Select the correct port under **Tools → Port**, then click **Upload**.

If upload fails with *chip stopped responding*, set Upload Speed to **115200** in the board settings.

---

## Accessing the dashboard

After flashing, the node boots in about 5 seconds. You can reach it three ways:

| Method | Address | When it works |
|---|---|---|
| Same WiFi network | `http://maintenance.local/` | After connecting to your router |
| Same WiFi network | `http://<IP shown in Serial Monitor>/` | After connecting to your router |
| Direct hotspot | `http://192.168.4.1/` | Always — connect to `MaintenanceNode` WiFi (password set in `secrets.h`) |

Open Serial Monitor at **115200 baud** to see the boot log and live sensor readings.

---

## Dashboard features

- **Health gauge** — weighted score 0–100 across all sensors
- **4 status levels** — HEALTHY / MONITOR / WARNING / CRITICAL with maintenance guidance
- **Live sensor cards** — temperature, humidity, noise %, vibration events/min
- **Trend charts** — 60-point history (last 2 minutes) for each sensor
- **Threshold editor** — adjust warn/critical levels and save to flash (no reflash needed)
- **Calibration offsets** — correct DHT11 systematic error
- **Sensor error banners** — red border + message when a sensor is disconnected or stuck

---

## JSON API

External dashboards (Node-RED, Grafana, Home Assistant, etc.) can poll:

### `GET /api/data`

Returns all live readings, history, health score and sensor status.

```json
{
  "temp": 26.5,
  "humid": 61.0,
  "sound": 4,
  "vibRate": 0,
  "health": 0.0,
  "status": 0,
  "dhtReady": true,
  "uptime": 3601,
  "ip": "192.168.1.42",
  "apip": "192.168.4.1",
  "rssi": -58,
  "heap": 213000,
  "cfg": {
    "tempWarn": 35.0, "tempCrit": 45.0,
    "humidWarn": 70.0, "humidCrit": 85.0,
    "vibWarn": 10, "vibCrit": 25,
    "soundWarn": 40, "soundCrit": 70,
    "tempOffset": 0.0, "humidOffset": 0.0,
    "soundInverted": false
  },
  "sensors": {
    "dhtError": false, "dhtFails": 0,
    "soundError": false, "soundMv": 165,
    "vibError": false
  },
  "history": [
    { "t": 26.1, "h": 60.0, "s": 4, "v": 0 }
  ]
}
```

`status` values: `0` = OK, `1` = MONITOR, `2` = WARNING, `3` = CRITICAL

### `GET /api/config`

Returns current threshold configuration only.

### `POST /api/config`

Update thresholds and calibration. Body is JSON — include only the fields you want to change:

```bash
curl -X POST http://192.168.4.1/api/config \
  -H "Content-Type: application/json" \
  -d '{"tempWarn": 30, "tempCrit": 40, "soundInverted": false}'
```

Changes are saved to flash (survive power cycle).

### `POST /api/reset`

Clears the reading history buffer and resets sensor error counters.

```bash
curl -X POST http://192.168.4.1/api/reset
```

---

## Health score

The weighted score (0–100) is calculated from four components:

| Sensor | Weight | Warn default | Critical default |
|---|---|---|---|
| Temperature | 35 % | 35 °C | 45 °C |
| Vibration | 30 % | 10 ev/min | 25 ev/min |
| Sound | 20 % | 40 % | 70 % |
| Humidity | 15 % | 70 %RH | 85 %RH |

Each component scores 0 at or below warn, 100 at or above critical, and interpolates linearly between. A failed sensor contributes 0 (does not inflate the score).

Weights and thresholds are all adjustable in `config.h` or via the dashboard without reflashing.

---

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| DHT11 shows `--` / "Warming up" | Missing pull-up resistor | Add 10 kΩ from D4 to 3V3 |
| DHT11 red error banner | 5+ consecutive NaN reads | Check resistor and GPIO4 wiring |
| Noise stuck at 95 % | `soundInverted` set incorrectly | Uncheck *KY-038 inverted* in dashboard config |
| Noise stuck at 0 % | KY-038 not connected | Check AO → D34 and VCC → 3V3 |
| Vibration never counts | SW-420 active-HIGH module | Check potentiometer; try adjusting sensitivity |
| Upload fails at high speed | USB-C cable or driver issue | Set Upload Speed to 115200 in board settings |
| `maintenance.local` not found | mDNS not supported on Android | Use the IP address or connect to the hotspot |
| WiFi not connecting | Wrong credentials in `secrets.h` | Check SSID/password; hotspot still works |

---

## Project structure

```
predictive_maintenance/
├── predictive_maintenance.ino   # Main firmware — setup, loop, HTTP handlers, sensor task
├── config.h                     # Pins, constants, thresholds, data structs
├── dashboard_html.h             # Full web UI stored in flash (PROGMEM)
├── secrets.h                    # ← YOU CREATE THIS — WiFi credentials (gitignored)
└── .gitignore                   # Excludes secrets.h and build artifacts
```

---

## License

MIT
