#ifndef CONFIG_H
#define CONFIG_H

// KONFIGURASI JARINGAN WI-FI & MQTT
#define WIFI_SSID       "far"
#define WIFI_PASSWORD   "88888888"

#define MQTT_BROKER     "10.197.30.238"
#define MQTT_PORT       1883
#define MQTT_CLIENT_ID  "esp32-digidaw-01"
#define MQTT_TOPIC_PUB  "digidaw/room1/telemetry"

// MAPPING PIN HARDWARE (ESP32 DEVKIT)
#define DHT_PIN         18
#define DHT_TYPE        DHT22
#define I2C_SDA_PIN     21
#define I2C_SCL_PIN     22
#define BH1750_ADDR     0x23

// LCD I2C 16x2 (otomatis cek 0x27, fallback ke 0x3F)
#define LCD_I2C_ADDR    0x27
#define LCD_I2C_ALT_ADDR 0x3F
#define LCD_COLS        16
#define LCD_ROWS        2

// AKTUATOR, INDIKATOR & TOMBOL
#define BUZZER_PIN      19   
#define BUTTON_PIN      26   
#define LED_RED_PIN     27   
#define LED_GREEN_PIN   33   
#define BUTTON_DEBOUNCE_MS 50

// AMBANG BATAS ALARM SUHU DEFAULT (°C) 
// Disimpan di NVS Preferences
#define TEMP_WARN_THRESH   28.0f  // Tingkat 1: Buzzer nyala, bisa di-mute tombol
#define TEMP_CRIT_THRESH   32.0f  // Tingkat 2: Terlalu panas, buzzer nyala lagi
#define TEMP_HYSTERESIS     0.5f  // Histeresis agar alarm tidak berkedip di batas suhu

// NONVOLATILE MEMORY (NVS Preferences) & WATCHDOG TIMER
#define NVS_NAMESPACE      "digidaw_cfg"
#define WDT_TIMEOUT_SEC    10     // Timeout Task Watchdog Timer (detik) untuk sensorTask

// PARAMETER EDGE PROCESSING & THRESHOLD
#define SAMPLE_INTERVAL_MS    2500   
#define TREND_WINDOW_SAMPLES  120    

// Ambang batas gradien suhu 5 menit 
#define COOLING_TREND_THRESH -0.25f
#define WARMING_TREND_THRESH  0.20f
#define COOL_STABLE_MAX_TEMP 24.50f

// Ambang batas pencahayaan BH1750 
#define LUX_DARK_MAX         20.0f
#define LUX_DIM_MAX         150.0f

#endif