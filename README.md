# Laundromation: washer/dryer cycle detector (CS244P, Team T03)

A vibration sensor taped to a dryer tells you whether the dryer is running. An ESP32 reads an
MPU-6050 accelerometer at 100 Hz, turns it into one vibration number (in g) every 5 s, decides
RUNNING or IDLE, and publishes it over Wi-Fi (MQTT over TLS) to a cloud broker. A Node-RED dashboard
shows it live and logs everything to CSV. It ran unattended on a real home dryer for 7.7 days
(Nov 20-28 2026), received 99.95% of expected messages, and recovered from every reboot by itself.

![Architecture](docs/img/architecture.png)

## Handoff package
| Document | What it is for |
|---|---|
| This README | What it is, wiring, quick start, message format |
| [docs/RUNBOOK.md](docs/RUNBOOK.md) | Full setup from nothing (EMQX, firmware, Node-RED), operation, what to do for each alert |
| [docs/TEST_PLAN.md](docs/TEST_PLAN.md) | Bench, end-to-end, fault-injection, reliability and power tests, with our results |
| [docs/BOM.md](docs/BOM.md) | Bill of materials (prototype and 1,000-unit estimate) and wiring table |
| [docs/adr/](docs/adr/README.md) | Architecture decision records: why Wi-Fi/MQTT/TLS, the vibration metric, NVS credentials, etc. |
| [analysis/](analysis/) | `analyze_week.py` and the reliability report it produced (`week_report.txt`) |
| [data/laundromation-logs/](data/laundromation-logs/) | Raw CSV logs from the reliability run |

**You need:** an ESP32 DevKit V1, an MPU-6050 (BMP280 and SPI OLED optional), VS Code with
PlatformIO, Node.js + Node-RED, and a free EMQX Serverless deployment. Python 3 (standard library
only) for the analysis script.

```
MPU-6050 --I2C--> ESP32 --Wi-Fi/TLS/MQTT:8883--> EMQX Serverless --> Node-RED dashboard
 (accel)          vib RMS + RUNNING/IDLE          iot/T03/telemetry    gauge, state, history chart,
                  OLED shows the same value       iot/T03/status (LWT) offline alert
```

Built on the Lab 5 starter. Provisioning, Last Will and reconnect backoff are unchanged. The broker's
TLS certificate is verified against EMQX's DigiCert roots (`include/iot_ca_certs.h`, ported from Lab 6).
The original lab files are in [reference/](reference/).

## Wiring
- MPU-6050: VCC to 3V3, GND, SDA to GPIO 21, SCL to GPIO 22 (address 0x68)
- BMP280 (optional backup value `temp_c`): same I2C bus, address 0x76
- SPI OLED: CS 5, DC 16, RES 17 (same as the labs)

## Run it
Short version below. The [runbook](docs/RUNBOOK.md) has every step, including creating the EMQX
deployment and its two credentials (one for the device, one for Node-RED).

0. **Broker:** create a free EMQX Serverless deployment and note its address (`xxxx.emqxsl.com`).
1. **Firmware:** open in VS Code + PlatformIO, then Upload and open the Serial Monitor (115200).
   A board already provisioned in Lab 5 keeps its Wi-Fi and broker credentials (same NVS namespace).
   Otherwise type them when prompted. They are stored in NVS flash, never in the repo.
2. **Check the sensor:** type `VIB` in the Serial Monitor. At rest it should show IDLE (about 0.003 g).
   Tap the bench and it should show RUNNING (above 0.02 g).
3. **Node-RED:** import [nodered/flows.json](nodered/flows.json). Open the broker node (still named
   `HiveMQ Cloud`) and set your EMQX host, port 8883 with TLS, username and password. Deploy, then open
   http://localhost:1880/dashboard/laundry
   (needs `@flowfuse/node-red-dashboard`, the same as Lab 5).

