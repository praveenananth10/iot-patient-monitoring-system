// Architecture: ESP32 (Wokwi, FreeRTOS) <-> Dual Direct ThingsBoard Cloud MQTT
//   - medicalClient  -> Device: Medical_Staff (Vitals, RPC Controls, Dosage, Bed, Sampling, Health)
//   - facilityClient -> Device: Facility_Management (Room Temp, Humidity, O2, AQI, Facility Alerts)

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <DHT.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32Servo.h>
#include <esp_task_wdt.h>
#include <esp_idf_version.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

// ==================================================
// WIFI AND DUAL THINGSBOARD CLOUD MQTT
// ==================================================

const char* WIFI_SSID     = "Wokwi-GUEST";
const char* WIFI_PASSWORD = "";

// "eu.thingsboard.cloud" (EU) or "thingsboard.cloud" (US)
const char* TB_SERVER = "eu.thingsboard.cloud";
const int   TB_PORT   = 1883;

// IMPORTANT: Replace both placeholders with your real Device Access Tokens
const char* TB_MEDICAL_TOKEN  = "YOUR_MEDICAL_STAFF_ACCESS_TOKEN";
const char* TB_FACILITY_TOKEN = "YOUR_FACILITY_MANAGEMENT_ACCESS_TOKEN";

// Standard ThingsBoard MQTT topics
const char* TB_TELEMETRY_TOPIC   = "v1/devices/me/telemetry";
const char* TB_RPC_REQUEST_TOPIC = "v1/devices/me/rpc/request/+";
const char* TB_RPC_RESP_PREFIX   = "v1/devices/me/rpc/response/";

// Separate TCP + MQTT clients for each ThingsBoard device
WiFiClient   medicalEspClient;
PubSubClient medicalClient(medicalEspClient);

WiFiClient   facilityEspClient;
PubSubClient facilityClient(facilityEspClient);

// ==================================================
// PIN CONFIGURATION
// ==================================================

#define DHT_PIN 4
#define DHT_TYPE DHT22

#define DS18B20_PIN 16
#define RED_LED_PIN 26
#define BED_SERVO_PIN 18

#define HR_PIN 34
#define SPO2_PIN 35
#define BP_PIN 32
#define ECG_PIN 33

#define BUZZER_PIN 25
#define PIR_PIN 27

#define OLED_SDA 21
#define OLED_SCL 22

// ==================================================
// OLED CONFIGURATION
// ==================================================

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDRESS 0x3C

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
bool oledReady = false;

// ==================================================
// TASK 3 - MEDICATION DOSAGE CONTROL
// ==================================================

const float MAX_DOSAGE = 100.0;
const float WARNING_DOSAGE = 60.0;
const float CRITICAL_DOSAGE = 80.0;
const float DOSAGE_RAMP_PER_SECOND = 2.0;

float requestedDosage = 0.0;
float appliedDosage = 0.0;

enum DosageSafetyLevel {
  DOSAGE_NORMAL,
  DOSAGE_WARNING,
  DOSAGE_CRITICAL
};

DosageSafetyLevel dosageSafety = DOSAGE_NORMAL;

bool criticalConfirmationPending = false;
bool criticalDosageConfirmed = false;

SemaphoreHandle_t dosageMutex;
SemaphoreHandle_t buzzerMutex;

// ==================================================
// TASK 4 - INTELLIGENT REMOTE BED ELEVATION CONTROL
// ==================================================

Servo bedServo;
SemaphoreHandle_t bedMutex;

enum BedMode {
  BED_MODE_MANUAL,
  BED_MODE_SLEEP,
  BED_MODE_BREATH,
  BED_MODE_EMERG,
  BED_MODE_AUTO
};

BedMode currentBedMode = BED_MODE_AUTO;
int currentBedAngle = 10;
int targetBedAngle  = 10;

// ==================================================
// TASK 5 - SMART DYNAMIC SAMPLING RATE
// ==================================================

enum SamplingMode {
  SAMPLE_MODE_AUTO,
  SAMPLE_MODE_MANUAL
};

struct SamplingCommand {
  SamplingMode mode;
  int intervalSeconds; // 5 to 60 seconds
};

QueueHandle_t samplingQueue;
SemaphoreHandle_t samplingMutex;

SamplingMode currentSamplingMode = SAMPLE_MODE_AUTO;
int currentSamplingInterval = 60;
int manualSamplingInterval  = 30;

// ==================================================
// TASK 6 - ADVANCED OFFLINE DETECTION & BUFFERING
// ==================================================

enum SystemHealthState {
  HEALTH_ONLINE,
  HEALTH_DEGRADED,
  HEALTH_OFFLINE
};

enum FailureType {
  FAIL_NONE,
  FAIL_WIFI,
  FAIL_MQTT
};

// RAM-based queue buffer (volatile across reboots; oldest dropped when full)
struct OfflineRecord {
  uint32_t seq;
  unsigned long ageMs;
  int heartRate;
  int spo2;
  int systolicBP;
  int diastolicBP;
  float bodyTemperature;
  float roomTemperature;
  float humidity;
  float oxygenLevel;
  int airQualityIndex;
};

const int OFFLINE_BUFFER_SIZE = 30;
QueueHandle_t offlineQueue;
SemaphoreHandle_t healthMutex;

SystemHealthState systemHealth = HEALTH_ONLINE;
FailureType currentFailure = FAIL_NONE;
uint32_t offlineSeqCounter = 0;

// Serial simulation flags for Wokwi testing
bool simForceWifiDown = false;
bool simForceMqttDown = false;

// Exponential backoff state
const unsigned long BACKOFF_INITIAL_MS = 2000;
const unsigned long BACKOFF_MAX_MS     = 32000;
unsigned long retryBackoffMs  = BACKOFF_INITIAL_MS;
unsigned long nextRetryTimeMs = 0;
int retryAttempt = 0;

// Sync pacing
unsigned long lastSyncPublishMs = 0;
const unsigned long SYNC_INTERVAL_MS = 1200;

// ==================================================
// SENSORS & PATIENT DATA
// ==================================================

DHT dht(DHT_PIN, DHT_TYPE);
OneWire oneWire(DS18B20_PIN);
DallasTemperature bodySensor(&oneWire);

struct PatientData {
  int heartRate;
  int spo2;
  int systolicBP;
  int diastolicBP;
  float bodyTemperature;
  float roomTemperature;
  float humidity;
  float oxygenLevel;
  int airQualityIndex;
  float ecgAmplitude;
  int ecgSample;
  bool motionDetected;
};

PatientData patient = {
  75, 98, 120, 80,
  36.5, 25.0, 45.0,
  20.9, 35,
  1.5, 2048, false
};

// ==================================================
// FREERTOS OBJECTS
// ==================================================

SemaphoreHandle_t dataMutex;
SemaphoreHandle_t oledMutex;
SemaphoreHandle_t serialMutex;
SemaphoreHandle_t sensorUpdateSemaphore;

QueueHandle_t alertQueue;

bool alertActive = false;
bool facilityAlertActive = false;

// Simulated facility metrics (no dedicated O2/AQI sensors in Wokwi)
float simulatedOxygenLevel = 20.9;
int simulatedAQI = 35;

// ==================================================
// FORWARD DECLARATIONS
// ==================================================

void checkPatientAlerts();
void checkFacilityAlerts();
void mqttCallback(char* topic, byte* payload, unsigned int length);
bool isMedicationCritical();

// ==================================================
// SERIAL MUTEX
// ==================================================

void lockSerial() { xSemaphoreTake(serialMutex, portMAX_DELAY); }
void unlockSerial() { xSemaphoreGive(serialMutex); }

// ==================================================
// TASK 6 - BACKOFF, HEALTH, BUFFER & BUZZER HELPERS
// ==================================================

