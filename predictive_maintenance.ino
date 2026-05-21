/*
 * Predictive Maintenance Node
 * Board  : ESP32 (38-pin, USB-C)
 * Sensors: SW-420 vibration | DHT11 temp+humidity | KY-038 sound
 *
 * Required libraries (Arduino Library Manager):
 *   "DHT sensor library"  by Adafruit  (+ Adafruit Unified Sensor)
 *   "ArduinoJson"         by Benoit Blanchon  v7.x
 *
 * Wiring:
 *   DHT11  (HW-481)  VCC→3.3V  GND→GND  S→GPIO4
 *   SW-420           VCC→3.3V  GND→GND  DO→GPIO14
 *   KY-038           VCC→3.3V  GND→GND  AO→GPIO34
 */

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <DHT.h>
#include <ArduinoJson.h>

#include "config.h"
#include "dashboard_html.h"

// ── Globals ───────────────────────────────────────────────────────────────────
Thresholds  thresholds;
Reading     history[HISTORY_SIZE];
uint8_t     histHead  = 0;
uint8_t     histCount = 0;
Reading     latest    = {};

DHT         dht(PIN_DHT, DHT_TYPE);
WebServer   server(80);
Preferences prefs;

// Mutex protecting: latest, history, histHead, histCount, sensorStatus,
// and the DHT moving-average buffers (dhtTempBuf/dhtHumidBuf/dhtAvgHead/dhtAvgCount).
// Sensor task (Core 0) writes; HTTP handlers (Core 1) read.
// All shared state is updated in a single acquisition per sensor cycle.
SemaphoreHandle_t dataMutex = nullptr;

// ── Sensor error tracking (runtime state, not persisted) ─────────────────────
struct SensorStatus {
  // DHT11
  uint8_t  dhtConsecFail = 0;    // resets to 0 on any valid read
  uint8_t  dhtConsecOk   = 0;    // consecutive valid reads — must reach DHT_OK_THRESHOLD to clear error
  uint32_t dhtLastOkMs   = 0;    // millis() of last valid read
  bool     dhtError      = false; // true after DHT_FAIL_THRESHOLD consecutive NaN

  // KY-038
  uint8_t  soundStuckCnt = 0;    // consecutive readings below SOUND_DISCONNECT_MV
  bool     soundError    = false; // true after SOUND_STUCK_THRESHOLD stuck reads
  int      soundLastMv   = 0;    // last raw millivolt reading (for diagnostics)

  // SW-420
  bool     vibError      = false; // true if rate exceeds physically plausible maximum
} sensorStatus;

// ── Vibration sliding window ──────────────────────────────────────────────────
portMUX_TYPE      vibMux     = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t vibBuf[VIB_BUF_SIZE] = {};
volatile uint8_t  vibBufHead = 0;
volatile uint32_t vibLastMs  = 0;

void IRAM_ATTR onVibration() {
  uint32_t now = millis();
  portENTER_CRITICAL_ISR(&vibMux);
  if (now - vibLastMs >= VIB_DEBOUNCE_MS) {
    vibBuf[vibBufHead % VIB_BUF_SIZE] = now;
    vibBufHead++;
    vibLastMs = now;
  }
  portEXIT_CRITICAL_ISR(&vibMux);
}

int computeVibRate() {
  uint32_t now = millis();
  int count = 0;
  portENTER_CRITICAL(&vibMux);
  for (uint8_t i = 0; i < VIB_BUF_SIZE; i++) {
    if (vibBuf[i] && (now - vibBuf[i]) <= 60000UL) count++;
  }
  portEXIT_CRITICAL(&vibMux);
  return count;
}

void clearVibBuffer() {
  portENTER_CRITICAL(&vibMux);
  memset((void*)vibBuf, 0, sizeof(vibBuf));
  vibBufHead = 0;
  vibLastMs  = 0;
  portEXIT_CRITICAL(&vibMux);
}

