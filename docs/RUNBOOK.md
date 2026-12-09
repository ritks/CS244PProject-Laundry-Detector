# Runbook

How to set the system up from nothing, keep it running, and what to do when something alerts.

## 1. First-time setup (about 45 minutes)

### 1.1 Broker (EMQX Serverless, free)
1. Create an account at https://cloud-intl.emqx.com and create a **Serverless** deployment.
2. Note its **address** on the Overview page (e.g. `abc123de.ala.us-east-1.emqxsl.com`). The TLS
   port is 8883.
3. Access Control > Authentication: add two credentials, one for the device and one for Node-RED.
   Do not reuse a personal password.
4. Set the spend limit to $0 so the deployment stops instead of billing you.

### 1.2 Firmware
1. Install VS Code and the PlatformIO extension. Clone this repo and open the folder.
2. Wire the parts (see `docs/BOM.md` and the README wiring list). Plug the ESP32 in over USB.
3. PlatformIO: **Upload**, then **Monitor** (115200 baud).
4. A new board asks for: Wi-Fi SSID, Wi-Fi password, MQTT host (the EMQX address), MQTT username,
   MQTT password. It saves them in NVS and reboots.
5. Check: `PUB iot/T03/telemetry {...}` appears every 5 s. Type `VIB` (IDLE at rest) and `STATUS`.

To use a team ID other than T03, change `TEAM_ID` in `src/main.cpp` and `T03` in both MQTT-in nodes
of the flow.

### 1.3 Node-RED (the computer that stays on)
1. Install Node.js LTS, then `npm install -g --unsafe-perm node-red` and run `node-red`.
2. Open http://localhost:1880. Menu > Manage palette > Install: `@flowfuse/node-red-dashboard`.
3. Menu > Import > select `nodered/flows.json`.
4. Double-click the **telemetry** MQTT-in node, then the pencil next to the broker (named
   `HiveMQ Cloud` for historical reasons). Server = your EMQX address, port 8883, Use TLS ticked.
   Security tab: the Node-RED credential. Deploy.
5. Open http://localhost:1880/dashboard/laundry. The gauge should move within 5 s.
6. Logs appear in `<user folder>/laundromation-logs/`.
7. Windows only, so logging survives reboots: Task Scheduler > Create Task: "Run whether user is
   logged on or not", trigger **At startup**, action
   `C:\Users\<you>\AppData\Roaming\npm\node-red.cmd`, and **untick** "Stop the task if it runs
   longer than 3 days". Set the PC never to sleep.

### 1.4 Mounting
Tape the MPU-6050 flat and firmly to the top of the machine (it must move with the machine). Tape
down the breadboard and wires, away from the exhaust vent and door. Use a real 5 V wall charger
and a good cable (weak supplies cause `BROWNOUT` resets). Tap the machine and check the dashboard
shows RUNNING.

## 2. Normal operation
- The dashboard shows state, the vibration gauge, a 1-hour chart, last message and "missed N".
- Check `heap_min` in the last message once a day if you are investigating crashes.
- To analyze the logs:
  `python analysis/analyze_week.py --logs <user folder>/laundromation-logs --out analysis/week_report.txt`
  (rows from other firmware with a different schema are skipped with a warning; that is expected).

## 3. Alerts and what to do

| Alert / symptom | Likely cause | First check | Fix |
|---|---|---|---|
| Dashboard: "ALERT: device offline" | Power lost, Wi-Fi down, crash in progress | Wait 60 s: a crash comes back by itself in ~15 s. Then check the EMQX console: is the client connected? | Check the plug and charger. If Wi-Fi is down, the board keeps retrying and restarts itself after 10 min. |
| Back online, `reset` = `PANIC` | Firmware crash | Count PANICs per day in the CSV; look at `heap_min` | One every few days: note it. Several a day: connect the Serial Monitor to capture the backtrace. |
| `reset` = `TASK_WDT` | `loop()` hung > 60 s | Serial log, if attached | Report as a bug with the last serial lines. |
| `reset` = `SW:mqtt_dead` | Broker unreachable for 10 min | EMQX status page, deployment stopped (free quota used up?), credential changed? | Fix the broker side; the device recovers by itself. |
| `reset` = `BROWNOUT` | Supply voltage dipped | Charger and cable | Use a 5 V ≥ 1 A charger and a short, thick cable. |
| `reset` = `POWERON` | Someone unplugged it or power was cut | Ask the household | Re-seat and tape the cable. |
| `stale` warning but status still "online" | Device connected but not publishing, or Node-RED subscription broken | Serial `STATUS`; Node-RED debug tab | Restart Node-RED; if the device is stuck, power-cycle it. |
| Dashboard not loading at all | Node-RED down (PC rebooted, task stopped) | `events-*.csv` has a `nodered_start` line after each restart | Start Node-RED or run the scheduled task. Data published while it was down is lost. |
| State stuck at IDLE while the machine runs | Sensor came loose from the machine | Tap the board directly: does it go RUNNING? | Re-tape the sensor flat and firm. |
| `vib_rms_g` is `null` | MPU-6050 disconnected | `STATUS` shows `MPU-6050: MISSING` | Check SDA 21, SCL 22, 3V3, GND. |
| All devices offline at once | Broker or home internet down | EMQX status page, router | Nothing on the devices: they reconnect with backoff. |

## 4. Changing credentials
Type `PROVISION` in the Serial Monitor (works while running, or within 3 s of reset), enter the new
values. The board reboots. To rotate the EMQX password: change it in EMQX, then re-provision each
board and update Node-RED's broker node.

## 5. Decommissioning
Type `FORGET` before giving the board away or returning the kit. This erases Wi-Fi and broker
credentials from NVS. Delete the device's credential in EMQX.