unsigned long computeNextBackoffMs(int attempt) {
  unsigned long base = BACKOFF_INITIAL_MS << min(attempt, 4); // 2s, 4s, 8s, 16s, 32s
  if (base > BACKOFF_MAX_MS) base = BACKOFF_MAX_MS;
  unsigned long jitter = random(0, 500);
  return min(base + jitter, BACKOFF_MAX_MS);
}

void resetBackoff() {
  retryAttempt = 0;
  retryBackoffMs = BACKOFF_INITIAL_MS;
  nextRetryTimeMs = 0;
}

void scheduleBackoff(const char* target) {
  retryBackoffMs = computeNextBackoffMs(retryAttempt);
  nextRetryTimeMs = millis() + retryBackoffMs;
  lockSerial();
  Serial.printf("[BACKOFF] %s attempt #%d failed — next retry in %lu ms\n",
                target, retryAttempt + 1, retryBackoffMs);
  unlockSerial();
  retryAttempt++;
}

const char* getHealthStateName(SystemHealthState state) {
  switch (state) {
    case HEALTH_ONLINE:   return "ONLINE";
    case HEALTH_DEGRADED: return "DEGRADED";
    case HEALTH_OFFLINE:  return "OFFLINE";
    default:              return "UNKNOWN";
  }
}

const char* getFailureName(FailureType fail) {
  switch (fail) {
    case FAIL_WIFI: return "WIFI DOWN";
    case FAIL_MQTT: return "MQTT DOWN";
    default:        return "NONE";
  }
}