// ── DHT11 moving average ──────────────────────────────────────────────────────
// Smooths out DHT11's ±1°C quantization steps over the last DHT_AVG_SIZE reads.
// Only valid readings are pushed; NaN is silently skipped.
static float dhtTempBuf[DHT_AVG_SIZE]  = {};
static float dhtHumidBuf[DHT_AVG_SIZE] = {};
static uint8_t dhtAvgHead = 0, dhtAvgCount = 0;

static void pushDHTSample(float temp, float humid) {
  dhtTempBuf[dhtAvgHead]  = temp;
  dhtHumidBuf[dhtAvgHead] = humid;
  dhtAvgHead = (dhtAvgHead + 1) % DHT_AVG_SIZE;
  if (dhtAvgCount < DHT_AVG_SIZE) dhtAvgCount++;
}

static float dhtMeanTemp() {
  if (!dhtAvgCount) return NAN;
  float s = 0;
  for (uint8_t i = 0; i < dhtAvgCount; i++) s += dhtTempBuf[i];
  return s / dhtAvgCount;
}

static float dhtMeanHumid() {
  if (!dhtAvgCount) return NAN;
  float s = 0;
  for (uint8_t i = 0; i < dhtAvgCount; i++) s += dhtHumidBuf[i];
  return s / dhtAvgCount;
}

// ── KY-038 sound read ─────────────────────────────────────────────────────────
// readSoundMv(): pure ADC read — no side effects on shared state.
// mvToNoisePct(): converts calibrated mV to 0–100 noise %.
// Error tracking (soundStuckCnt, soundError) is updated in sensorTask under
// dataMutex so reads from handleApiData are always consistent.
static int readSoundMv() {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < ADC_SAMPLES; i++) sum += analogReadMilliVolts(PIN_SOUND_A);
  return (int)(sum / ADC_SAMPLES);
}

static int mvToNoisePct(int mv) {
  int adjusted = thresholds.soundInverted ? (SOUND_MV_MAX - mv) : mv;
  return constrain(adjusted * 100 / SOUND_MV_MAX, 0, 100);
}

// ── DHT11 read — no blocking delay ───────────────────────────────────────────
// The Adafruit DHT library has a 2 s internal minimum between reads.
// Calling faster than that returns cached NaN from the cold-boot attempt.
// READ_INTERVAL_MS=2000 matches this exactly; no retry needed here.
static bool readDHT(float& temp, float& humid) {
  temp  = dht.readTemperature();
  humid = dht.readHumidity();
  return !isnan(temp) && !isnan(humid);
}

// ── Predictive maintenance scoring ───────────────────────────────────────────
static inline float scoreComponent(float val, float warnLevel, float critLevel) {
  if (val <= warnLevel) return 0.0f;
  if (val >= critLevel) return 100.0f;
  return (val - warnLevel) / (critLevel - warnLevel) * 100.0f;
}

static Status healthToStatus(float h) {
  if (h < HEALTH_MONITOR)  return Status::OK;
  if (h < HEALTH_WARNING)  return Status::MONITOR;
  if (h < HEALTH_CRITICAL) return Status::WARNING;
  return                          Status::CRITICAL;
}

static Reading buildReading(float temp, float humid, int noisePct, int vibRate) {
  Reading r;
  r.temp     = temp;
  r.humid    = humid;
  r.soundPct = noisePct;
  r.vibRate  = vibRate;
  r.uptime   = millis() / 1000;

  // NaN guard: DHT11 NaN on cold boot must not poison the health score.
  // Treat missing sensor data as 0 contribution, not critical.
  float ts = isnan(temp)  ? 0.0f : scoreComponent(temp,  thresholds.tempWarn,  thresholds.tempCrit);
  float hs = isnan(humid) ? 0.0f : scoreComponent(humid, thresholds.humidWarn, thresholds.humidCrit);
  float ss = scoreComponent((float)noisePct, thresholds.soundWarn, thresholds.soundCrit);
  float vs = scoreComponent((float)vibRate,  thresholds.vibWarn,   thresholds.vibCrit);

  r.health = ts * W_TEMP + vs * W_VIB + ss * W_SOUND + hs * W_HUMID;
  r.status = healthToStatus(r.health);
  return r;
}

