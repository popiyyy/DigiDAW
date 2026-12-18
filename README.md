# DigiDAW (Digital Twin for Dynamic Ambient Workflow)

Sistem pemantauan iklim mikro ruangan (*indoor environment monitoring*) dan peringatan suhu berbasis mikrokontroler **ESP32** yang terintegrasi dengan tampilan lokal (**LCD I2C 16x2**, **LED indikator**, **Buzzer**, **Push Button mute**) serta representasi **Digital Twin 3D** interaktif berbasis Web (*Three.js*, *MQTT*, *Node-RED*, dan *InfluxDB*).

---

## Fitur Utama Sistem
### 1. Edge Node Mikrokontroler (ESP32)
- **FreeRTOS Dual-Core & Proteksi Mutex:** `sensorTask` berjalan periodik di Core 1 (`vTaskDelayUntil`, interval `2500 ms`), `mqttTask` di Core 0, dengan sinkronisasi data bersama melalui `SemaphoreHandle_t`.
- **Akuisisi Sensor & Edge Processing:**
  - Pembacaan suhu & kelembapan (**DHT22**, GPIO 18) serta intensitas cahaya (**BH1750**, I2C `0x23`).
  - *Ring buffer* 120 sampel (jendela 5 menit) untuk menghitung gradien suhu (`temp_trend_5m`) dan klasifikasi status termal (`ACTIVE_COOLING`, `COOL_STABLE`, `AMBIENT_STABLE`, `WARMING_TREND`, `SENSOR_ERROR`).
  - Klasifikasi pencahayaan (`DARK` < 20 lux, `DIM` 20–150 lux, `BRIGHT` > 150 lux).
- **Sistem Alarm 2 Tingkat + Histeresis (`0.5°C`):**
  - `NORMAL` (`< 28.0°C`): LED Hijau menyala, LED Merah & Buzzer mati.
  - `WARNING` (`>= 28.0°C`): LED Merah & Buzzer menyala (dapat di-mute dengan Push Button).
  - `CRITICAL` (`>= 32.0°C`): LED Merah & Buzzer otomatis menyala kembali (*auto un-mute*), dapat di-mute ulang dengan tombol.
- **External Interrupt & ISR:** Push Button mute (`GPIO 26`, `INPUT_PULLUP`) ditangani melalui *External Interrupt* tepi `FALLING` (`IRAM_ATTR` + debounce `50 ms` + `portMUX_TYPE`).
- **Tampilan Lokal LCD I2C 16x2:** Berbagi bus I2C (`GPIO 21` SDA, `GPIO 22` SCL, `100 kHz`) dengan BH1750, dilengkapi pemindai bus I2C otomatis dan deteksi alamat `0x27` (fallback `0x3F`).
- **Nonvolatile Memory (NVS `Preferences`):** Menyimpan ambang batas suhu (`temp_warn`, `temp_crit`) dan penghitung boot (`boot_cnt`) secara persisten pada namespace `digidaw_cfg`.
- **Task Watchdog Timer (`esp_task_wdt`):** Memantau `sensorTask` dengan timeout `10 detik` untuk pemulihan otomatis saat *hang*, dilengkapi pencatatan alasan reset (`esp_reset_reason()`).
- **UART Serial CLI (`115200 baud`):** Mendukung pembacaan/pengubahan konfigurasi NVS dan simulasi uji Watchdog secara langsung melalui Serial Monitor.

### 2. Backend & Web Digital Twin (Docker)
- Pengiriman telemetri real-time via **MQTT** (`digidaw/room1/telemetry`).
- Pipeline data & penyimpanan deret waktu menggunakan **Node-RED** dan **InfluxDB 2.7**.
- Visualisasi ruangan 3D interaktif, metrik real-time, dan grafik historis pada **Web-Twin (Three.js)**.

---

## Struktur Proyek

```text
digidaw-project/
├── docs/
│   ├── Wiring DigiDAW.png        # Diagram rangkaian / skematik sistem DigiDAW
│   └── 1.jpeg - 6.jpeg           # Dokumentasi foto perangkat keras yang telah dirakit
├── firmware/
│   ├── include/config.h          # Konfigurasi Wi-Fi, MQTT, pin GPIO, threshold, NVS, WDT
│   ├── src/main.cpp              # Source code utama firmware ESP32 (FreeRTOS)
│   ├── platformio.ini            # Konfigurasi board, platform, dan library PlatformIO
│   └── docs/
│       ├── PIN_MAPPING.md        # Tabel pemetaan pin ESP32 & alamat I2C
│       └── WIRING.md             # Panduan perkabelan, daftar komponen, & logika alarm
├── infra/
│   ├── mosquitto/                # Konfigurasi, data, dan log broker MQTT
│   ├── influxdb/                 # Konfigurasi InfluxDB
│   └── nodered/
│       └── flows.json            # Flow Node-RED (MQTT -> InfluxDB & endpoint REST)
├── web-twin/                     # Aplikasi frontend Digital Twin 3D (Three.js + Nginx)
├── docker-compose.yml            # Orkestrasi layanan backend & Web-Twin
└── .env.example                  # Template variabel environment Docker
```