void setSystemHealth(SystemHealthState newState, FailureType newFail) {
  bool changed = false;
  if (xSemaphoreTake(healthMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    if (systemHealth != newState || currentFailure != newFail) {
      systemHealth = newState;
      currentFailure = newFail;
      changed = true;
    }
    xSemaphoreGive(healthMutex);
  }

  if (changed) {
    lockSerial();
    Serial.printf("[HEALTH] State -> %s | Failure: %s | Buffered: %u/%d\n",
                  getHealthStateName(newState),
                  getFailureName(newFail),
                  (unsigned)uxQueueMessagesWaiting(offlineQueue),
                  OFFLINE_BUFFER_SIZE);
    unlockSerial();
  }
}

void getSystemHealth(SystemHealthState &state, FailureType &fail) {
  state = HEALTH_ONLINE;
  fail = FAIL_NONE;
  if (xSemaphoreTake(healthMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    state = systemHealth;
    fail = currentFailure;
    xSemaphoreGive(healthMutex);
  }
}

void bufferOfflineReading(PatientData data) {
  OfflineRecord rec;
  rec.seq             = ++offlineSeqCounter;
  rec.ageMs           = millis();
  rec.heartRate       = data.heartRate;
  rec.spo2            = data.spo2;
  rec.systolicBP      = data.systolicBP;
  rec.diastolicBP     = data.diastolicBP;
  rec.bodyTemperature = data.bodyTemperature;
  rec.roomTemperature = data.roomTemperature;
  rec.humidity        = data.humidity;
  rec.oxygenLevel     = data.oxygenLevel;
  rec.airQualityIndex = data.airQualityIndex;

  if (xQueueSend(offlineQueue, &rec, 0) != pdTRUE) {
    OfflineRecord dropped;
    xQueueReceive(offlineQueue, &dropped, 0);
    xQueueSend(offlineQueue, &rec, 0);
  }

  lockSerial();
  Serial.printf("[OFFLINE LOG] #%lu saved (%u/%d) | HR:%d SpO2:%d BP:%d/%d Temp:%.1f O2:%.2f AQI:%d\n",
                (unsigned long)rec.seq,
                (unsigned)uxQueueMessagesWaiting(offlineQueue),
                OFFLINE_BUFFER_SIZE,
                rec.heartRate, rec.spo2, rec.systolicBP, rec.diastolicBP,
                rec.bodyTemperature, rec.oxygenLevel, rec.airQualityIndex);
  unlockSerial();
}

void playOfflineBuzzerPattern(FailureType fail) {
  if (fail == FAIL_NONE || isMedicationCritical()) return;
  if (xSemaphoreTake(buzzerMutex, pdMS_TO_TICKS(20)) != pdTRUE) return;

  if (fail == FAIL_WIFI) {
    for (int i = 0; i < 2 && !isMedicationCritical(); i++) {
      tone(BUZZER_PIN, 900);
      vTaskDelay(pdMS_TO_TICKS(200));
      noTone(BUZZER_PIN);
      vTaskDelay(pdMS_TO_TICKS(150));
    }
  } else if (fail == FAIL_MQTT) {
    for (int i = 0; i < 3 && !isMedicationCritical(); i++) {
      tone(BUZZER_PIN, 1400);
      vTaskDelay(pdMS_TO_TICKS(100));
      noTone(BUZZER_PIN);
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }

  xSemaphoreGive(buzzerMutex);
}

void handleSerialCommands() {
  if (!Serial.available()) return;
  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  cmd.toUpperCase();

  if (cmd == "SIM OFFLINE WIFI") {
    simForceWifiDown = true;
    simForceMqttDown = false;
    resetBackoff();
    lockSerial();
    Serial.println("[SIM] Forced Wi-Fi OFFLINE mode enabled");
    unlockSerial();
  } else if (cmd == "SIM OFFLINE MQTT") {
    simForceWifiDown = false;
    simForceMqttDown = true;
    resetBackoff();
    lockSerial();
    Serial.println("[SIM] Forced MQTT DEGRADED mode enabled");
    unlockSerial();
  } else if (cmd == "SIM ONLINE") {
    simForceWifiDown = false;
    simForceMqttDown = false;
    nextRetryTimeMs = 0;
    lockSerial();
    Serial.println("[SIM] Restored connectivity — reconnecting & syncing buffer");
    unlockSerial();
  }
}

// ==================================================
// WATCHDOG (WITH ESP-IDF 5+ RECONFIGURE)
// ==================================================

void initializeWatchdog() {
#if ESP_IDF_VERSION_MAJOR >= 5
  esp_task_wdt_config_t config = {
    .timeout_ms = 10000,
    .idle_core_mask = 0,
    .trigger_panic = true
  };

  esp_err_t result = esp_task_wdt_init(&config);
  if (result == ESP_OK) {
    Serial.println("Watchdog initialized (10s timeout)");
  } else if (result == ESP_ERR_INVALID_STATE) {
    esp_task_wdt_reconfigure(&config);
    Serial.println("Watchdog reconfigured to 10s timeout");
  } else {
    Serial.printf("Watchdog initialization error: %d\n", result);
  }
#else
  esp_err_t result = esp_task_wdt_init(10, true);
  if (result == ESP_OK) {
    Serial.println("Watchdog initialized (10s timeout)");
  } else if (result == ESP_ERR_INVALID_STATE) {
    Serial.println("Watchdog already initialized by ESP32 environment");
  } else {
    Serial.printf("Watchdog initialization error: %d\n", result);
  }
#endif
}

void registerWatchdog(const char* taskName) {
  esp_task_wdt_add(NULL);
  esp_err_t status = esp_task_wdt_status(NULL);
  lockSerial();
  if (status == ESP_OK) {
    Serial.printf("[WDT] %s successfully registered\n", taskName);
  } else {
    Serial.printf("[WDT] %s registration FAILED\n", taskName);
  }
  unlockSerial();
}

void resetWatchdog() {
  if (esp_task_wdt_status(NULL) == ESP_OK) {
    esp_task_wdt_reset();
  }
}

// ==================================================
// DOSAGE & BED HELPERS
// ==================================================

void updateDosageSafety() {
  if (appliedDosage > CRITICAL_DOSAGE) {
    dosageSafety = DOSAGE_CRITICAL;
  } else if (appliedDosage > WARNING_DOSAGE) {
    dosageSafety = DOSAGE_WARNING;
  } else {
    dosageSafety = DOSAGE_NORMAL;
  }
}

const char* getDosageSafetyText(DosageSafetyLevel level) {
  switch (level) {
    case DOSAGE_NORMAL:   return "NORMAL";
    case DOSAGE_WARNING:  return "WARNING";
    case DOSAGE_CRITICAL: return "CRITICAL";
    default:              return "UNKNOWN";
  }
}

bool isMedicationCritical() {
  bool critical = false;
  if (xSemaphoreTake(dosageMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    critical = (dosageSafety == DOSAGE_CRITICAL);
    xSemaphoreGive(dosageMutex);
  }
  return critical;
}

const char* getBedModeName(BedMode mode) {
  switch (mode) {
    case BED_MODE_SLEEP:  return "SLEEP";
    case BED_MODE_BREATH: return "BREATH";
    case BED_MODE_EMERG:  return "EMERG";
    case BED_MODE_AUTO:   return "AUTO";
    default:              return "MANUAL";
  }
}

// ==================================================
// THINGSBOARD RPC HELPER & CALLBACK (MEDICAL_STAFF)
// ==================================================

void sendRpcResponse(const char* requestId, const char* jsonBody) {
  if (!requestId || requestId[0] == '\0') return;
  char respTopic[64];
  snprintf(respTopic, sizeof(respTopic), "%s%s", TB_RPC_RESP_PREFIX, requestId);
  medicalClient.publish(respTopic, jsonBody);
}

bool extractNumericParam(const char* message, float &outVal) {
  char* paramsKey = strstr(message, "\"params\"");
  if (!paramsKey) return false;
  char* colon = strchr(paramsKey, ':');
  if (!colon) return false;
  char* p = colon + 1;
  while (*p == ' ' || *p == '\t' || *p == '"' || *p == '{') {
    if (*p == '{') {
      char* innerColon = strchr(p, ':');
      if (!innerColon) return false;
      p = innerColon + 1;
      break;
    }
    p++;
  }
  while (*p == ' ' || *p == '\t' || *p == '"') p++;
  char* endPtr;
  float val = strtof(p, &endPtr);
  if (p == endPtr || !isfinite(val)) return false;
  outVal = val;
  return true;
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  char message[192];
  if (length == 0 || length >= sizeof(message)) {
    lockSerial();
    Serial.println("[TB RPC] Invalid message length");
    unlockSerial();
    return;
  }

  memcpy(message, payload, length);
  message[length] = '\0';

  const char* reqPrefix = "v1/devices/me/rpc/request/";
  if (strncmp(topic, reqPrefix, strlen(reqPrefix)) != 0) return;
  const char* requestId = topic + strlen(reqPrefix);

  lockSerial();
  Serial.printf("[TB RPC] id=%s | %s\n", requestId, message);
  unlockSerial();

  // ---- Task 3: Medication dosage slider ("setState") ----
  if (strstr(message, "\"setState\"")) {
    float newDosage = 0.0;
    if (extractNumericParam(message, newDosage) && newDosage >= 0 && newDosage <= MAX_DOSAGE) {
      if (xSemaphoreTake(dosageMutex, portMAX_DELAY) == pdTRUE) {
        requestedDosage = newDosage;
        criticalDosageConfirmed = false;
        criticalConfirmationPending = (requestedDosage > CRITICAL_DOSAGE);
        xSemaphoreGive(dosageMutex);
      }
      lockSerial();
      Serial.printf("[DOSAGE] RPC Requested: %.2f mg/hr\n", newDosage);
      unlockSerial();
      sendRpcResponse(requestId, "{\"status\":\"ok\"}");
    } else {
      sendRpcResponse(requestId, "{\"status\":\"invalid_dosage\"}");
    }
    return;
  }

  // ---- Task 3: Critical dosage confirmation ("confirmDosage") ----
  if (strstr(message, "\"confirmDosage\"")) {
    bool accepted = false;
    if (xSemaphoreTake(dosageMutex, portMAX_DELAY) == pdTRUE) {
      if (criticalConfirmationPending && requestedDosage > CRITICAL_DOSAGE) {
        criticalDosageConfirmed = true;
        criticalConfirmationPending = false;
        accepted = true;
      }
      xSemaphoreGive(dosageMutex);
    }
    lockSerial();
    Serial.println(accepted ? "[DOSAGE] Critical confirmed via RPC" : "[DOSAGE] No pending request");
    unlockSerial();
    sendRpcResponse(requestId, accepted ? "{\"confirmed\":true}" : "{\"confirmed\":false}");
    return;
  }

  // ---- Task 4: Bed angle slider ("setBedAngle") ----
  if (strstr(message, "\"setBedAngle\"")) {
    float reqAngleF = 0.0;
    if (extractNumericParam(message, reqAngleF)) {
      int reqAngle = constrain((int)roundf(reqAngleF), 0, 90);
      if (xSemaphoreTake(bedMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        currentBedMode = BED_MODE_MANUAL;
        targetBedAngle = reqAngle;
        xSemaphoreGive(bedMutex);
      }
      lockSerial();
      Serial.printf("[BED] RPC angle -> %d deg (MANUAL)\n", reqAngle);
      unlockSerial();
      sendRpcResponse(requestId, "{\"status\":\"ok\"}");
    } else {
      sendRpcResponse(requestId, "{\"status\":\"invalid_angle\"}");
    }
    return;
  }

  // ---- Task 4: Bed preset / mode buttons ("setBedMode") ----
  if (strstr(message, "\"setBedMode\"")) {
    if (xSemaphoreTake(bedMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      if (strstr(message, "SLEEP"))       { currentBedMode = BED_MODE_SLEEP;  targetBedAngle = 10; }
      else if (strstr(message, "BREATH")) { currentBedMode = BED_MODE_BREATH; targetBedAngle = 45; }
      else if (strstr(message, "EMERG"))  { currentBedMode = BED_MODE_EMERG;  targetBedAngle = 90; }
      else if (strstr(message, "AUTO"))   { currentBedMode = BED_MODE_AUTO; }
      else if (strstr(message, "MANUAL")) { currentBedMode = BED_MODE_MANUAL; }
      BedMode m = currentBedMode;
      int t = targetBedAngle;
      xSemaphoreGive(bedMutex);

      lockSerial();
      Serial.printf("[BED] RPC mode -> %s | Target: %d deg\n", getBedModeName(m), t);
      unlockSerial();
    }
    sendRpcResponse(requestId, "{\"status\":\"ok\"}");
    return;
  }

  // ---- Task 5: Sampling rate slider ("setSamplingRate") ----
  if (strstr(message, "\"setSamplingRate\"")) {
    float intervalF = 30.0;
    if (extractNumericParam(message, intervalF)) {
      SamplingCommand cmd;
      cmd.mode = SAMPLE_MODE_MANUAL;
      cmd.intervalSeconds = constrain((int)roundf(intervalF), 5, 60);
      xQueueSend(samplingQueue, &cmd, 0);
      lockSerial();
      Serial.printf("[SAMPLE] RPC interval -> %d s (MANUAL)\n", cmd.intervalSeconds);
      unlockSerial();
      sendRpcResponse(requestId, "{\"status\":\"ok\"}");
    } else {
      sendRpcResponse(requestId, "{\"status\":\"invalid_interval\"}");
    }
    return;
  }

  // ---- Task 5: Sampling mode buttons ("setSamplingMode") ----
  if (strstr(message, "\"setSamplingMode\"")) {
    SamplingCommand cmd;
    cmd.intervalSeconds = manualSamplingInterval;
    if (strstr(message, "AUTO")) {
      cmd.mode = SAMPLE_MODE_AUTO;
      xQueueSend(samplingQueue, &cmd, 0);
      lockSerial();
      Serial.println("[SAMPLE] RPC mode -> AUTO");
      unlockSerial();
    } else if (strstr(message, "MANUAL")) {
      cmd.mode = SAMPLE_MODE_MANUAL;
      xQueueSend(samplingQueue, &cmd, 0);
      lockSerial();
      Serial.printf("[SAMPLE] RPC mode -> MANUAL (%d s)\n", cmd.intervalSeconds);
      unlockSerial();
    }
    sendRpcResponse(requestId, "{\"status\":\"ok\"}");
    return;
  }

  sendRpcResponse(requestId, "{\"status\":\"unknown_method\"}");
}

// ==================================================
// WIFI & DUAL THINGSBOARD CONNECTIONS
// ==================================================

void connectWiFi() {
  if (simForceWifiDown) return;
  if (WiFi.status() == WL_CONNECTED) return;

  lockSerial();
  Serial.println("Connecting to WiFi...");
  unlockSerial();

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long startTime = millis();

  while (WiFi.status() != WL_CONNECTED && millis() - startTime < 20000) {
    resetWatchdog();
    delay(500);
  }

  lockSerial();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nWiFi Connected! IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.printf("WiFi connection failed (status=%d)\n", WiFi.status());
  }
  unlockSerial();
}

bool connectDeviceMQTT(PubSubClient &client, const char* label, const char* token, bool subscribeRpc) {
  if (simForceWifiDown || simForceMqttDown) return false;
  if (client.connected()) return true;
  if (WiFi.status() != WL_CONNECTED) return false;

  if (strlen(token) == 0 || strstr(token, "YOUR_") == token) {
    lockSerial();
    Serial.printf("[TB-%s ERROR] Token is still a placeholder! Paste your real Access Token.\n", label);
    unlockSerial();
    return false;
  }

  String clientId = String("ESP32-") + label + "-" + String(random(0xffff), HEX);
  resetWatchdog();
  bool connected = client.connect(clientId.c_str(), token, NULL);
  resetWatchdog();

  lockSerial();
  if (connected) {
    Serial.printf("[TB-%s] CONNECTED!\n", label);
    if (subscribeRpc) {
      bool subOk = client.subscribe(TB_RPC_REQUEST_TOPIC);
      Serial.printf("[TB-%s] RPC Sub (%s): %s\n", label, TB_RPC_REQUEST_TOPIC, subOk ? "OK" : "FAIL");
    }
  } else {
    int rc = client.state();
    Serial.printf("[TB-%s] Connection failed, rc=%d\n", label, rc);
    if (rc == 5) {
      Serial.printf("[TB-%s HINT] rc=5 (Unauthorized): Check token and TB_SERVER region.\n", label);
    }
  }
  unlockSerial();

  return connected;
}

bool connectBothMQTT() {
  bool medOk = connectDeviceMQTT(medicalClient, "MED", TB_MEDICAL_TOKEN, true);
  bool facOk = connectDeviceMQTT(facilityClient, "FAC", TB_FACILITY_TOKEN, false);
  return medOk && facOk;
}

// ==================================================
// OLED INITIALIZATION
// ==================================================

void initializeOLED() {
  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.setClock(100000);

  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS)) {
    Serial.println("OLED initialization failed!");
    oledReady = false;
    return;
  }

  oledReady = true;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("PATIENT MONITOR");
  display.println("----------------");
  display.println("OLED READY");
  display.display();
  Serial.println("OLED initialized");
}

// ==================================================
// SENSOR READING
// ==================================================

void readBasicSensors() {
  int heartRate = map(analogRead(HR_PIN), 0, 4095, 40, 140);
  int spo2      = map(analogRead(SPO2_PIN), 0, 4095, 70, 100);
  float roomTemp = dht.readTemperature();
  float humidity = dht.readHumidity();

  simulatedOxygenLevel = constrain(simulatedOxygenLevel + random(-10, 11) / 100.0, 18.0, 23.5);
  simulatedAQI         = constrain(simulatedAQI + random(-5, 6), 0, 300);

  float bodyTemp = bodySensor.getTempCByIndex(0);
  bodySensor.requestTemperatures();

  bool motion = digitalRead(PIR_PIN) == HIGH;

  if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
    patient.heartRate = heartRate;
    patient.spo2 = spo2;
    if (!isnan(roomTemp)) patient.roomTemperature = roomTemp;
    if (!isnan(humidity)) patient.humidity = humidity;
    if (bodyTemp != DEVICE_DISCONNECTED_C && bodyTemp >= 25.0 && bodyTemp <= 50.0) {
      patient.bodyTemperature = bodyTemp;
    }
    patient.motionDetected = motion;
    patient.oxygenLevel = simulatedOxygenLevel;
    patient.airQualityIndex = simulatedAQI;
    xSemaphoreGive(dataMutex);
  }

  checkPatientAlerts();
  checkFacilityAlerts();
}

void checkFacilityAlerts() {
  PatientData snapshot;
  if (xSemaphoreTake(dataMutex, portMAX_DELAY) != pdTRUE) return;
  snapshot = patient;
  xSemaphoreGive(dataMutex);

  bool abnormal = snapshot.oxygenLevel < 19.5 ||
                  snapshot.oxygenLevel > 23.5 ||
                  snapshot.airQualityIndex > 100;

  if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
    facilityAlertActive = abnormal;
    xSemaphoreGive(dataMutex);
  }
}

void readBloodPressure() {
  int bpRaw = analogRead(BP_PIN);
  int systolic  = map(bpRaw, 0, 4095, 90, 180);
  int diastolic = map(bpRaw, 0, 4095, 60, 110);

  if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
    patient.systolicBP = systolic;
    patient.diastolicBP = diastolic;
    xSemaphoreGive(dataMutex);
  }
  checkPatientAlerts();
}