// ── NVS helpers ───────────────────────────────────────────────────────────────
void loadThresholds() {
  prefs.begin("maint", true);
  thresholds.tempWarn      = prefs.getFloat("tW",   thresholds.tempWarn);
  thresholds.tempCrit      = prefs.getFloat("tC",   thresholds.tempCrit);
  thresholds.humidWarn     = prefs.getFloat("hW",   thresholds.humidWarn);
  thresholds.humidCrit     = prefs.getFloat("hC",   thresholds.humidCrit);
  thresholds.vibWarn       = prefs.getInt  ("vW",   thresholds.vibWarn);
  thresholds.vibCrit       = prefs.getInt  ("vC",   thresholds.vibCrit);
  thresholds.soundWarn     = prefs.getInt  ("sWn",  thresholds.soundWarn);  // "sWn" = noise %
  thresholds.soundCrit     = prefs.getInt  ("sCn",  thresholds.soundCrit);
  thresholds.tempOffset    = prefs.getFloat("tOff", thresholds.tempOffset);
  thresholds.humidOffset   = prefs.getFloat("hOff", thresholds.humidOffset);
  thresholds.soundInverted = prefs.getBool ("sInv", thresholds.soundInverted);
  prefs.end();
}

void saveThresholds() {
  prefs.begin("maint", false);
  prefs.putFloat("tW",   thresholds.tempWarn);
  prefs.putFloat("tC",   thresholds.tempCrit);
  prefs.putFloat("hW",   thresholds.humidWarn);
  prefs.putFloat("hC",   thresholds.humidCrit);
  prefs.putInt  ("vW",   thresholds.vibWarn);
  prefs.putInt  ("vC",   thresholds.vibCrit);
  prefs.putInt  ("sWn",  thresholds.soundWarn);
  prefs.putInt  ("sCn",  thresholds.soundCrit);
  prefs.putFloat("tOff", thresholds.tempOffset);
  prefs.putFloat("hOff", thresholds.humidOffset);
  prefs.putBool ("sInv", thresholds.soundInverted);
  prefs.end();
}

// ── WiFi watchdog ─────────────────────────────────────────────────────────────
static uint32_t lastWifiCheckMs = 0;

