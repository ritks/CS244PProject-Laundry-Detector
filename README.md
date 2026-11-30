# Laundromation: washer/dryer cycle detector (CS244P, Team T03)

One real sensor value (MPU-6050 vibration, in g) travels the whole path and appears on the dashboard.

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
- `state`: RUNNING if `vib_rms_g >= 0.02` (a **placeholder** until we log a real cycle), otherwise IDLE.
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

## Not in the slice yet (next)
- 5-minute idle window giving a single DONE event, plus buzzer and phone notification
- NTP timestamps (`ts`), ATECC608A signatures (`sig`), and verifying signatures server-side
- Buffering events while offline, persistent history (the chart only keeps 1 h, in Node-RED memory)
- Duty-cycling and sleep for the power budget
