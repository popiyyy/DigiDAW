#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <DHT.h>
#include <BH1750.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include <Preferences.h>
#include <esp_idf_version.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include "config.h"

DHT dht(DHT_PIN, DHT_TYPE);
BH1750 lightMeter(BH1750_ADDR);
LiquidCrystal_I2C *lcd = nullptr;
bool lcdReady = false;
WiFiClient espClient;
PubSubClient mqttClient(espClient);
Preferences preferences;

// Parameter konfigurasi (NVS Preferences)
float tempWarnThresh = TEMP_WARN_THRESH;
float tempCritThresh = TEMP_CRIT_THRESH;
uint32_t bootCount = 0;

// Flag simulasi hang untuk pengujian Watchdog Timer via Serial
volatile bool simulateWdtHang = false;

float tempHistory[TREND_WINDOW_SAMPLES];
int historyCount = 0;
int historyIndex = 0;

enum AlarmLevel {
    ALARM_NORMAL = 0,
    ALARM_WARNING = 1,
    ALARM_CRITICAL = 2
};

AlarmLevel currentAlarm = ALARM_NORMAL;
bool warnMuted = false;
bool critMuted = false;
bool buzzerActive = false;

// External Interrupt & ISR untuk push button mute (GPIO 26)
portMUX_TYPE buttonMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool muteButtonPressed = false;
volatile TickType_t lastButtonIsrTick = 0;
volatile uint32_t buttonIsrCount = 0;

struct SensorPayload {
    float roomTemp;
    float roomRh;
    float tempTrend5m;
    String thermalState;
    float lightLux;
    String lightState;
    String alarmState;
    bool buzzerActive;
    uint32_t seqId;
    bool valid;
};

SensorPayload latestData;
SemaphoreHandle_t dataMutex;

const char* resetReasonToString(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_POWERON:   return "POWERON";
        case ESP_RST_SW:        return "SW_RESET";
        case ESP_RST_PANIC:     return "PANIC";
        case ESP_RST_INT_WDT:   return "INT_WDT (Interrupt Watchdog)";
        case ESP_RST_TASK_WDT:  return "TASK_WDT (Pemulihan Otomatis Watchdog)";
        case ESP_RST_WDT:       return "OTHER_WDT";
        case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
        case ESP_RST_BROWNOUT:  return "BROWNOUT";
        default:                return "UNKNOWN";
    }
}

// NONVOLATILE MEMORY
void loadConfigFromNVS() {
    if (!preferences.begin(NVS_NAMESPACE, false)) {
        Serial.println("[NVS] Gagal membuka namespace NVS, menggunakan nilai default.");
        return;
    }

    bootCount = preferences.getUInt("boot_cnt", 0) + 1;
    preferences.putUInt("boot_cnt", bootCount);

    if (!preferences.isKey("temp_warn") || !preferences.isKey("temp_crit")) {
        preferences.putFloat("temp_warn", TEMP_WARN_THRESH);
        preferences.putFloat("temp_crit", TEMP_CRIT_THRESH);
        tempWarnThresh = TEMP_WARN_THRESH;
        tempCritThresh = TEMP_CRIT_THRESH;
        Serial.println("[NVS] Inisialisasi pertama: menyimpan ambang batas suhu default ke NVS.");
    } else {
        float savedWarn = preferences.getFloat("temp_warn", TEMP_WARN_THRESH);
        float savedCrit = preferences.getFloat("temp_crit", TEMP_CRIT_THRESH);

        if (!isnan(savedWarn) && !isnan(savedCrit) &&
            savedWarn >= 0.0f && savedWarn <= 80.0f &&
            savedCrit <= 100.0f && savedCrit > (savedWarn + TEMP_HYSTERESIS)) {
            tempWarnThresh = savedWarn;
            tempCritThresh = savedCrit;
        } else {
            Serial.println("[NVS] Data ambang batas tidak valid, mengembalikan ke nilai default.");
            tempWarnThresh = TEMP_WARN_THRESH;
            tempCritThresh = TEMP_CRIT_THRESH;
            preferences.putFloat("temp_warn", tempWarnThresh);
            preferences.putFloat("temp_crit", tempCritThresh);
        }
    }

    preferences.end();
    Serial.printf("[NVS] Boot #%lu | Ambang suhu dimuat: WARN=%.1fC, CRIT=%.1fC\n",
                  (unsigned long)bootCount, tempWarnThresh, tempCritThresh);
}