void readECG() {
  int ecgRaw = analogRead(ECG_PIN);
  float amplitude = (ecgRaw / 4095.0) * 3.3;
  float wave = sin(millis() / 100.0);
  int ecgSample = 2048 + (int)(wave * ecgRaw / 2.0);

  if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
    patient.ecgAmplitude = amplitude;
    patient.ecgSample = ecgSample;
    xSemaphoreGive(dataMutex);
  }
}

void checkPatientAlerts() {
  PatientData snapshot;
  if (xSemaphoreTake(dataMutex, portMAX_DELAY) != pdTRUE) return;
  snapshot = patient;

  bool abnormal = snapshot.heartRate < 50 ||
                  snapshot.heartRate > 120 ||
                  snapshot.spo2 < 90 ||
                  snapshot.systolicBP > 160 ||
                  snapshot.bodyTemperature > 38.0;

  static unsigned long lastPatientAlertTime = 0;
  const unsigned long ALERT_REPEAT_INTERVAL = 2000;
  unsigned long now = millis();

  if (abnormal && (!alertActive || now - lastPatientAlertTime >= ALERT_REPEAT_INTERVAL)) {
    if (xQueueSend(alertQueue, &snapshot, 0) == pdTRUE) {
      lastPatientAlertTime = now;
    }
  }
  alertActive = abnormal;
  xSemaphoreGive(dataMutex);
}

// ==================================================
// OLED PAGES
// ==================================================

void oledHeader(const char* heading) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setTextWrap(false);
  display.setCursor(0, 0);
  display.print(heading);
  display.drawFastHLine(0, 11, SCREEN_WIDTH, SSD1306_WHITE);
}

void showVitals(PatientData data) {
  oledHeader("PATIENT VITALS");
  display.setCursor(0, 16); display.print("HEART RATE");
  display.setTextSize(2); display.setCursor(0, 27);
  display.print(data.heartRate); display.print(" BPM");
  display.setTextSize(1); display.setCursor(0, 53);
  display.print("SpO2: "); display.print(data.spo2); display.print("%");
  display.display();
}

