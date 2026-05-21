#pragma once
#include <Arduino.h>
#include "secrets.h"   // defines WIFI_SSID, WIFI_PASSWORD, AP_PASSWORD — not committed

// ── WiFi ──────────────────────────────────────────────────────────────────────
// WIFI_SSID / WIFI_PASSWORD / AP_PASSWORD are in secrets.h (gitignored).
constexpr char MDNS_HOST[] = "maintenance";     // → http://maintenance.local/
constexpr char AP_SSID[]   = "MaintenanceNode"; // WPA2 — password set in secrets.h
constexpr uint32_t WIFI_STA_TIMEOUT_MS = 15000;

// ── Pins ──────────────────────────────────────────────────────────────────────
// GPIO4  — DHT11 data   : bidirectional single-wire, no boot/flash conflicts ✓
// GPIO14 — SW-420 DO    : interrupt-capable, not a strapping pin             ✓
// GPIO34 — KY-038 AO    : ADC1_CH6, input-only, immune to WiFi interference  ✓
//   (ADC2 pins share the RF radio — GPIO34+ avoids that entirely)
constexpr uint8_t PIN_DHT       = 4;
constexpr uint8_t PIN_VIBRATION = 14;
constexpr uint8_t PIN_SOUND_A   = 34;
constexpr uint8_t DHT_TYPE      = 11;   // 11 = DHT11, 22 = DHT22

// ── Timing ────────────────────────────────────────────────────────────────────
constexpr uint32_t READ_INTERVAL_MS  = 2000;   // DHT library enforces 2 s min internally
constexpr uint32_t WIFI_RETRY_MS     = 30000;
constexpr uint32_t VIB_ISR_DELAY_MS  = 500;    // wait after boot before enabling ISR

// ── Sensor sampling ───────────────────────────────────────────────────────────
constexpr uint8_t  HISTORY_SIZE     = 60;
constexpr uint8_t  ADC_SAMPLES      = 16;   // increased from 8 — better noise floor
constexpr uint8_t  DHT_AVG_SIZE     = 5;    // moving average depth for temp + humidity
constexpr uint8_t  VIB_BUF_SIZE          = 32;
constexpr uint32_t VIB_DEBOUNCE_MS       = 200;   // SW-420 spring bounce window — research: 200-500ms
// VIB_RATE_MAX_PLAUSIBLE must be <= VIB_BUF_SIZE: computeVibRate() scans only
// VIB_BUF_SIZE slots, so it can never return more than VIB_BUF_SIZE regardless
// of how many real events fired.  A full buffer in the last 60 s is the only
// detectable signal that the sensor may be stuck HIGH.
constexpr int      VIB_RATE_MAX_PLAUSIBLE = VIB_BUF_SIZE;

// ── Sound sensor calibration ──────────────────────────────────────────────────
constexpr int     SOUND_MV_MAX          = 3300;  // KY-038 full-scale mV (3.3V rail)
constexpr int     SOUND_DISCONNECT_MV   = 100;   // below this → floating/disconnected GPIO
constexpr uint8_t SOUND_STUCK_THRESHOLD = 5;     // consecutive low-mV readings → error

// ── DHT11 fault detection ─────────────────────────────────────────────────────
constexpr uint8_t DHT_FAIL_THRESHOLD = 5;        // consecutive NaN reads → sensor error
constexpr uint8_t DHT_OK_THRESHOLD   = 3;        // consecutive valid reads needed to clear error

// ── FreeRTOS task config (ESP32-WROOM-32 dual-core) ──────────────────────────
// Core 0 (PRO_CPU): WiFi/BT stack + sensor task
// Core 1 (APP_CPU): Arduino loop() + HTTP server
// Sensor task runs on Core 0 at priority 1 — below WiFi stack (prio 22+),
// so WiFi always preempts it. Between WiFi bursts the sensor task gets clean
// uninterrupted time slices for DHT11's microsecond-precision protocol.
constexpr uint8_t  SENSOR_TASK_CORE     = 0;
constexpr uint8_t  SENSOR_TASK_PRIORITY = 1;
constexpr uint32_t SENSOR_TASK_STACK    = 4096;

// ── Scoring weights  (must sum to 1.0) ────────────────────────────────────────
constexpr float W_TEMP  = 0.35f;
constexpr float W_VIB   = 0.30f;
constexpr float W_SOUND = 0.20f;
constexpr float W_HUMID = 0.15f;

// ── Health-score band cut-offs ────────────────────────────────────────────────
constexpr float HEALTH_MONITOR  = 30.0f;
constexpr float HEALTH_WARNING  = 55.0f;
constexpr float HEALTH_CRITICAL = 75.0f;

// ── Status ────────────────────────────────────────────────────────────────────
enum class Status : uint8_t { OK = 0, MONITOR = 1, WARNING = 2, CRITICAL = 3 };

// ── Threshold configuration (NVS-persisted) ───────────────────────────────────
// soundWarn / soundCrit are now 0–100 noise-% (not raw ADC).
// NVS keys changed ("sWn"/"sCn") so old ADC-scale values are not loaded.
struct Thresholds {
  float tempWarn   = 35.0f,  tempCrit   = 45.0f;   // °C
  float humidWarn  = 70.0f,  humidCrit  = 85.0f;   // %RH
  int   vibWarn    = 10,     vibCrit    = 25;       // events / min
  int   soundWarn  = 40,     soundCrit  = 70;       // noise level 0–100 %
  float tempOffset  = 0.0f;   // user calibration offset added to raw DHT temp
  float humidOffset = 0.0f;   // user calibration offset added to raw DHT humidity
  bool  soundInverted = false; // KY-038 analog output rises with sound level (non-inverted)
};

// ── Sensor snapshot ───────────────────────────────────────────────────────────
struct Reading {
  float    temp     = NAN;
  float    humid    = NAN;
  int      soundPct = 0;    // noise level 0–100 % (inverted + normalized)
  int      vibRate  = 0;    // events / min (sliding window)
  float    health   = 0.0f;
  Status   status   = Status::OK;
  uint32_t uptime   = 0;
};