bool saveThresholdsToNVS(float warnVal, float critVal) {
    if (isnan(warnVal) || isnan(critVal) ||
        warnVal < 0.0f || warnVal > 80.0f ||
        critVal > 100.0f || critVal <= (warnVal + TEMP_HYSTERESIS)) {
        Serial.printf("[NVS] Nilai tidak valid! Pastikan 0 <= WARN <= 80 dan CRIT > WARN + %.1fC.\n",
                      TEMP_HYSTERESIS);
        return false;
    }

    if (!preferences.begin(NVS_NAMESPACE, false)) {
        Serial.println("[NVS] Gagal membuka NVS untuk penyimpanan.");
        return false;
    }

    preferences.putFloat("temp_warn", warnVal);
    preferences.putFloat("temp_crit", critVal);
    preferences.end();

    if (dataMutex != nullptr && xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        tempWarnThresh = warnVal;
        tempCritThresh = critVal;
        xSemaphoreGive(dataMutex);
    } else {
        tempWarnThresh = warnVal;
        tempCritThresh = critVal;
    }

    Serial.printf("[NVS] Ambang suhu tersimpan permanen: WARN=%.1fC, CRIT=%.1fC\n",
                  warnVal, critVal);
    return true;
}

// WATCHDOG TIMER
void initWatchdog() {
#if ESP_IDF_VERSION_MAJOR >= 5
    esp_task_wdt_config_t wdtConfig = {
        .timeout_ms = WDT_TIMEOUT_SEC * 1000,
        .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
        .trigger_panic = true
    };
    esp_err_t err = esp_task_wdt_reconfigure(&wdtConfig);
    if (err == ESP_ERR_INVALID_STATE) {
        err = esp_task_wdt_init(&wdtConfig);
    }
    if (err == ESP_OK) {
        Serial.printf("[WDT] Task Watchdog Timer aktif (timeout: %d detik).\n", WDT_TIMEOUT_SEC);
    } else {
        Serial.printf("[WDT] Gagal mengkonfigurasi Task Watchdog (err=%d).\n", err);
    }
#else
    esp_task_wdt_init(WDT_TIMEOUT_SEC, true);
    Serial.printf("[WDT] Task Watchdog Timer aktif (timeout: %d detik).\n", WDT_TIMEOUT_SEC);
#endif
}

const char* alarmLevelToString(AlarmLevel level) {
    switch (level) {
        case ALARM_WARNING:  return "WARNING";
        case ALARM_CRITICAL: return "CRITICAL";
        default:             return "NORMAL";
    }
}

void applyAlarmOutputs() {
    if (currentAlarm == ALARM_NORMAL) {
        buzzerActive = false;
        digitalWrite(BUZZER_PIN, LOW);
        digitalWrite(LED_RED_PIN, LOW);
        digitalWrite(LED_GREEN_PIN, HIGH);
    } else if (currentAlarm == ALARM_WARNING) {
        buzzerActive = !warnMuted;
        digitalWrite(BUZZER_PIN, buzzerActive ? HIGH : LOW);
        digitalWrite(LED_RED_PIN, HIGH);
        digitalWrite(LED_GREEN_PIN, LOW);
    } else {
        buzzerActive = !critMuted;
        digitalWrite(BUZZER_PIN, buzzerActive ? HIGH : LOW);
        digitalWrite(LED_RED_PIN, HIGH);
        digitalWrite(LED_GREEN_PIN, LOW);
    }
}

void updateAlarmFromTemp(float temp, bool dhtValid) {
    if (!dhtValid) return;

    if (temp >= tempCritThresh) {
        if (currentAlarm != ALARM_CRITICAL) {
            currentAlarm = ALARM_CRITICAL;
            critMuted = false; 
            Serial.printf("[ALARM] SUHU TERLALU PANAS (%.2fC >= %.1fC)! Buzzer & LED Merah AKTIF.\n",
                          temp, tempCritThresh);
        }
    } else if (temp >= tempWarnThresh) {
        if (currentAlarm == ALARM_CRITICAL) {
            if (temp < (tempCritThresh - TEMP_HYSTERESIS)) {
                currentAlarm = ALARM_WARNING;
                critMuted = false;
                Serial.printf("[ALARM] Suhu turun ke level WARNING (%.2fC).\n", temp);
            }
        } else if (currentAlarm == ALARM_NORMAL) {
            currentAlarm = ALARM_WARNING;
            warnMuted = false;
            Serial.printf("[ALARM] SUHU PERINGATAN (%.2fC >= %.1fC)! Buzzer & LED Merah AKTIF.\n",
                          temp, tempWarnThresh);
        }
    } else {
        if (currentAlarm != ALARM_NORMAL && temp < (tempWarnThresh - TEMP_HYSTERESIS)) {
            currentAlarm = ALARM_NORMAL;
            warnMuted = false;
            critMuted = false;
            Serial.printf("[ALARM] Suhu kembali NORMAL (%.2fC). LED Hijau AKTIF.\n", temp);
        }
    }

    applyAlarmOutputs();
}

