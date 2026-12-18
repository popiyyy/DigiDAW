# Mapping Pin Hardware — DigiDAW (ESP32 DevKit)

---

## 1. Ringkasan Mapping per Pin ESP32

| Pin ESP32 | Konstanta (`config.h`) | Komponen & Pin Tujuan | Mode / Keterangan |
| :--- | :--- | :--- | :--- |
| **3V3** | — | DHT22 (`VCC`), BH1750 (`VCC`) | Power 3.3V DC |
| **VIN (5V)** | — | LCD I2C 16x2 (`VCC`) | Power 5V DC (dari USB) |
| **GND** | — | Semua komponen (`GND` / `-`) + BH1750 (`ADDR`) + Push Button (kaki 2) | Ground bersama |
| **GPIO 18** | `DHT_PIN` | DHT22 (`DATA` / `OUT`) | Digital Input/Output *(pull-up 4.7kΩ–10kΩ ke 3V3 jika sensor 4-pin lepas)* |
| **GPIO 19** | `BUZZER_PIN` | Buzzer Aktif (`+`) | Digital Output (Active HIGH) |
| **GPIO 21** | `I2C_SDA_PIN` | BH1750 (`SDA`) **&** LCD I2C (`SDA`) | Bus I2C Data (paralel) |
| **GPIO 22** | `I2C_SCL_PIN` | BH1750 (`SCL`) **&** LCD I2C (`SCL`) | Bus I2C Clock (paralel) |
| **GPIO 26** | `BUTTON_PIN` | Push Button (kaki 1) | `INPUT_PULLUP` (ditekan = `LOW` ke GND) |
| **GPIO 27** | `LED_RED_PIN` | LED Merah (Anoda `+`) via Resistor 220Ω–330Ω | Digital Output (Active HIGH — indikator panas/alarm) |
| **GPIO 33** | `LED_GREEN_PIN` | LED Hijau (Anoda `+`) via Resistor 220Ω–330Ω | Digital Output (Active HIGH — indikator normal) |

---
## 2. Mapping Detail per Komponen

### Sensor DHT22
| Pin DHT22 | Pin ESP32 | Catatan |
| :--- | :--- | :--- |
| `VCC` | `3V3` | Daya 3.3V |
| `DATA` | `GPIO 18` | Data suhu & kelembapan |
| `GND` | `GND` | Ground |

### Sensor Cahaya BH1750 (I2C — `0x23`)
| Pin BH1750 | Pin ESP32 | Catatan |
| :--- | :--- | :--- |
| `VCC` | `3V3` | Daya 3.3V |
| `GND` | `GND` | Ground |
| `SDA` | `GPIO 21` | Paralel dengan LCD I2C |
| `SCL` | `GPIO 22` | Paralel dengan LCD I2C |
| `ADDR` | `GND` | Mengunci alamat I2C ke `0x23` |

### LCD I2C 16x2 (I2C — `0x27` / `0x3F`)
| Pin LCD I2C | Pin ESP32 | Catatan |
| :--- | :--- | :--- |
| `VCC` | `VIN (5V)` | Butuh 5V agar kontras & backlight jelas |
| `GND` | `GND` | Ground |
| `SDA` | `GPIO 21` | Paralel dengan BH1750 |
| `SCL` | `GPIO 22` | Paralel dengan BH1750 |

### Buzzer Aktif
| Pin Buzzer | Pin ESP32 | Catatan |
| :--- | :--- | :--- |
| `+` (Positif) | `GPIO 19` | Menyala saat `HIGH` |
| `-` (Negatif) | `GND` | Ground |

### Push Button (Mute Buzzer)
| Pin Button | Pin ESP32 | Catatan |
| :--- | :--- | :--- |
| Kaki 1 | `GPIO 26` | Menggunakan internal `INPUT_PULLUP` |
| Kaki 2 | `GND` | Tidak perlu resistor eksternal |

### LED Merah & LED Hijau
| Komponen | Kaki | Pin ESP32 | Catatan |
| :--- | :--- | :--- | :--- |
| **LED Merah** | Anoda (`+`, panjang) | `GPIO 27` | Pasang seri resistor **220Ω–330Ω** |
| **LED Merah** | Katoda (`-`, pendek) | `GND` | Ground |
| **LED Hijau** | Anoda (`+`, panjang) | `GPIO 33` | Pasang seri resistor **220Ω–330Ω** |
| **LED Hijau** | Katoda (`-`, pendek) | `GND` | Ground |

---

## 3. Alamat I2C yang Digunakan

| Perangkat | Alamat I2C | Keterangan |
| :--- | :---: | :--- |
| **BH1750** | `0x23` (fallback `0x5C`) | `ADDR` ke `GND` = `0x23` |
| **LCD I2C 16x2** | `0x27` (fallback `0x3F`) | Terdeteksi otomatis saat boot |