void maintainWifi() {
  uint32_t now = millis();
  if (now - lastWifiCheckMs < WIFI_RETRY_MS) return;
  lastWifiCheckMs = now;
  wl_status_t st = WiFi.status();
  if (st != WL_CONNECTED) {
    Serial.println("[STA] disconnected — reconnecting");
    // Disconnect first: calling begin() while the driver still has an
    // in-flight attempt produces "sta is connecting, cannot set config".
    WiFi.disconnect(false);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
}

// ── JSON config helper ────────────────────────────────────────────────────────
static void addCfgObject(JsonDocument& doc) {
  JsonObject cfg       = doc["cfg"].to<JsonObject>();
  cfg["tempWarn"]      = thresholds.tempWarn;
  cfg["tempCrit"]      = thresholds.tempCrit;
  cfg["humidWarn"]     = thresholds.humidWarn;
  cfg["humidCrit"]     = thresholds.humidCrit;
  cfg["vibWarn"]       = thresholds.vibWarn;
  cfg["vibCrit"]       = thresholds.vibCrit;
  cfg["soundWarn"]     = thresholds.soundWarn;
  cfg["soundCrit"]     = thresholds.soundCrit;
  cfg["tempOffset"]    = thresholds.tempOffset;
  cfg["humidOffset"]   = thresholds.humidOffset;
  cfg["soundInverted"] = thresholds.soundInverted;
}

// ── HTTP handlers ─────────────────────────────────────────────────────────────
void handleRoot() {
  server.send_P(200, "text/html", DASHBOARD_HTML);
}

void handleApiData() {
  // Local document: ArduinoJson v7 releases heap when the function returns,
  // which is better for long-running systems than a persistent global.
  JsonDocument dataDoc;

  // Snapshot ALL shared mutable state under one mutex acquisition so the
  // serialised response is always internally consistent (fixes dual-core race
  // on sensorStatus which was previously read outside the mutex).
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  Reading      snap       = latest;
  uint8_t      snapHead   = histHead;
  uint8_t      snapCount  = histCount;
  Reading      snapHist[HISTORY_SIZE];
  memcpy(snapHist, history, sizeof(history));
  SensorStatus snapStatus = sensorStatus;
  xSemaphoreGive(dataMutex);

  dataDoc["temp"]     = isnan(snap.temp)   ? 0.0f : snap.temp;
  dataDoc["humid"]    = isnan(snap.humid)  ? 0.0f : snap.humid;
  dataDoc["dhtReady"] = !isnan(snap.temp);
  dataDoc["sound"]    = snap.soundPct;
  dataDoc["vibRate"]  = snap.vibRate;
  dataDoc["health"]   = snap.health;
  dataDoc["status"]   = (uint8_t)snap.status;
  dataDoc["uptime"]   = snap.uptime;
  dataDoc["ip"]       = WiFi.localIP().toString();
  dataDoc["apip"]     = WiFi.softAPIP().toString();
  dataDoc["rssi"]     = WiFi.RSSI();
  dataDoc["heap"]     = ESP.getFreeHeap();
  dataDoc["heapMin"]  = ESP.getMinFreeHeap();

  addCfgObject(dataDoc);

  JsonObject sensors     = dataDoc["sensors"].to<JsonObject>();
  sensors["dhtError"]    = snapStatus.dhtError;
  sensors["dhtFails"]    = snapStatus.dhtConsecFail;
  sensors["dhtLastOkS"]  = snapStatus.dhtLastOkMs / 1000;
  sensors["soundError"]  = snapStatus.soundError;
  sensors["soundMv"]     = snapStatus.soundLastMv;
  sensors["vibError"]    = snapStatus.vibError;

  JsonArray hist  = dataDoc["history"].to<JsonArray>();
  uint8_t   start = (snapHead - snapCount + HISTORY_SIZE) % HISTORY_SIZE;
  for (uint8_t i = 0; i < snapCount; i++) {
    const Reading& r = snapHist[(start + i) % HISTORY_SIZE];
    JsonObject     o = hist.add<JsonObject>();
    o["t"] = isnan(r.temp)  ? 0.0f : r.temp;
    o["h"] = isnan(r.humid) ? 0.0f : r.humid;
    o["s"] = r.soundPct;
    o["v"] = r.vibRate;
  }

  if (dataDoc.overflowed()) {
    Serial.println("[JSON] WARN: dataDoc overflowed — some data was truncated");
  }

  static char buf[4096];
  size_t written = serializeJson(dataDoc, buf, sizeof(buf));
  if (written >= sizeof(buf) - 1)
    Serial.println("[JSON] WARN: HTTP response buffer truncated");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", buf);
}

void handleApiConfigGet() {
  JsonDocument doc;
  addCfgObject(doc);
  static char buf[512];
  size_t written = serializeJson(doc["cfg"], buf, sizeof(buf));
  if (written >= sizeof(buf) - 1)
    Serial.println("[JSON] WARN: config buffer truncated");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", buf);
}

void handleApiConfigPost() {
  if (!server.hasArg("plain")) { server.send(400, "text/plain", "Missing body"); return; }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) { server.send(400, "text/plain", "Bad JSON"); return; }

  // Apply all changes to a temporary copy so we can validate atomically.
  // If validation fails, thresholds is left unchanged.
  Thresholds t = thresholds;
  if (!doc["tempWarn"].isNull())      t.tempWarn      = doc["tempWarn"].as<float>();
  if (!doc["tempCrit"].isNull())      t.tempCrit      = doc["tempCrit"].as<float>();
  if (!doc["humidWarn"].isNull())     t.humidWarn     = doc["humidWarn"].as<float>();
  if (!doc["humidCrit"].isNull())     t.humidCrit     = doc["humidCrit"].as<float>();
  if (!doc["vibWarn"].isNull())       t.vibWarn       = doc["vibWarn"].as<int>();
  if (!doc["vibCrit"].isNull())       t.vibCrit       = doc["vibCrit"].as<int>();
  if (!doc["soundWarn"].isNull())     t.soundWarn     = doc["soundWarn"].as<int>();
  if (!doc["soundCrit"].isNull())     t.soundCrit     = doc["soundCrit"].as<int>();
  if (!doc["tempOffset"].isNull())    t.tempOffset    = doc["tempOffset"].as<float>();
  if (!doc["humidOffset"].isNull())   t.humidOffset   = doc["humidOffset"].as<float>();
  if (!doc["soundInverted"].isNull()) t.soundInverted = doc["soundInverted"].as<bool>();

  // Reject inverted thresholds: scoreComponent() produces out-of-range scores
  // when warn >= crit, silently reporting healthy sensors as critical or vice versa.
  if (t.tempWarn  >= t.tempCrit  || t.humidWarn >= t.humidCrit ||
      t.vibWarn   >= t.vibCrit   || t.soundWarn  >= t.soundCrit) {
    server.send(400, "text/plain", "warn must be less than crit for each sensor");
    return;
  }

  thresholds = t;
  saveThresholds();
  // No CORS wildcard on mutating endpoints — same-origin dashboard requests
  // do not need it, and removing it blocks cross-site state changes.
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleApiConfig() {
  if      (server.method() == HTTP_GET)  handleApiConfigGet();
  else if (server.method() == HTTP_POST) handleApiConfigPost();
  else                                    server.send(405, "text/plain", "Method Not Allowed");
}

void handleApiReset() {
  clearVibBuffer();
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  histHead     = 0;  histCount   = 0;
  latest       = {};
  dhtAvgHead   = 0;  dhtAvgCount = 0;
  sensorStatus = SensorStatus{};
  xSemaphoreGive(dataMutex);
  server.send(200, "application/json", "{\"ok\":true}");
}

// ── Sensor task (Core 0) ──────────────────────────────────────────────────────
// Runs on Core 0 independently of the HTTP server on Core 1.
// DHT11 gets clean, uninterrupted time slices between WiFi bursts.
// Writes to shared state only while holding dataMutex.
void sensorTask(void* /*param*/) {
  // DHT11 requires 1-2 s after power before its internal MCU is ready.
  // Without this wait the first several reads always return NaN.
  vTaskDelay(pdMS_TO_TICKS(2000));

  TickType_t lastWake = xTaskGetTickCount();

  for (;;) {
    // ── Phase 1: read hardware (no shared state touched) ─────────────────────
    float temp, humid;
    bool  dhtOk   = readDHT(temp, humid);
    int   mv      = readSoundMv();
    int   noisePct = mvToNoisePct(mv);
    int   vibRate  = computeVibRate();

    // Flags for post-mutex logging (avoids slow UART inside critical section)
    bool logDhtErr = false, logSndErr = false, logVibErr = false;

    // ── Phase 2: update ALL shared state under a single mutex acquisition ────
    // This eliminates the dual-core races on sensorStatus and the DHT moving-
    // average buffers that existed when those were written outside the mutex.
    xSemaphoreTake(dataMutex, portMAX_DELAY);

    if (dhtOk) {
      sensorStatus.dhtConsecFail = 0;
      sensorStatus.dhtLastOkMs   = millis();
      // Require DHT_OK_THRESHOLD consecutive valid reads before clearing error.
      // A single lucky read after a wiring fault should not silence the alert.
      if (++sensorStatus.dhtConsecOk >= DHT_OK_THRESHOLD)
        sensorStatus.dhtError = false;
      pushDHTSample(temp + thresholds.tempOffset, humid + thresholds.humidOffset);
    } else {
      sensorStatus.dhtConsecOk = 0;
      if (sensorStatus.dhtConsecFail < 255) sensorStatus.dhtConsecFail++;
      if (sensorStatus.dhtConsecFail == DHT_FAIL_THRESHOLD) {
        sensorStatus.dhtError = true;
        logDhtErr = true;
        // Flush the moving-average buffer so buildReading() receives NaN and
        // the health score drops the temp/humidity contribution to zero.
        // Without this, stale cached values keep the score artificially healthy
        // long after the sensor has gone silent.
        dhtAvgHead = dhtAvgCount = 0;
      }
    }

    // Means computed here — inside the mutex — so they can't race with the
    // dhtAvgHead/dhtAvgCount reset in handleApiReset (also mutex-protected).
    // Fall back to NAN (not latest.temp) when buffer is empty: NAN lets the
    // NaN guard in buildReading() zero out the contribution correctly.
    float smoothTemp  = dhtAvgCount ? dhtMeanTemp()  : NAN;
    float smoothHumid = dhtAvgCount ? dhtMeanHumid() : NAN;

    sensorStatus.soundLastMv = mv;
    if (mv < SOUND_DISCONNECT_MV) {
      if (sensorStatus.soundStuckCnt < 255) sensorStatus.soundStuckCnt++;
      if (sensorStatus.soundStuckCnt == SOUND_STUCK_THRESHOLD) {
        sensorStatus.soundError = true;
        logSndErr = true;
      }
    } else {
      sensorStatus.soundStuckCnt = 0;
      sensorStatus.soundError    = false;
    }

    bool newVibErr        = (vibRate > VIB_RATE_MAX_PLAUSIBLE);
    logVibErr             = newVibErr && !sensorStatus.vibError;
    sensorStatus.vibError = newVibErr;

    Reading r = buildReading(smoothTemp, smoothHumid, noisePct, vibRate);
    latest            = r;
    history[histHead] = r;
    histHead          = (histHead + 1) % HISTORY_SIZE;
    if (histCount < HISTORY_SIZE) histCount++;

    xSemaphoreGive(dataMutex);

    // ── Phase 3: logging (outside mutex — UART is slow) ──────────────────────
    if (logDhtErr)
      Serial.printf("[DHT11] ERROR: %d consecutive NaN — check GPIO%d + 10k pull-up\n",
                    DHT_FAIL_THRESHOLD, PIN_DHT);
    if (logSndErr)
      Serial.printf("[KY-038] ERROR: %d consecutive readings at %d mV — "
                    "sensor likely disconnected from GPIO%d\n",
                    SOUND_STUCK_THRESHOLD, mv, PIN_SOUND_A);
    if (logVibErr)
      Serial.printf("[SW-420] ERROR: vibRate=%d/min > max %d — check GPIO%d\n",
                    vibRate, VIB_RATE_MAX_PLAUSIBLE, PIN_VIBRATION);

    Serial.printf("[%s|C%d] T:%.1f°C  H:%.1f%%  Noise:%3d%%  Vib:%2d/m"
                  "  Health:%.1f  Status:%d  Heap:%u\n",
                  dhtOk ? "OK " : "NaN", xPortGetCoreID(),
                  r.temp, r.humid, noisePct, vibRate,
                  r.health, (uint8_t)r.status, ESP.getFreeHeap());

    // Precise 2-second period regardless of how long reads took
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(READ_INTERVAL_MS));
  }
}