// ISR External Interrupt untuk tombol mute
void IRAM_ATTR onMuteButtonISR() {
    TickType_t now = xTaskGetTickCountFromISR();
    portENTER_CRITICAL_ISR(&buttonMux);
    if ((now - lastButtonIsrTick) >= pdMS_TO_TICKS(BUTTON_DEBOUNCE_MS)) {
        lastButtonIsrTick = now;
        muteButtonPressed = true;
        buttonIsrCount = buttonIsrCount + 1;
    }
    portEXIT_CRITICAL_ISR(&buttonMux);
}

void handleMuteButton() {
    bool pressed = false;
    uint32_t isrCountSnapshot = 0;

    portENTER_CRITICAL(&buttonMux);
    if (muteButtonPressed) {
        muteButtonPressed = false;
        pressed = true;
        isrCountSnapshot = buttonIsrCount;
    }
    portEXIT_CRITICAL(&buttonMux);

    if (!pressed) return;

    if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (currentAlarm == ALARM_WARNING && !warnMuted) {
            warnMuted = true;
            applyAlarmOutputs();
            latestData.buzzerActive = buzzerActive;
            Serial.printf("[ISR/BUTTON #%lu] Buzzer dinonaktifkan (mute) pada level WARNING.\n",
                          (unsigned long)isrCountSnapshot);
        } else if (currentAlarm == ALARM_CRITICAL && !critMuted) {
            critMuted = true;
            applyAlarmOutputs();
            latestData.buzzerActive = buzzerActive;
            Serial.printf("[ISR/BUTTON #%lu] Buzzer dinonaktifkan (mute) pada level CRITICAL.\n",
                          (unsigned long)isrCountSnapshot);
        } else {
            Serial.printf("[ISR/BUTTON #%lu] Tombol ditekan via External Interrupt (buzzer sudah nonaktif).\n",
                          (unsigned long)isrCountSnapshot);
        }
        xSemaphoreGive(dataMutex);
    }
}

void handleSerialCommands() {
    static String cmdBuf = "";
    while (Serial.available() > 0) {
        char c = (char)Serial.read();
        if (c == '\r') continue;
        if (c == '\n') {
            cmdBuf.trim();
            if (cmdBuf.length() > 0) {
                if (cmdBuf.equalsIgnoreCase("GET_CFG")) {
                    Serial.printf("[CFG] Boot #%lu | WARN=%.1fC | CRIT=%.1fC | WDT=%ds | Reset=%s\n",
                                  (unsigned long)bootCount, tempWarnThresh, tempCritThresh,
                                  WDT_TIMEOUT_SEC, resetReasonToString(esp_reset_reason()));
                } else if (cmdBuf.startsWith("SET_WARN ")) {
                    float val = cmdBuf.substring(9).toFloat();
                    saveThresholdsToNVS(val, tempCritThresh);
                } else if (cmdBuf.startsWith("SET_CRIT ")) {
                    float val = cmdBuf.substring(9).toFloat();
                    saveThresholdsToNVS(tempWarnThresh, val);
                } else if (cmdBuf.equalsIgnoreCase("RESET_CFG")) {
                    saveThresholdsToNVS(TEMP_WARN_THRESH, TEMP_CRIT_THRESH);
                } else if (cmdBuf.equalsIgnoreCase("TEST_WDT")) {
                    Serial.println("[CMD] Memicu simulasi hang pada sensorTask untuk pengujian Watchdog...");
                    simulateWdtHang = true;
                } else {
                    Serial.println("[CMD] Perintah tersedia: GET_CFG | SET_WARN <val> | SET_CRIT <val> | RESET_CFG | TEST_WDT");
                }
            }
            cmdBuf = "";
        } else if (cmdBuf.length() < 64) {
            cmdBuf += c;
        }
    }
}

