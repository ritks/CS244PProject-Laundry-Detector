# Bill of materials

## Prototype (what we built)

Prices are approximate single-unit hobby retail prices (US, late 2026). The course kit supplied
everything except the USB power meter, so our team's out-of-pocket cost was about $15.

| # | Part | Qty | Used for | Approx. unit price | Source |
|---|---|---|---|---|---|
| 1 | ESP32 DevKit V1 (ESP32-WROOM-32, CP2102 USB-serial) | 1 | Microcontroller, Wi-Fi | $8 | Course kit |
| 2 | MPU-6050 (GY-521 breakout), I²C 0x68 | 1 | Vibration sensor | $4 | Course kit |
| 3 | BMP280 breakout, I²C 0x76 | 1 | Temperature (backup value `temp_c`) | $3 | Course kit |
| 4 | 0.96" 128×64 SSD1306 SPI OLED | 1 | Local status display | $6 | Course kit |
| 5 | Solderless breadboard | 1 | Wiring | $3 | Course kit |
| 6 | Jumper wires (M-M) | ~12 | Wiring | $0.10 | Course kit |
| 7 | Micro-USB cable | 1 | Power and programming | $3 | Course kit |
| 8 | 5 V USB wall charger (≥ 1 A) | 1 | Power during the run | $5 | Household |
| 9 | Tape (electrical or gaffer) | — | Mount on the dryer | $2 | Household |
| 10 | USB power meter (inline, V/A/W) | 1 | Current measurement (test equipment) | $15 | Bought by the team |
| | **Total (device only, items 1-9)** | | | **≈ $35** | |

In the kit but not used by the final firmware: ATECC608A secure element, buzzer, servo, buttons,
LEDs, potentiometer, LoRa module.

### Wiring
| From | To |
|---|---|
| MPU-6050 VCC, GND, SDA, SCL | ESP32 3V3, GND, GPIO 21, GPIO 22 |
| BMP280 VCC, GND, SDA, SCL | Same I²C bus (3V3, GND, GPIO 21, GPIO 22) |
| OLED (SPI) CS, DC, RES, SCK, MOSI | GPIO 5, 16, 17, 18, 23 (plus 3V3, GND) |

## Product estimate at 1,000 units

Rough estimate to support the production readiness review. Not quoted by a supplier.

| Part | Approx. unit cost at 1k |
|---|---|
| ESP32-WROOM-32E module | $2.80 |
| Accelerometer (e.g. LIS3DH; MPU-6050 is end-of-life) | $0.60 |
| ATECC608A secure element (message signing) | $0.75 |
| Buzzer, 2 LEDs, button, passives | $0.60 |
| 3.3 V buck regulator (replaces the DevKit's linear regulator) | $0.40 |
| 2-layer PCB + assembly | $2.50 |
| Enclosure + adhesive mount | $1.50 |
| 5 V USB-C power adapter + cable | $2.50 |
| **Hardware total** | **≈ $11.65** |
| Cloud (EMQX Serverless pay-as-you-go, 5 s publishing, always connected) | ≈ $0.14 per device per month |

No OLED in the product (the phone and an LED replace it). That also saves about 10-20 mA.
