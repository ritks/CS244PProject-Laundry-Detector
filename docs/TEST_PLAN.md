# Test plan

Hardware and serial tests use the PlatformIO Serial Monitor (115200 baud). "Dashboard" means
http://localhost:1880/dashboard/laundry. The **Result** column records what we observed. "Not run"
means we have no record of running that test.

## 1. Bench tests (run after every firmware change)

| ID | What it checks | How | Pass if | Result |
|---|---|---|---|---|
| B1 | Build | PlatformIO: Build | Compiles with no errors | Pass |
| B2 | Sensors found | Reset the board, read the boot log | `MPU-6050 OK at 0x68` and `BMP280 OK at 0x76` | Pass |
| B3 | Idle reading | Board still on a table, type `VIB` | `vib_rms_g` about 0.002-0.006, state IDLE | Pass (0.002-0.003 g) |
| B4 | Running reading | Tap or shake the board, type `VIB` | `vib_rms_g` ≥ 0.02, state RUNNING; OLED changes within 1 s | Pass |
| B5 | Provisioning | Type `PROVISION` within 3 s of reset, enter values | Values saved, passwords shown masked, board reboots and connects | Pass |
| B6 | Forget | Type `FORGET` | `Credentials erased from NVS.`, board asks for credentials on the next boot | Pass |
| B7 | Status | Type `STATUS` | Shows Wi-Fi, MQTT state, CA name, free heap, boot #, last reset | Pass |
| B8 | No secrets in Git | `git grep -n -i -E "password\|pass=\|ssid="` and look at the hits | No real credential in any tracked file | Pass |

## 2. End-to-end tests

| ID | What it checks | How | Pass if | Result |
|---|---|---|---|---|
| E1 | Vertical slice | Board running, dashboard open | Serial shows `PUB iot/T03/telemetry ...` every 5 s, and the gauge, state and chart update within 5 s | Pass (vertical slice check, Lab 5 section) |
| E2 | Sensor to dashboard | Shake the board for 5 s | Dashboard state turns RUNNING and the chart spikes within one period | Pass |
| E3 | Offline alert (Last Will) | Unplug the board | Dashboard shows "ALERT: device offline" within ~30 s; `events-*.csv` gets `status,offline` and `stale` lines | Pass (Nov 28: last message 13:51:38, offline 13:52:06, stale 13:52:08) |
| E4 | Reconnect after power loss | Plug the board back in | First message has `seq` 1, `boot` + 1, `reset":"POWERON"`; dashboard shows "back online" | Pass (Nov 20, boots 4 and 5) |
| E5 | Broker certificate is checked | Type `CA WRONG` | Handshake fails with `TLS error -9984` and the device never connects; `CA GOOD` reconnects | Pass |
| E6 | Missed-message counter | Stop Node-RED for 60 s, start it again | Dashboard "missed" count goes up by about 12 | Observed by accident in the run (10 messages lost while Node-RED restarted) |

## 3. Fault-injection tests

| ID | What it checks | How | Pass if | Result |
|---|---|---|---|---|
| F1 | Wi-Fi drop | Turn the access point (or phone hotspot) off for 2 min, then on | Serial shows `Wi-Fi: connection lost`, then reconnects within ~20 s of the AP returning; no reboot | Not run |
| F2 | Broker unreachable for > 10 min | Change the EMQX credential's password or disable the deployment for 11 min | Board restarts once; next message has `reset":"SW:mqtt_dead"` | Not run |
| F3 | Loop hang | Temporary test build with `while (true) {}` behind a serial command | Board resets after 60 s; next message has `reset":"TASK_WDT"` | Not run |
| F4 | Crash recovery | Happened by itself during the run | Board back online in under 30 s with `reset":"PANIC"` | Pass (Nov 25 and Nov 27: 16.3 s and 15.1 s) |
| F5 | Missing sensor | Unplug the MPU-6050 SDA wire and reset | `vib_rms_g` is `null`, state UNKNOWN, everything else keeps working | Not run |

## 4. Reliability test (72 hours)

| ID | What it checks | How | Pass if | Result |
|---|---|---|---|---|
| R1 | 72-hour unattended run | Mount on the dryer, leave Node-RED logging, run `python analysis/analyze_week.py --logs data/laundromation-logs --labels analysis/family_log.csv` | ≥ 99% of expected messages received in the 72-hour window, every gap explained | Pass: 51,777 / 51,840 (99.878%), 3 gaps, all explained. The full 7.7-day run: 99.947% |
| R2 | Threshold against real cycles | Family writes down when they start the dryer; compare with detected sessions | Every noted load is detected, start within 2 min | Pass: 3/3 loads, steady run started within 0.3 min of the noted time |
| R3 | Memory leak | Run ≥ 48 h with the Nov 29 firmware, plot `heap_min` | `heap_min` levels off instead of falling | Not run (fields added after the run) |

## 5. Power

| ID | What it checks | How | Pass if | Result |
|---|---|---|---|---|
| P1 | Current draw | USB power meter between the 5 V wall charger and the board; let each state settle | Compare with the Progress Report budget (8.3 mA average) | Measured once: 162 mA boot, 109 mA steady (+5-10 mA per publish), 127 mA reconnecting. Fails the budget; see ADR 0008 |