void connectWiFi() {
    if (WiFi.status() == WL_CONNECTED) return;

    Serial.printf("\n[WiFi] Menghubungkan ke SSID: '%s'...\n", WIFI_SSID);

    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    int retry = 0;
    while (WiFi.status() != WL_CONNECTED && retry < 20) {
        vTaskDelay(pdMS_TO_TICKS(500));
        Serial.print(".");
        retry++;
    }

    if (WiFi.status() == WL_CONNECTED) {
        Serial.print("\n[WiFi] TERHUBUNG! IP ESP32: ");
        Serial.println(WiFi.localIP());
    } else {
        Serial.printf("\n[WiFi] Belum terhubung (Status: %d), mencoba lagi nanti...\n", WiFi.status());
    }
}

bool connectMQTT() {
    if (mqttClient.connected()) return true;
    espClient.setTimeout(2);
    Serial.printf("[MQTT] Menghubungkan ke broker (%s:%d)...", MQTT_BROKER, MQTT_PORT);
    if (mqttClient.connect(MQTT_CLIENT_ID)) {
        Serial.println(" Terhubung!");
        return true;
    } else {
        Serial.printf(" Gagal (rc=%d), akan coba lagi nanti.\n", mqttClient.state());
        return false;
    }
}

// RING BUFFER LOGIC & RULE-BASED FUSION
float updateAndComputeTrend(float currentTemp) {
    float oldestTemp = currentTemp;

    if (historyCount < TREND_WINDOW_SAMPLES) {
        if (historyCount > 0) {
            oldestTemp = tempHistory[0];
        }
        tempHistory[historyCount] = currentTemp;
        historyCount++;
    } else {
        oldestTemp = tempHistory[historyIndex];
        tempHistory[historyIndex] = currentTemp;
        historyIndex = (historyIndex + 1) % TREND_WINDOW_SAMPLES;
    }

    return currentTemp - oldestTemp;
}

String classifyThermalState(float temp, float trend5m, bool isValid) {
    if (!isValid) return "SENSOR_ERROR";
    if (trend5m <= COOLING_TREND_THRESH) return "ACTIVE_COOLING";
    if (trend5m >= WARMING_TREND_THRESH) return "WARMING_TREND";
    if (temp < COOL_STABLE_MAX_TEMP) return "COOL_STABLE";
    return "AMBIENT_STABLE";
}

String classifyLightState(float lux, bool isValid) {
    if (!isValid || lux < 0.0f) return "SENSOR_ERROR";
    if (lux < LUX_DARK_MAX) return "DARK";
    if (lux <= LUX_DIM_MAX) return "DIM";
    return "BRIGHT";
}

void updateLCDDisplay(float temp, float lux, bool dhtValid, bool luxValid, AlarmLevel alarm, bool isBuzzerOn) {
    if (!lcdReady || lcd == nullptr) return;

    char line1[LCD_COLS + 1];
    char line2[LCD_COLS + 1];

    // Baris 1: "DIGIDAW AKTIF"
    if (alarm == ALARM_CRITICAL) {
        snprintf(line1, sizeof(line1), "DIGIDAW AKTIF %s", isBuzzerOn ? "!!" : "M!");
    } else if (alarm == ALARM_WARNING) {
        snprintf(line1, sizeof(line1), "DIGIDAW AKTIF %s ", isBuzzerOn ? "!" : "M");
    } else {
        snprintf(line1, sizeof(line1), "DIGIDAW AKTIF   ");
    }

    // Baris 2: Suhu & Cahaya 
    char tempStr[8];
    char luxStr[8];

    if (dhtValid) {
        snprintf(tempStr, sizeof(tempStr), "%.1fC", temp);
    } else {
        snprintf(tempStr, sizeof(tempStr), "ERR");
    }

    if (luxValid) {
        if (lux >= 10000.0f) {
            snprintf(luxStr, sizeof(luxStr), "%.1fk", lux / 1000.0f);
        } else {
            snprintf(luxStr, sizeof(luxStr), "%.0flx", lux);
        }
    } else {
        snprintf(luxStr, sizeof(luxStr), "ERR");
    }

    snprintf(line2, sizeof(line2), "T:%-6.6sL:%-6.6s", tempStr, luxStr);

    lcd->setCursor(0, 0);
    lcd->print(line1);
    lcd->setCursor(0, 1);
    lcd->print(line2);
}