---

## Spesifikasi Hardware & Pemetaan Pin

| Pin ESP32 | Konstanta (`config.h`) | Komponen | Keterangan |
| :--- | :--- | :--- | :--- |
| **3V3** | — | DHT22 (`VCC`), BH1750 (`VCC`) | Daya 3.3V DC |
| **VIN (5V)** | — | LCD I2C 16x2 (`VCC`) | Daya 5V DC |
| **GND** | — | Semua komponen (`GND`) + BH1750 (`ADDR`) | Ground bersama |
| **GPIO 18** | `DHT_PIN` | DHT22 (`DATA`) | Digital I/O |
| **GPIO 19** | `BUZZER_PIN` | Buzzer Aktif (`+`) | Digital Output (Active HIGH) |
| **GPIO 21** | `I2C_SDA_PIN` | BH1750 (`SDA`) & LCD I2C (`SDA`) | Bus I2C Data (paralel) |
| **GPIO 22** | `I2C_SCL_PIN` | BH1750 (`SCL`) & LCD I2C (`SCL`) | Bus I2C Clock (paralel) |
| **GPIO 26** | `BUTTON_PIN` | Push Button Mute | `INPUT_PULLUP` + External Interrupt (`FALLING`) |
| **GPIO 27** | `LED_RED_PIN` | LED Merah (`+`) via Resistor 220Ω–330Ω | Indikator `WARNING` / `CRITICAL` |
| **GPIO 33** | `LED_GREEN_PIN` | LED Hijau (`+`) via Resistor 220Ω–330Ω | Indikator `NORMAL` |

Detail pemetaan pin dan panduan perkabelan lengkap tersedia pada [firmware/docs/PIN_MAPPING.md](firmware/docs/PIN_MAPPING.md) dan [firmware/docs/WIRING.md](firmware/docs/WIRING.md).

---

## Diagram Rangkaian & Dokumentasi Perangkat Keras

### Diagram Rangkaian (Wiring Diagram)
![Diagram Rangkaian DigiDAW](docs/Wiring%20DigiDAW.png)

### Dokumentasi Perangkat Keras yang Telah Dirakit
| | |
| :---: | :---: |
| ![Dokumentasi Perangkat Keras 1](docs/1.jpeg) | ![Dokumentasi Perangkat Keras 2](docs/2.jpeg) |
| ![Dokumentasi Perangkat Keras 3](docs/3.jpeg) | ![Dokumentasi Perangkat Keras 4](docs/4.jpeg) |
| ![Dokumentasi Perangkat Keras 5](docs/5.jpeg) | ![Dokumentasi Perangkat Keras 6](docs/6.jpeg) |

---

## Platform, Board & Dependensi Firmware

Mengacu pada [firmware/platformio.ini](firmware/platformio.ini):

- **Platform:** `espressif32`
- **Board:** `esp32dev` (ESP32 DevKit V1)
- **Framework:** `arduino` (dengan FreeRTOS, NVS `Preferences`, dan `esp_task_wdt`)
- **Serial Monitor Baud Rate:** `115200`

### Library Dependensi
| Library | Versi | Fungsi |
| :--- | :--- | :--- |
| `adafruit/DHT sensor library` | `^1.4.6` | Akuisisi suhu & kelembapan DHT22 |
| `adafruit/Adafruit Unified Sensor` | `^1.1.14` | Dependensi inti sensor Adafruit |
| `claws/BH1750` | `^1.3.0` | Akuisisi intensitas cahaya (Lux) via I2C |
| `knolleary/PubSubClient` | `^2.8` | Klien MQTT untuk pengiriman telemetri |
| `bblanchon/ArduinoJson` | `^7.2.0` | Serialisasi payload telemetri JSON |
| `marcoschwartz/LiquidCrystal_I2C` | `^1.1.4` | Pengendalian layar LCD 16x2 via I2C |

---

## Panduan Kompilasi, Upload & Pengujian Firmware ESP32