// ── Setup ─────────────────────────────────────────────────────────────────────
void setup() {
  // Max clock before WiFi starts — changing frequency after WiFi init is unsafe
  setCpuFrequencyMhz(240);

  Serial.begin(115200);
  Serial.printf("\n[BOOT] ESP32-WROOM-32  CPU:%u MHz  Flash:%u MB  Heap:%u B\n",
                getCpuFrequencyMhz(), ESP.getFlashChipSize() >> 20, ESP.getFreeHeap());

  loadThresholds();

  dht.begin();
  // Adafruit DHT library sets INPUT on some ESP32 core versions; force pull-up.
  // A physical 4.7k–10k resistor from GPIO4 to 3.3V is still recommended for
  // reliable operation — the internal ~47kΩ is marginal for longer wire runs.
  pinMode(PIN_DHT, INPUT_PULLUP);
  // ADC_ATTEN_DB_12 is the correct constant in ESP32 Arduino core 3.x.
  // Fall back to the deprecated ADC_11db for older core versions.
#if defined(ADC_ATTEN_DB_12)
  analogSetPinAttenuation(PIN_SOUND_A, ADC_ATTEN_DB_12);
#else
  analogSetPinAttenuation(PIN_SOUND_A, ADC_11db);
#endif

  // ISR delay: let SW-420 settle before counting vibration events
  pinMode(PIN_VIBRATION, INPUT_PULLUP);
  delay(VIB_ISR_DELAY_MS);
  // SW-420 LM393 output: HIGH when idle, LOW on vibration (active-low).
  // FALLING fires on initial contact; RISING would fire only on release,
  // missing brief shock events entirely.
  attachInterrupt(digitalPinToInterrupt(PIN_VIBRATION), onVibration, FALLING);

  // Mutex must exist before sensor task starts or any HTTP handler runs
  dataMutex = xSemaphoreCreateMutex();
  configASSERT(dataMutex);

  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);   // disable modem sleep → HTTP latency drops from ~200ms to ~10ms
  WiFi.softAP(AP_SSID, AP_PASSWORD);   // WPA2 — password set in secrets.h
  Serial.printf("[AP]  Hotspot  : %-20s (WPA2)\n", AP_SSID);
  Serial.printf("[AP]  Dashboard: http://%s/\n", WiFi.softAPIP().toString().c_str());

  // Connect to router
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("[STA] Connecting to \"%s\"", WIFI_SSID);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < WIFI_STA_TIMEOUT_MS) {
    delay(500); Serial.print('.');
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\n[STA] Connected → http://%s/  (or http://%s.local/)\n",
                  WiFi.localIP().toString().c_str(), MDNS_HOST);
    MDNS.begin(MDNS_HOST);
  } else {
    Serial.println("\n[STA] Router not found — AP still active");
  }

  server.on("/",           HTTP_GET,  handleRoot);
  server.on("/api/data",   HTTP_GET,  handleApiData);
  server.on("/api/config",            handleApiConfig);
  server.on("/api/reset",  HTTP_POST, handleApiReset);
  server.begin();

  // Launch sensor task on Core 0 — runs independently of HTTP server on Core 1
  xTaskCreatePinnedToCore(
    sensorTask, "sensors",
    SENSOR_TASK_STACK, nullptr,
    SENSOR_TASK_PRIORITY, nullptr,
    SENSOR_TASK_CORE
  );

  Serial.printf("[BOOT] Sensor task → Core %d  HTTP server → Core %d  Free heap: %u\n",
                SENSOR_TASK_CORE, xPortGetCoreID(), ESP.getFreeHeap());
}

// ── Loop (Core 1 — HTTP server only) ─────────────────────────────────────────
// Sensor reads are in sensorTask() on Core 0.
// This loop stays tight: handleClient() returns in microseconds when idle,
// giving the HTTP server maximum responsiveness.
void loop() {
  server.handleClient();
  maintainWifi();
}