// TASK 1: SENSOR ACQUISITION & EDGE PROCESSING
void sensorTask(void *pvParameters) {
    uint32_t sequenceCounter = 0;
    Serial.println("[SENSOR] Task sensor dimulai...");

    vTaskDelay(pdMS_TO_TICKS(2000));

    // Daftarkan sensorTask ke ESP32 Task Watchdog Timer
    if (esp_task_wdt_add(NULL) == ESP_OK) {
        Serial.println("[WDT] sensorTask terdaftar pada Task Watchdog Timer.");
    } else {
        Serial.println("[WDT] PERINGATAN: Gagal mendaftarkan sensorTask ke Watchdog!");
    }

    for (;;) {
        TickType_t xLastWakeTime = xTaskGetTickCount();

        if (simulateWdtHang) {
            Serial.println("[WDT] Simulasi hang pada sensorTask aktif! Menunggu reset otomatis Watchdog...");
            for (;;) {
                // Sengaja tidak memanggil esp_task_wdt_reset() untuk menguji pemulihan otomatis
            }
        }

        // Reset (feed) Task Watchdog Timer setiap siklus pembacaan
        esp_task_wdt_reset();

        float rh = dht.readHumidity();
        float temp = dht.readTemperature();
        float lux = lightMeter.readLightLevel();

        if (isnan(temp) || isnan(rh)) {
            vTaskDelay(pdMS_TO_TICKS(250));
            rh = dht.readHumidity();
            temp = dht.readTemperature();
        }

        bool dhtValid = !isnan(temp) && !isnan(rh);
        bool luxValid = (lux >= 0.0f);

        float trend5m = 0.0f;
        if (dhtValid) {
            trend5m = updateAndComputeTrend(temp);
        }

        String tState = classifyThermalState(temp, trend5m, dhtValid);
        String lState = classifyLightState(lux, luxValid);
        sequenceCounter++;

        AlarmLevel alarmSnapshot = ALARM_NORMAL;
        bool buzzerSnapshot = false;

        if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            updateAlarmFromTemp(temp, dhtValid);
            alarmSnapshot = currentAlarm;
            buzzerSnapshot = buzzerActive;

            latestData.roomTemp     = dhtValid ? round(temp * 100.0f) / 100.0f : -999.0f;
            latestData.roomRh       = dhtValid ? round(rh * 100.0f) / 100.0f : -999.0f;
            latestData.tempTrend5m  = dhtValid ? round(trend5m * 100.0f) / 100.0f : 0.0f;
            latestData.thermalState = tState;
            latestData.lightLux     = luxValid ? round(lux * 10.0f) / 10.0f : -1.0f;
            latestData.lightState   = lState;
            latestData.alarmState   = alarmLevelToString(alarmSnapshot);
            latestData.buzzerActive = buzzerSnapshot;
            latestData.seqId        = sequenceCounter;
            latestData.valid        = (dhtValid && luxValid);
            xSemaphoreGive(dataMutex);
        }

        updateLCDDisplay(temp, lux, dhtValid, luxValid, alarmSnapshot, buzzerSnapshot);

        Serial.printf("[SENSOR #%lu] T=%.2fC | RH=%.1f%% | dT_5m=%.2fC (%s) | Lux=%.1f (%s) | Alarm=%s | Buzzer=%s\n",
                      sequenceCounter,
                      dhtValid ? temp : -999.0f,
                      dhtValid ? rh : -999.0f,
                      trend5m, tState.c_str(),
                      luxValid ? lux : -1.0f,
                      lState.c_str(),
                      alarmLevelToString(alarmSnapshot),
                      buzzerSnapshot ? "ON" : "OFF");

        vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(SAMPLE_INTERVAL_MS));
    }
}