### Prasyarat
- [VS Code](https://code.visualstudio.com/) + ekstensi **PlatformIO IDE** (atau **PlatformIO Core CLI**).
- Driver USB-to-Serial (CP2102 / CH340) sesuai board ESP32.

### 1. Konfigurasi Jaringan & Parameter
Buka [firmware/include/config.h](firmware/include/config.h), lalu sesuaikan:
1. `WIFI_SSID` dan `WIFI_PASSWORD` sesuai jaringan Wi-Fi/hotspot.
2. `MQTT_BROKER` ke alamat IP lokal komputer/server yang menjalankan Docker.
3. *(Opsional)* Nilai default `TEMP_WARN_THRESH` (`28.0f`), `TEMP_CRIT_THRESH` (`32.0f`), `TEMP_HYSTERESIS` (`0.5f`), dan `WDT_TIMEOUT_SEC` (`10`).

### 2. Build, Upload & Monitor (PlatformIO CLI)
```bash
cd firmware

# Kompilasi firmware
pio run

# Upload ke board ESP32
pio run --target upload

# Buka Serial Monitor (115200 baud)
pio device monitor --baud 115200
```
*(Alternatif: gunakan tombol **Build**, **Upload**, dan **Serial Monitor** pada toolbar PlatformIO di VS Code.)*

### 3. Perintah Serial CLI (`115200 baud`, akhiri dengan Newline)
| Perintah | Fungsi |
| :--- | :--- |
| `GET_CFG` | Menampilkan `bootCount`, threshold `WARN`/`CRIT` dari NVS, timeout WDT, dan alasan reset terakhir |
| `SET_WARN <val>` | Menyimpan ambang batas `WARNING` baru ke NVS secara permanen (contoh: `SET_WARN 27.5`) |
| `SET_CRIT <val>` | Menyimpan ambang batas `CRITICAL` baru ke NVS secara permanen (contoh: `SET_CRIT 31.0`) |
| `RESET_CFG` | Mengembalikan threshold NVS ke nilai default di `config.h` |
| `TEST_WDT` | Memicu simulasi *hang* pada `sensorTask` untuk menguji pemulihan otomatis Watchdog Timer |

### 4. Format Payload MQTT
Dipublikasikan ke topik `digidaw/room1/telemetry`:
```json
{
  "device_id": "esp32-digidaw-01",
  "seq": 142,
  "uptime_ms": 355000,
  "room_temp": 25.1,
  "room_rh": 61.8,
  "temp_trend_5m": -0.32,
  "thermal_state": "ACTIVE_COOLING",
  "light_lux": 224.0,
  "light_state": "BRIGHT",
  "alarm_state": "NORMAL",
  "buzzer_active": false
}
```

---

## Arsitektur Stack Layanan (Docker)

| Layanan | Image / Base | Port Host | Fungsi |
| :--- | :--- | :--- | :--- |
| **Mosquitto** | `eclipse-mosquitto:2` | `1883` (TCP)<br>`9001` (WS) | Broker MQTT untuk telemetri ESP32 dan WebSocket untuk Web-Twin |
| **InfluxDB** | `influxdb:2.7` | `8086` | Time-series database untuk pencatatan telemetri lingkungan |
| **Node-RED** | `nodered/node-red:latest` | `1880` | Pipeline data, integrasi broker MQTT ke InfluxDB, dan endpoint REST |
| **Web-Twin** | `nginx:alpine` | `8080` | Antarmuka visual 3D Three.js Digital Twin & dashboard metrik |

### Menjalankan Layanan Backend & Web-Twin

#### Prasyarat
- [Docker Engine & Docker Compose](https://docs.docker.com/get-docker/) terinstal dan berjalan.
- Port `1883`, `9001`, `8086`, `1880`, dan `8080` tersedia.

#### 1. Siapkan Environment & Jalankan Kontainer
```bash
# Salin konfigurasi environment
cp .env.example .env

# Jalankan seluruh kontainer
docker compose up -d --build
```

#### 2. Periksa Status Kontainer
```bash
docker compose ps
```
Pastikan 4 kontainer (`digidaw-mosquitto`, `digidaw-influxdb`, `digidaw-nodered`, `digidaw-web-twin`) berstatus `running` / `Up`.

#### 3. Akses Dashboard Layanan
- **Web Digital Twin:** [http://localhost:8080](http://localhost:8080)
- **Node-RED Editor:** [http://localhost:1880](http://localhost:1880)
- **InfluxDB UI:** [http://localhost:8086](http://localhost:8086)
- **Mosquitto Broker:**
  - TCP (ESP32 / Node-RED): `localhost:1883`
  - WebSocket (Browser): `ws://localhost:9001`

#### 4. Melihat Log & Menghentikan Layanan
```bash
# Melihat seluruh log
docker compose logs -f

# Menghentikan kontainer (data volume tetap tersimpan)
docker compose stop

# Menghentikan sekaligus menghapus kontainer
docker compose down

# Menghapus kontainer beserta volume data (reset total)
docker compose down -v
```