## Bench demo script (about 1 minute)
1. Show the Serial Monitor: `PUB iot/T03/telemetry {"v":1,...,"vib_rms_g":0.0031,...}` every 5 s.
2. Show the dashboard: the gauge reads about 0.003 g and the state is **IDLE**.
3. Tap or shake the board for ~5 s. The OLED changes immediately; within 5 s the dashboard gauge
   jumps, the state turns **RUNNING**, and the chart spikes.
4. Bonus: unplug the ESP32. About 20 s later the broker publishes the Last Will and the dashboard
   shows "ALERT: device offline".

## Message (schema v1)
```json
{"v":1,"dev":"iot-T03-A1B2C3D4","seq":42,"state":"IDLE","vib_rms_g":0.0031,"vib_peak_g":0.0120,
 "samples":500,"temp_c":22.41,"rssi":-58,"uptime_s":210,"boot":3,"reset":"POWERON",
 "heap":201544,"heap_min":187320}
```
- `vib_rms_g`: standard deviation of |a| over the 5 s window (100 Hz). Using the magnitude
  removes gravity and does not depend on how the board is mounted.
- `vib_peak_g`: the largest swing of |a| from the window mean.
- `state`: RUNNING if `vib_rms_g >= 0.02`, otherwise IDLE. Checked on the real dryer: idle is
  about 0.002 g, a running dryer about 0.04 g ([ADR 0003](docs/adr/0003-vibration-metric.md)).
- `boot`: how many times the board has started (kept in NVS). `reset`: why the last restart
  happened (`POWERON`, `TASK_WDT`, `BROWNOUT`, `PANIC`, `SW:mqtt_dead`, ...).
- `heap` / `heap_min`: free heap now and the lowest since boot, in bytes. Added after the 72-hour run
  to investigate its two `PANIC` resets (a `heap_min` that keeps falling points at a leak). The 72-hour
  logs predate these fields.
- `null` means the sensor is missing. `seq` gaps are counted on the dashboard ("missed N").

## Serial commands
At startup (3 s window): `PROVISION`, `FORGET`. While running: `HELP`, `STATUS`, `PUB`, `VIB`,
`CA GOOD`, `CA WRONG`, `PROVISION`, `FORGET`. `CA WRONG` reconnects with a root that did not sign our
broker; the handshake must fail with `TLS error -9984` (X509 verification failed) before the password
is sent. `CA GOOD` restores the real root (so does any reboot). Type `FORGET` before you return the kit.

## Unattended run (72-hour reliability test)
- **Self-healing firmware.** A task watchdog resets the board if `loop()` stalls for 60 s. If the
  broker is unreachable for 10 minutes, the board restarts itself. Every message carries `boot`
  and `reset`, so each gap in the data can be traced to a cause.
- **Logging.** Node-RED appends every message to
  `<user folder>/laundromation-logs/telemetry-YYYY-MM-DD.csv`, stamped with the receive time.
  Online/offline changes, Node-RED restarts and stale-data warnings (no message for 30 s) go to
  `events-YYYY-MM-DD.csv`. The broker does not store telemetry, so the logging computer must
  stay on.

- **Results:** see [analysis/week_report.txt](analysis/week_report.txt). To rerun it on the logs
  in this repo: `python analysis/analyze_week.py --logs data/laundromation-logs --labels analysis/family_log.csv`
  (the last day also contains a few rows from later lab firmware with a different format; the
  script skips them with a warning).

## Power (measured)
USB power meter between the 5 V wall charger and the board: 162 mA (0.81 W) while booting,
109 mA (0.52 W) steady, +5-10 mA per publish, 127 mA (0.64 W) while reconnecting to Wi-Fi. The
firmware never sleeps, so this is 13 times the 8.3 mA in our power budget. See
[ADR 0008](docs/adr/0008-always-on-5s-publishing.md).

## Not done (planned)
- 5-minute idle window giving a single DONE event, plus buzzer and phone notification
  (the analysis script already replays this rule on the logged data)
- NTP timestamps (`ts`), ATECC608A signatures (`sig`), and verifying signatures server-side
- Buffering events while offline, persistent history (the chart only keeps 1 h, in Node-RED memory)
- Duty-cycling and sleep for the power budget