// TASK 2: WI-FI TELEMETRY & MQTT PUBLISH
void mqttTask(void *pvParameters) {
    uint32_t lastPublishedSeq = 0;

    for (;;) {
        connectWiFi();

        if (WiFi.status() != WL_CONNECTED) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        if (!mqttClient.connected()) {
            connectMQTT();
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }
        mqttClient.loop();

        SensorPayload snapshot;
        bool hasNewData = false;

        if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            if (latestData.seqId != lastPublishedSeq) {
                snapshot = latestData;
                lastPublishedSeq = latestData.seqId;
                hasNewData = true;
            }
            xSemaphoreGive(dataMutex);
        }

        if (hasNewData) {
            JsonDocument doc;
            doc["device_id"]     = MQTT_CLIENT_ID;
            doc["seq"]           = snapshot.seqId;
            doc["uptime_ms"]     = millis();
            doc["room_temp"]     = snapshot.roomTemp;
            doc["room_rh"]       = snapshot.roomRh;
            doc["temp_trend_5m"] = snapshot.tempTrend5m;
            doc["thermal_state"] = snapshot.thermalState;
            doc["light_lux"]     = snapshot.lightLux;
            doc["light_state"]   = snapshot.lightState;
            doc["alarm_state"]   = snapshot.alarmState;
            doc["buzzer_active"] = snapshot.buzzerActive;

            char jsonBuffer[384];
            serializeJson(doc, jsonBuffer);

            if (mqttClient.publish(MQTT_TOPIC_PUB, jsonBuffer)) {
                Serial.printf("[MQTT] Published -> %s\n", jsonBuffer);
            } else {
                Serial.println("[MQTT] Gagal mengirim payload!");
            }
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

bool checkI2CAddress(uint8_t addr) {
    Wire.beginTransmission(addr);
    return (Wire.endTransmission() == 0);
}

void scanI2CDevices() {
    Serial.println("[I2C] Memindai bus I2C (SDA=21, SCL=22)...");
    byte count = 0;
    for (byte addr = 1; addr < 127; addr++) {
        if (checkI2CAddress(addr)) {
            Serial.printf("[I2C] Ditemukan perangkat pada alamat 0x%02X!\n", addr);
            count++;
        }
    }
    if (count == 0) {
        Serial.println("[I2C] PERINGATAN: Tidak ada perangkat I2C yang merespons!");
    }
}

void initLCD() {
    uint8_t detectedAddr = 0;
    if (checkI2CAddress(LCD_I2C_ADDR)) {
        detectedAddr = LCD_I2C_ADDR;
    } else if (checkI2CAddress(LCD_I2C_ALT_ADDR)) {
        detectedAddr = LCD_I2C_ALT_ADDR;
    }

    if (detectedAddr != 0) {
        lcd = new LiquidCrystal_I2C(detectedAddr, LCD_COLS, LCD_ROWS);
        lcd->init();
        lcd->backlight();
        lcd->clear();
        lcd->setCursor(0, 0);
        lcd->print("DIGIDAW AKTIF   ");
        lcd->setCursor(0, 1);
        lcd->print("Memulai sensor..");
        lcdReady = true;
        Serial.printf("[INIT] LCD I2C 16x2 siap pada alamat 0x%02X.\n", detectedAddr);
    } else {
        Serial.printf("[WARN] LCD I2C tidak ditemukan pada 0x%02X atau 0x%02X! Periksa koneksi I2C.\n",
                      LCD_I2C_ADDR, LCD_I2C_ALT_ADDR);
    }
}

void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.println("\n=== DigiDAW Edge Node Booting ===");
    Serial.printf("[SYS] Alasan reset terakhir: %s\n", resetReasonToString(esp_reset_reason()));

    // Muat parameter konfigurasi persisten dari NVS Preferences
    loadConfigFromNVS();

    // Konfigurasi ESP32 Task Watchdog Timer
    initWatchdog();

    // Inisialisasi GPIO aktuator, indikator, dan tombol dengan External Interrupt (FALLING)
    pinMode(BUZZER_PIN, OUTPUT);
    pinMode(LED_RED_PIN, OUTPUT);
    pinMode(LED_GREEN_PIN, OUTPUT);
    pinMode(BUTTON_PIN, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), onMuteButtonISR, FALLING);
    Serial.printf("[ISR] External Interrupt aktif pada GPIO %d (FALLING edge).\n", BUTTON_PIN);
    applyAlarmOutputs(); // Kondisi awal normal: LED Hijau menyala, LED Merah & Buzzer mati

    dht.begin();
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);
    Wire.setClock(100000);
    delay(100);

    scanI2CDevices();

    if (lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE, 0x23, &Wire)) {
        Serial.println("[INIT] BH1750 siap pada alamat 0x23.");
    } else if (lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE, 0x5C, &Wire)) {
        Serial.println("[INIT] BH1750 siap pada alamat 0x5C.");
    } else {
        Serial.println("[ERROR] BH1750 tidak merespons perintah konfigurasi I2C!");
    }

    initLCD();

    mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
    mqttClient.setBufferSize(512);
    mqttClient.setSocketTimeout(3);

    dataMutex = xSemaphoreCreateMutex();
    latestData.seqId = 0;
    latestData.alarmState = "NORMAL";
    latestData.buzzerActive = false;

    xTaskCreatePinnedToCore(sensorTask, "SensorTask", 4096, NULL, 2, NULL, 1);
    xTaskCreatePinnedToCore(mqttTask,   "MqttTask",   4096, NULL, 1, NULL, 0);
}

void loop() {
    handleMuteButton();
    handleSerialCommands();
    vTaskDelay(pdMS_TO_TICKS(20));
}