void showBloodPressure(PatientData data) {
  oledHeader("BLOOD PRESSURE");
  display.setCursor(0, 19); display.print("SYS / DIA");
  display.setTextSize(2); display.setCursor(0, 34);
  display.print(data.systolicBP); display.print("/"); display.print(data.diastolicBP);
  display.setTextSize(1); display.setCursor(0, 56); display.print("mmHg");
  display.display();
}

void showTemperature(PatientData data) {
  oledHeader("TEMPERATURE");
  display.setCursor(0, 17); display.print("BODY: "); display.print(data.bodyTemperature, 1); display.print(" C");
  display.setCursor(0, 34); display.print("ROOM: "); display.print(data.roomTemperature, 1); display.print(" C");
  display.setCursor(0, 51); display.print("HUMIDITY: "); display.print(data.humidity, 0); display.print("%");
  display.display();
}

void showMotion(PatientData data) {
  oledHeader("MOTION AND ECG");
  display.setCursor(0, 17); display.print("MOTION: "); display.print(data.motionDetected ? "DETECTED" : "NO MOTION");
  display.setCursor(0, 34); display.print("ECG: "); display.print(data.ecgSample);
  display.setCursor(0, 51); display.print("AMPLITUDE: "); display.print(data.ecgAmplitude, 2);
  display.display();
}

void showMedication(float requested, float applied, DosageSafetyLevel safety,
                    bool pending, bool confirmed) {
  oledHeader("MEDICATION CONTROL");
  display.setCursor(0, 15); display.print("REQUEST: "); display.print(requested, 1); display.print(" mg/hr");
  display.setCursor(0, 28); display.print("APPLIED: "); display.print(applied, 1); display.print(" mg/hr");
  display.setCursor(0, 41); display.print("LEVEL: "); display.print(getDosageSafetyText(safety));
  display.setCursor(0, 54);
  if (pending) display.print("CONFIRMATION REQUIRED");
  else if (safety == DOSAGE_CRITICAL && confirmed) display.print("CRITICAL CONFIRMED");
  else if (safety == DOSAGE_CRITICAL) display.print("CRITICAL ALERT");
  else display.print("CONTROL ACTIVE");
  display.display();
}

void showBedElevation(int curAngle, int tgtAngle, BedMode mode) {
  oledHeader("BED ELEVATION");
  display.setCursor(0, 17); display.print("MODE: "); display.print(getBedModeName(mode));
  display.setTextSize(2); display.setCursor(0, 32); display.print(curAngle); display.print(" deg");
  display.setTextSize(1); display.setCursor(0, 53); display.print("TARGET: "); display.print(tgtAngle); display.print(" deg");
  display.display();
}

void showOfflineStatus(SystemHealthState state, FailureType fail, unsigned buffered) {
  oledHeader("LOGGING OFFLINE");
  display.setTextSize(1);
  display.setCursor(0, 17); display.print("STATE: "); display.print(getHealthStateName(state));
  display.setCursor(0, 32); display.print("FAULT: "); display.print(getFailureName(fail));
  display.setCursor(0, 48); display.print("BUFFERED: "); display.print(buffered);
  display.print("/"); display.print(OFFLINE_BUFFER_SIZE);
  display.display();
}

void drawOLEDPage(int page, PatientData data, float requested, float applied,
                  DosageSafetyLevel safety, bool pending, bool confirmed,
                  int bedCur, int bedTgt, BedMode bedMode,
                  SystemHealthState health, FailureType fail, unsigned buffered) {
  if (!oledReady) return;
  if (!xSemaphoreTake(oledMutex, pdMS_TO_TICKS(100))) return;

  switch (page) {
    case 0: showVitals(data); break;
    case 1: showBloodPressure(data); break;
    case 2: showTemperature(data); break;
    case 3: showMotion(data); break;
    case 4: showMedication(requested, applied, safety, pending, confirmed); break;
    case 5: showBedElevation(bedCur, bedTgt, bedMode); break;
    case 6: showOfflineStatus(health, fail, buffered); break;
  }
  xSemaphoreGive(oledMutex);
}

// ==================================================
// DUAL DIRECT THINGSBOARD TELEMETRY PUBLISH FUNCTIONS
// ==================================================

bool publishTelemetry(PatientData data) {
  if (!medicalClient.connected() || !facilityClient.connected() || simForceMqttDown || simForceWifiDown) {
    return false;
  }
  char payload[320];
  bool ok = true;

  bool medicalAbnormal = data.heartRate < 50 || data.heartRate > 120 ||
                         data.spo2 < 90 || data.systolicBP > 160 ||
                         data.bodyTemperature > 38.0;

  bool facilityAbnormal = data.oxygenLevel < 19.5 || data.oxygenLevel > 23.5 ||
                          data.airQualityIndex > 100;

  // 1) Publish Medical vitals -> Medical_Staff
  resetWatchdog();
  snprintf(payload, sizeof(payload),
           "{\"heart_rate\":%d,\"spo2\":%d,\"systolic_bp\":%d,\"diastolic_bp\":%d,"
           "\"body_temperature\":%.2f,\"ecg_sample\":%d,\"amplitude\":%.2f,"
           "\"motion_detected\":%s,\"medical_alert_status\":\"%s\"}",
           data.heartRate, data.spo2, data.systolicBP, data.diastolicBP,
           data.bodyTemperature, data.ecgSample, data.ecgAmplitude,
           data.motionDetected ? "true" : "false",
           medicalAbnormal ? "ALERT" : "NORMAL");
  ok &= medicalClient.publish(TB_TELEMETRY_TOPIC, payload);

  // 2) Publish Facility environment -> Facility_Management
  resetWatchdog();
  snprintf(payload, sizeof(payload),
           "{\"room_temperature\":%.2f,\"humidity\":%.2f,\"oxygen_level\":%.2f,"
           "\"aqi\":%d,\"facility_alert_status\":\"%s\"}",
           data.roomTemperature, data.humidity, data.oxygenLevel, data.airQualityIndex,
           facilityAbnormal ? "ALERT" : "NORMAL");
  ok &= facilityClient.publish(TB_TELEMETRY_TOPIC, payload);

  lockSerial();
  Serial.println(ok ? "TB: Published to Medical_Staff & Facility_Management"
                    : "TB: Publish failed — buffering locally");
  unlockSerial();
  return ok;
}

void publishDosageStatus() {
  if (!medicalClient.connected() || simForceMqttDown || simForceWifiDown) return;

  float requested, applied;
  DosageSafetyLevel safety;
  bool pending, confirmed;

  if (xSemaphoreTake(dosageMutex, portMAX_DELAY) != pdTRUE) return;
  requested = requestedDosage;
  applied = appliedDosage;
  safety = dosageSafety;
  pending = criticalConfirmationPending;
  confirmed = criticalDosageConfirmed;
  xSemaphoreGive(dosageMutex);

  char payload[256];
  snprintf(payload, sizeof(payload),
           "{\"requested_dosage\":%.2f,\"applied_dosage\":%.2f,\"safety_level\":\"%s\","
           "\"confirmation_pending\":%s,\"critical_confirmed\":%s}",
           requested, applied, getDosageSafetyText(safety),
           pending ? "true" : "false", confirmed ? "true" : "false");

  resetWatchdog();
  medicalClient.publish(TB_TELEMETRY_TOPIC, payload);
  resetWatchdog();
}

void publishBedStatus() {
  if (!medicalClient.connected() || simForceMqttDown || simForceWifiDown) return;

  int cur = 0, tgt = 0;
  BedMode mode = BED_MODE_AUTO;
  if (xSemaphoreTake(bedMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    cur = currentBedAngle;
    tgt = targetBedAngle;
    mode = currentBedMode;
    xSemaphoreGive(bedMutex);
  }

  char payload[128];
  snprintf(payload, sizeof(payload),
           "{\"bed_angle\":%d,\"bed_target\":%d,\"bed_mode\":\"%s\"}",
           cur, tgt, getBedModeName(mode));
  resetWatchdog();
  medicalClient.publish(TB_TELEMETRY_TOPIC, payload);
  resetWatchdog();
}

void publishSamplingStatus() {
  if (!medicalClient.connected() || simForceMqttDown || simForceWifiDown) return;

  int interval = 60;
  SamplingMode mode = SAMPLE_MODE_AUTO;
  if (xSemaphoreTake(samplingMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    interval = currentSamplingInterval;
    mode = currentSamplingMode;
    xSemaphoreGive(samplingMutex);
  }

  char payload[128];
  snprintf(payload, sizeof(payload),
           "{\"sampling_rate\":%d,\"sampling_mode\":\"%s\"}",
           interval, mode == SAMPLE_MODE_AUTO ? "AUTO" : "MANUAL");
  resetWatchdog();
  medicalClient.publish(TB_TELEMETRY_TOPIC, payload);
  resetWatchdog();
}

void publishHealthStatus() {
  if (!medicalClient.connected() || simForceMqttDown || simForceWifiDown) return;

  SystemHealthState health;
  FailureType fail;
  getSystemHealth(health, fail);

  char payload[128];
  snprintf(payload, sizeof(payload),
           "{\"health_state\":\"%s\",\"fault_type\":\"%s\",\"offline_buffer\":%u}",
           getHealthStateName(health),
           getFailureName(fail),
           (unsigned)uxQueueMessagesWaiting(offlineQueue));
  resetWatchdog();
  medicalClient.publish(TB_TELEMETRY_TOPIC, payload);
  resetWatchdog();
}

void processOfflineSync() {
  if (simForceWifiDown || simForceMqttDown || !medicalClient.connected() || !facilityClient.connected()) return;
  if (uxQueueMessagesWaiting(offlineQueue) == 0) return;
  if (millis() < nextRetryTimeMs) return;
  if (millis() - lastSyncPublishMs < SYNC_INTERVAL_MS) return;

  OfflineRecord rec;
  if (xQueueReceive(offlineQueue, &rec, 0) != pdTRUE) return;

  unsigned long ageSeconds = (millis() - rec.ageMs) / 1000UL;
  bool medAlert = rec.heartRate < 50 || rec.heartRate > 120 ||
                  rec.spo2 < 90 || rec.systolicBP > 160 ||
                  rec.bodyTemperature > 38.0;
  bool facAlert = rec.oxygenLevel < 19.5 || rec.oxygenLevel > 23.5 ||
                  rec.airQualityIndex > 100;

  char medPayload[256];
  snprintf(medPayload, sizeof(medPayload),
           "{\"heart_rate\":%d,\"spo2\":%d,\"systolic_bp\":%d,\"diastolic_bp\":%d,"
           "\"body_temperature\":%.2f,\"medical_alert_status\":\"%s\","
           "\"offline_synced\":true,\"seq\":%lu,\"age_s\":%lu}",
           rec.heartRate, rec.spo2, rec.systolicBP, rec.diastolicBP,
           rec.bodyTemperature, medAlert ? "ALERT" : "NORMAL",
           (unsigned long)rec.seq, ageSeconds);

  char facPayload[256];
  snprintf(facPayload, sizeof(facPayload),
           "{\"room_temperature\":%.2f,\"humidity\":%.2f,\"oxygen_level\":%.2f,"
           "\"aqi\":%d,\"facility_alert_status\":\"%s\","
           "\"offline_synced\":true,\"seq\":%lu,\"age_s\":%lu}",
           rec.roomTemperature, rec.humidity, rec.oxygenLevel, rec.airQualityIndex,
           facAlert ? "ALERT" : "NORMAL",
           (unsigned long)rec.seq, ageSeconds);

  resetWatchdog();
  bool ok = medicalClient.publish(TB_TELEMETRY_TOPIC, medPayload) &&
            facilityClient.publish(TB_TELEMETRY_TOPIC, facPayload);
  resetWatchdog();

  lastSyncPublishMs = millis();

  if (ok) {
    resetBackoff();
    publishHealthStatus();
    lockSerial();
    Serial.printf("[SYNC] Replayed #%lu (age %lus) to both devices | Remaining: %u/%d\n",
                  (unsigned long)rec.seq, ageSeconds,
                  (unsigned)uxQueueMessagesWaiting(offlineQueue), OFFLINE_BUFFER_SIZE);
    unlockSerial();
  } else {
    xQueueSendToFront(offlineQueue, &rec, 0);
    scheduleBackoff("SYNC");
  }
}

// ==================================================
// FREERTOS TASKS (8 CONCURRENT TASKS)
// ==================================================

void sensorTask(void* parameter) {
  registerWatchdog("Sensor Task");

  while (true) {
    SamplingCommand cmd;
    while (xQueueReceive(samplingQueue, &cmd, 0) == pdTRUE) {
      if (xSemaphoreTake(samplingMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        currentSamplingMode = cmd.mode;
        if (cmd.mode == SAMPLE_MODE_MANUAL) {
          manualSamplingInterval = constrain(cmd.intervalSeconds, 5, 60);
          currentSamplingInterval = manualSamplingInterval;
        }
        xSemaphoreGive(samplingMutex);
      }
    }

    readBasicSensors();
    xSemaphoreGive(sensorUpdateSemaphore);

    PatientData snapshot;
    bool abnormal = false;
    if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
      snapshot = patient;
      abnormal = alertActive;
      xSemaphoreGive(dataMutex);
    }

    SystemHealthState health;
    FailureType fail;
    getSystemHealth(health, fail);
    if (fail != FAIL_NONE) {
      bufferOfflineReading(snapshot);
    }

    int activeInterval = 60;
    SamplingMode activeMode = SAMPLE_MODE_AUTO;
    if (xSemaphoreTake(samplingMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      if (currentSamplingMode == SAMPLE_MODE_AUTO) {
        currentSamplingInterval = abnormal ? 5 : 60;
      } else {
        currentSamplingInterval = manualSamplingInterval;
      }
      activeInterval = currentSamplingInterval;
      activeMode = currentSamplingMode;
      xSemaphoreGive(samplingMutex);
    }

    lockSerial();
    Serial.println("\n========== PATIENT READINGS ==========");
    Serial.printf("HR: %d BPM | SpO2: %d %% | BP: %d/%d mmHg\n",
                  snapshot.heartRate, snapshot.spo2, snapshot.systolicBP, snapshot.diastolicBP);
    Serial.printf("Body: %.2f C | Room: %.2f C | Hum: %.0f %% | O2: %.2f %% | AQI: %d\n",
                  snapshot.bodyTemperature, snapshot.roomTemperature, snapshot.humidity,
                  snapshot.oxygenLevel, snapshot.airQualityIndex);
    Serial.printf("[SAMPLE] %d s (%s) | Vitals: %s | Health: %s\n",
                  activeInterval,
                  activeMode == SAMPLE_MODE_AUTO ? "AUTO" : "MANUAL",
                  abnormal ? "ABNORMAL" : "NORMAL",
                  getHealthStateName(health));
    Serial.println("======================================");
    unlockSerial();

    for (int elapsed = 0; elapsed < activeInterval; elapsed++) {
      resetWatchdog();
      vTaskDelay(pdMS_TO_TICKS(1000));
      if (uxQueueMessagesWaiting(samplingQueue) > 0) break;
    }
  }
}

void bpTask(void* parameter) {
  registerWatchdog("BP Task");
  while (true) {
    readBloodPressure();
    resetWatchdog();
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

void ecgTask(void* parameter) {
  registerWatchdog("ECG Task");
  while (true) {
    readECG();
    resetWatchdog();
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void displayTask(void* parameter) {
  registerWatchdog("OLED Task");
  int page = 0;

  while (true) {
    if (xSemaphoreTake(sensorUpdateSemaphore, 0) == pdTRUE) {
      lockSerial();
      Serial.println("[SEMAPHORE] OLED Task received semaphore");
      unlockSerial();
    }

    PatientData snapshot;
    if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      snapshot = patient;
      xSemaphoreGive(dataMutex);
    } else {
      resetWatchdog();
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    float requested, applied;
    DosageSafetyLevel safety;
    bool pending, confirmed;
    if (xSemaphoreTake(dosageMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      requested = requestedDosage;
      applied = appliedDosage;
      safety = dosageSafety;
      pending = criticalConfirmationPending;
      confirmed = criticalDosageConfirmed;
      xSemaphoreGive(dosageMutex);
    } else {
      resetWatchdog();
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    int bedCur = 0, bedTgt = 0;
    BedMode bedMode = BED_MODE_AUTO;
    if (xSemaphoreTake(bedMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      bedCur = currentBedAngle;
      bedTgt = targetBedAngle;
      bedMode = currentBedMode;
      xSemaphoreGive(bedMutex);
    }

    SystemHealthState health;
    FailureType fail;
    getSystemHealth(health, fail);
    unsigned buffered = (unsigned)uxQueueMessagesWaiting(offlineQueue);

    if (safety == DOSAGE_CRITICAL || pending) {
      drawOLEDPage(4, snapshot, requested, applied, safety, pending, confirmed,
                   bedCur, bedTgt, bedMode, health, fail, buffered);
    } else if (fail != FAIL_NONE) {
      drawOLEDPage(6, snapshot, requested, applied, safety, pending, confirmed,
                   bedCur, bedTgt, bedMode, health, fail, buffered);
    } else {
      drawOLEDPage(page, snapshot, requested, applied, safety, pending, confirmed,
                   bedCur, bedTgt, bedMode, health, fail, buffered);
      page = (page + 1) % 6;
    }

    resetWatchdog();
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

void mqttTask(void* parameter) {
  registerWatchdog("MQTT Task");

  unsigned long lastPublish = 0;
  unsigned long lastDosageStatus = 0;
  unsigned long lastSummary = 0;
  unsigned long lastOfflineBeep = 0;
  bool wasDrainingBacklog = false;

  int summaryCount = 0;
  float sumHeartRate = 0, sumSpO2 = 0, sumBodyTemp = 0;
  float sumRoomTemp = 0, sumOxygen = 0, sumAQI = 0;

  while (true) {
    unsigned long now = millis();
    bool wifiUp = (!simForceWifiDown && WiFi.status() == WL_CONNECTED);

    // 1. Check Wi-Fi connectivity
    if (!wifiUp) {
      setSystemHealth(HEALTH_OFFLINE, FAIL_WIFI);
      if (now - lastOfflineBeep >= 4000) {
        playOfflineBuzzerPattern(FAIL_WIFI);
        lastOfflineBeep = millis();
      }
      if (now >= nextRetryTimeMs) {
        if (simForceWifiDown) {
          scheduleBackoff("WiFi (SIM)");
        } else {
          connectWiFi();
          if (WiFi.status() != WL_CONNECTED) scheduleBackoff("WiFi");
          else resetBackoff();
        }
      }
      resetWatchdog();
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }

    // 2. Check both ThingsBoard MQTT connections
    bool mqttUp = (!simForceMqttDown && medicalClient.connected() && facilityClient.connected());
    if (!mqttUp) {
      setSystemHealth(HEALTH_DEGRADED, FAIL_MQTT);
      if (now - lastOfflineBeep >= 4000) {
        playOfflineBuzzerPattern(FAIL_MQTT);
        lastOfflineBeep = millis();
      }
      if (now >= nextRetryTimeMs) {
        if (simForceMqttDown) {
          scheduleBackoff("MQTT (SIM)");
        } else {
          if (connectBothMQTT()) resetBackoff();
          else scheduleBackoff("MQTT");
        }
      }
      resetWatchdog();
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }

    // 3. Connected: DEGRADED while draining offline buffer, ONLINE when caught up
    bool hasBacklog = (uxQueueMessagesWaiting(offlineQueue) > 0);
    setSystemHealth(hasBacklog ? HEALTH_DEGRADED : HEALTH_ONLINE, FAIL_NONE);
    if (wasDrainingBacklog && !hasBacklog) {
      publishHealthStatus();
    }
    wasDrainingBacklog = hasBacklog;

    medicalClient.loop();
    facilityClient.loop();

    if (hasBacklog) {
      processOfflineSync();
    } else if (now - lastPublish >= 5000) {
      PatientData snapshot;
      if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
        snapshot = patient;
        xSemaphoreGive(dataMutex);
      }
      if (!publishTelemetry(snapshot)) {
        bufferOfflineReading(snapshot);
        medicalClient.disconnect();
        facilityClient.disconnect();
      }
      publishBedStatus();
      publishSamplingStatus();
      publishHealthStatus();

      sumHeartRate += snapshot.heartRate;
      sumSpO2 += snapshot.spo2;
      sumBodyTemp += snapshot.bodyTemperature;
      sumRoomTemp += snapshot.roomTemperature;
      sumOxygen += snapshot.oxygenLevel;
      sumAQI += snapshot.airQualityIndex;
      summaryCount++;

      lastPublish = millis();
      if (lastSummary == 0) lastSummary = millis();

      if (millis() - lastSummary >= 15000 && summaryCount > 0) {
        char medSummary[220];
        snprintf(medSummary, sizeof(medSummary),
                 "{\"period_seconds\":15,\"average_heart_rate\":%.1f,\"average_spo2\":%.1f,"
                 "\"average_body_temperature\":%.2f}",
                 sumHeartRate / summaryCount, sumSpO2 / summaryCount, sumBodyTemp / summaryCount);

        char facSummary[220];
        snprintf(facSummary, sizeof(facSummary),
                 "{\"period_seconds\":15,\"average_room_temperature\":%.2f,"
                 "\"average_oxygen_level\":%.2f,\"average_aqi\":%.1f}",
                 sumRoomTemp / summaryCount, sumOxygen / summaryCount, sumAQI / summaryCount);

        resetWatchdog();
        medicalClient.publish(TB_TELEMETRY_TOPIC, medSummary);
        facilityClient.publish(TB_TELEMETRY_TOPIC, facSummary);

        lockSerial();
        Serial.println("Task 2: 15-second summaries published to Medical_Staff & Facility_Management");
        unlockSerial();

        sumHeartRate = sumSpO2 = sumBodyTemp = 0;
        sumRoomTemp = sumOxygen = sumAQI = 0;
        summaryCount = 0;
        lastSummary = millis();
      }
    }

    if (now - lastDosageStatus >= 2000) {
      publishDosageStatus();
      lastDosageStatus = millis();
    }

    resetWatchdog();
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void alertTask(void* parameter) {
  registerWatchdog("Alert Task");
  PatientData alertData;

  while (true) {
    if (xQueueReceive(alertQueue, &alertData, pdMS_TO_TICKS(500)) == pdTRUE) {
      lockSerial();
      Serial.printf("\n!!! PATIENT ALERT !!! HR:%d SpO2:%d BP:%d/%d Temp:%.2f C\n",
                    alertData.heartRate, alertData.spo2,
                    alertData.systolicBP, alertData.diastolicBP,
                    alertData.bodyTemperature);
      unlockSerial();

      if (!isMedicationCritical()) {
        if (xSemaphoreTake(buzzerMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
          if (!isMedicationCritical()) {
            tone(BUZZER_PIN, 2000);
            vTaskDelay(pdMS_TO_TICKS(150));
            noTone(BUZZER_PIN);
          }
          xSemaphoreGive(buzzerMutex);
        }
      }
    }
    resetWatchdog();
  }
}

void medicationTask(void* parameter) {
  registerWatchdog("Medication Task");

  unsigned long previousUpdate = millis();
  unsigned long lastBuzzerTime = 0, buzzerOffTime = 0;
  unsigned long lastLedToggle = 0, lastDosageLog = 0;
  bool criticalBuzzerActive = false, ledState = false;

  while (true) {
    unsigned long now = millis();
    float elapsedSeconds = (now - previousUpdate) / 1000.0;
    previousUpdate = now;
    if (elapsedSeconds > 1.0) elapsedSeconds = 1.0;

    if (xSemaphoreTake(dosageMutex, portMAX_DELAY) == pdTRUE) {
      float targetDosage = requestedDosage;
      if (requestedDosage > CRITICAL_DOSAGE && !criticalDosageConfirmed) {
        targetDosage = CRITICAL_DOSAGE;
      }

      if (targetDosage < appliedDosage) appliedDosage = targetDosage;
      else if (targetDosage > appliedDosage) {
        appliedDosage += DOSAGE_RAMP_PER_SECOND * elapsedSeconds;
        if (appliedDosage > targetDosage) appliedDosage = targetDosage;
      }
      updateDosageSafety();
      xSemaphoreGive(dosageMutex);
    }

    bool critical = isMedicationCritical();
    if (critical) {
      if (now - lastLedToggle >= 250) {
        ledState = !ledState;
        digitalWrite(RED_LED_PIN, ledState ? HIGH : LOW);
        lastLedToggle = now;
      }
    } else {
      ledState = false;
      digitalWrite(RED_LED_PIN, LOW);
      lastLedToggle = now;
    }

    if (criticalBuzzerActive && (now >= buzzerOffTime || !critical)) {
      noTone(BUZZER_PIN);
      criticalBuzzerActive = false;
      xSemaphoreGive(buzzerMutex);
    }

    if (critical && !criticalBuzzerActive && (now - lastBuzzerTime >= 1000)) {
      if (xSemaphoreTake(buzzerMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (isMedicationCritical()) {
          tone(BUZZER_PIN, 2500);
          buzzerOffTime = now + 150;
          criticalBuzzerActive = true;
          lastBuzzerTime = now;
        } else {
          xSemaphoreGive(buzzerMutex);
        }
      }
    }

    if (millis() - lastDosageLog >= 2000) {
      if (xSemaphoreTake(dosageMutex, portMAX_DELAY) == pdTRUE) {
        lockSerial();
        Serial.printf("\n[DOSAGE] Req: %.2f | App: %.2f mg/hr | %s | Pend:%s Conf:%s\n",
                      requestedDosage, appliedDosage, getDosageSafetyText(dosageSafety),
                      criticalConfirmationPending ? "YES" : "NO",
                      criticalDosageConfirmed ? "YES" : "NO");
        unlockSerial();
        xSemaphoreGive(dosageMutex);
      }
      lastDosageLog = millis();
    }

    resetWatchdog();
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void bedTask(void* parameter) {
  registerWatchdog("Bed Task");
  unsigned long lastLog = 0;

  while (true) {
    handleSerialCommands();

    int hr = 0, spo2 = 100;
    if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      hr = patient.heartRate;
      spo2 = patient.spo2;
      xSemaphoreGive(dataMutex);
    }

    if (xSemaphoreTake(bedMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      if (currentBedMode == BED_MODE_AUTO) {
        if (spo2 < 85 || hr > 130) targetBedAngle = 90;
        else if (spo2 < 92)        targetBedAngle = 45;
        else                       targetBedAngle = 10;
      }

      int safeTarget = constrain(targetBedAngle, 0, 90);
      if (currentBedAngle < safeTarget) {
        currentBedAngle++;
        bedServo.write(currentBedAngle);
      } else if (currentBedAngle > safeTarget) {
        currentBedAngle--;
        bedServo.write(currentBedAngle);
      }

      if (millis() - lastLog >= 2000) {
        lastLog = millis();
        lockSerial();
        Serial.printf("[BED] Current: %d deg | Target: %d deg | Mode: %s\n",
                      currentBedAngle, safeTarget, getBedModeName(currentBedMode));
        unlockSerial();
      }
      xSemaphoreGive(bedMutex);
    }

    resetWatchdog();
    vTaskDelay(pdMS_TO_TICKS(60));
  }
}

// ==================================================
// SETUP & LOOP
// ==================================================

void setup() {
  Serial.begin(115200);
  randomSeed(micros());
  Serial.println("\nPATIENT MONITORING SYSTEM");

  pinMode(RED_LED_PIN, OUTPUT);
  digitalWrite(RED_LED_PIN, LOW);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(PIR_PIN, INPUT);
  analogReadResolution(12);

  dht.begin();
  bodySensor.begin();
  bodySensor.setWaitForConversion(false);
  bodySensor.requestTemperatures();

  bedServo.setPeriodHertz(50);
  bedServo.attach(BED_SERVO_PIN, 500, 2400);
  bedServo.write(currentBedAngle);

  initializeOLED();

  WiFi.mode(WIFI_STA);

  // Configure Medical_Staff client (telemetry + RPC)
  medicalClient.setServer(TB_SERVER, TB_PORT);
  medicalClient.setCallback(mqttCallback);
  medicalClient.setKeepAlive(30);
  medicalClient.setSocketTimeout(2);
  medicalClient.setBufferSize(512);

  // Configure Facility_Management client (telemetry only)
  facilityClient.setServer(TB_SERVER, TB_PORT);
  facilityClient.setKeepAlive(30);
  facilityClient.setSocketTimeout(2);
  facilityClient.setBufferSize(512);

  dataMutex     = xSemaphoreCreateMutex();
  oledMutex     = xSemaphoreCreateMutex();
  serialMutex   = xSemaphoreCreateMutex();
  dosageMutex   = xSemaphoreCreateMutex();
  buzzerMutex   = xSemaphoreCreateMutex();
  bedMutex      = xSemaphoreCreateMutex();
  samplingMutex = xSemaphoreCreateMutex();
  healthMutex   = xSemaphoreCreateMutex();

  sensorUpdateSemaphore = xSemaphoreCreateBinary();
  alertQueue    = xQueueCreate(5, sizeof(PatientData));
  samplingQueue = xQueueCreate(5, sizeof(SamplingCommand));
  offlineQueue  = xQueueCreate(OFFLINE_BUFFER_SIZE, sizeof(OfflineRecord));

  if (!dataMutex || !oledMutex || !serialMutex || !dosageMutex ||
      !buzzerMutex || !bedMutex || !samplingMutex || !healthMutex ||
      !sensorUpdateSemaphore || !alertQueue || !samplingQueue || !offlineQueue) {
    Serial.println("FreeRTOS object creation failed!");
    while (true) delay(1000);
  }

  initializeWatchdog();
  connectWiFi();

  xTaskCreate(sensorTask,     "Sensor Task",     4096, NULL, 2, NULL);
  xTaskCreate(bpTask,         "BP Task",         3072, NULL, 2, NULL);
  xTaskCreate(ecgTask,        "ECG Task",        3072, NULL, 2, NULL);
  xTaskCreate(displayTask,    "OLED Task",       4096, NULL, 1, NULL);
  xTaskCreate(mqttTask,       "MQTT Task",       6144, NULL, 2, NULL);
  xTaskCreate(alertTask,      "Alert Task",      3072, NULL, 3, NULL);
  xTaskCreate(medicationTask, "Medication Task", 4096, NULL, 2, NULL);
  xTaskCreate(bedTask,        "Bed Task",        3072, NULL, 2, NULL);

  Serial.println("All eight tasks started)");
}

void loop() {
  delay(1000);
}
