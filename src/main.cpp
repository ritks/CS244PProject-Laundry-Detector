#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include <Wire.h>
#include <Adafruit_BMP280.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include "iot_common.h"
#include "iot_display.h"
#include "iot_provision.h"
#include "iot_ca_certs.h"

// Laundromation: vertical slice (MVP).
// One real sensor value travels the whole path and shows up on the dashboard:
//
//   MPU-6050 (accel, g) --I2C--> ESP32 (vibration RMS + RUNNING/IDLE threshold)
//       --(Wi-Fi, TLS, MQTT, port 8883)--> EMQX Serverless --> Node-RED dashboard
//
// Built on the Lab 5 code: provisioning, Last Will and reconnect backoff are unchanged,
// so a board that was already provisioned in Lab 5 keeps its credentials (same NVS namespace).
// From Lab 6: the broker's TLS certificate is VERIFIED (setCACert), not just encrypted.
//
// Topics (same as Lab 5, so the existing EMQX credential/permissions still work):
//   iot/T03/telemetry  JSON, every PERIOD_MS, QoS 0, not retained
//   iot/T03/status     "online" / "offline", retained. "offline" is the Last Will.
//
// NOT in this slice yet (next steps): 5-minute idle window -> DONE event, buzzer, NTP
// timestamps, ATECC608A signatures, offline buffering.
//
// Serial commands at startup:  PROVISION (re-enter credentials), FORGET (erase them)
// Serial commands while running: HELP, STATUS, PUB, VIB, CA GOOD, CA WRONG, PROVISION, FORGET

// ---------------- Team settings (not secret) ----------------
#define TEAM_ID "T03"   // your team number from Canvas, e.g. "T07"

constexpr uint16_t MQTT_PORT        = 8883;    // MQTT over TLS
constexpr uint16_t MQTT_KEEPALIVE_S = 15;      // broker declares us dead after ~1.5 x this
constexpr uint32_t WIFI_RETRY_MS    = 20000;   // call WiFi.begin() again if still down
constexpr uint32_t BACKOFF_START_MS = 1000;    // first MQTT retry after 1 s ...
constexpr uint32_t BACKOFF_MAX_MS   = 30000;   // ... doubling up to 30 s

// Publish period: 5 s. Fast enough that tapping the sensor shows on the dashboard within a
// few seconds during the demo. (The product plan is state changes + a 5-minute heartbeat;
// 5 s is for the bench.) Offline detection does not depend on this: that is the keepalive.
constexpr uint32_t PERIOD_MS = 5000;

// Vibration sampling. Every SAMPLE_MS we read the accelerometer and add |a| to a window.
// At the end of a window: vib_rms_g = standard deviation of |a| (gravity removed),
//                         vib_peak_g = largest swing of |a| away from the window mean.
constexpr uint32_t SAMPLE_MS      = 10;      // 100 Hz
constexpr uint32_t LIVE_WINDOW_MS = 1000;    // short window for the OLED / VIB command
// PLACEHOLDER threshold until we log a real washer/dryer cycle. A still MPU-6050 reads
// roughly 0.002-0.006 g RMS; tapping the bench or a running machine is well above 0.02 g.
constexpr float VIB_RUNNING_G = 0.02f;

// Unattended-run self-healing (72-hour reliability test).
// - Watchdog: if loop() stops running for WDT_TIMEOUT_S (a hang anywhere), the chip resets.
//   Must be longer than the worst single blocking step (one TLS connect, capped below at 20 s).
// - If the broker has been unreachable for MQTT_DEAD_RESTART_MS, reboot as a last resort
//   (clears any stuck Wi-Fi/TLS state). Every reboot is visible on the server as `boot`+1
//   and a `reset` reason, so each gap in the data can be explained.
constexpr uint32_t WDT_TIMEOUT_S        = 60;
constexpr uint32_t TLS_HANDSHAKE_S      = 20;
constexpr uint32_t MQTT_DEAD_RESTART_MS = 10UL * 60UL * 1000UL;   // 10 min

// ---------------- Globals ----------------
struct Credentials {
  String wifiSsid, wifiPass;   // network
  String mqttHost;             // e.g. abc123.ala.us-east-1.emqxsl.com (no "mqtts://", no port)
  String mqttUser, mqttPass;   // broker credential (EMQX Access Control > Authentication)
};
Credentials creds;

Preferences prefs;
constexpr const char* NVS_NAMESPACE = "iot-lab5";   // max 15 characters

WiFiClientSecure net;          // TLS socket
PubSubClient mqtt(net);        // MQTT client running on top of the TLS socket

const String TOPIC_TELEMETRY = String("iot/") + TEAM_ID + "/telemetry";
const String TOPIC_STATUS    = String("iot/") + TEAM_ID + "/status";
String clientId;               // "iot-T03-<chip id>", unique per board

Adafruit_BMP280 bmp(&Wire);
bool bmpOk = false;    // BMP280 kept as a backup value (temp_c) in case the MPU is not wired
bool mpuOk = false;

uint32_t backoffMs   = BACKOFF_START_MS;
uint32_t lastMqttTry = 0;
uint32_t seqNo       = 0;      // message counter: gaps in seq = lost messages
uint32_t pubOk = 0, pubFail = 0, reconnects = 0;
uint32_t bootCount   = 0;      // persisted in NVS, +1 every boot
String   resetReason;          // why the last reset happened, e.g. "POWERON", "TASK_WDT", "SW:mqtt_dead"
uint32_t lastMqttUp  = 0;      // millis() when MQTT was last seen connected
bool     useWrongCa  = false;  // "CA WRONG" demo: verification must make the handshake fail.
                               // RAM only, so any reboot goes back to the real CA.

// ============================================================================================
// Reboot diagnostics
// ============================================================================================

const char* resetReasonText(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "POWERON";    // plugged in / power cut
    case ESP_RST_EXT:       return "EXT";
    case ESP_RST_SW:        return "SW";         // ESP.restart()
    case ESP_RST_PANIC:     return "PANIC";      // crash
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";   // loop() hung
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";   // supply sagged (weak USB adapter/cable)
    default:                return "OTHER";
  }
}

// Count boots and record why we reset. A software restart we caused ourselves leaves a note
// in NVS first ("rst_why"), so it can be told apart from PROVISION/FORGET or a crash.
void recordBoot() {
  prefs.begin(NVS_NAMESPACE, false);
  bootCount = prefs.getUInt("boots", 0) + 1;
  prefs.putUInt("boots", bootCount);
  resetReason = resetReasonText(esp_reset_reason());
  String why = prefs.getString("rst_why", "");
  if (why.length() > 0) {
    resetReason += ":" + why;
    prefs.remove("rst_why");
  }
  prefs.end();
  Serial.print("Boot #"); Serial.print(bootCount);
  Serial.print(", reset reason "); Serial.println(resetReason);
}

void restartWithReason(const char* why) {
  prefs.begin(NVS_NAMESPACE, false);
  prefs.putString("rst_why", why);
  prefs.end();
  Serial.print("Restarting: "); Serial.println(why);
  delay(100);
  ESP.restart();
}

// ============================================================================================
// Part B: credentials in NVS (Preferences)
// ============================================================================================

// Load credentials from NVS into `creds`. Returns true if the required ones are present.
bool loadCredentials() {
  // (Lab 5 TODO 1, done)
  prefs.begin(NVS_NAMESPACE, true);   // read-only
  creds.wifiSsid = prefs.getString("wifi_ssid", "");
  creds.wifiPass = prefs.getString("wifi_pass", "");
  creds.mqttHost = prefs.getString("mqtt_host", "");
  creds.mqttUser = prefs.getString("mqtt_user", "");
  creds.mqttPass = prefs.getString("mqtt_pass", "");
  prefs.end();
  // An open Wi-Fi network may have an empty password, so it is not required.
  return creds.wifiSsid.length() > 0 &&
         creds.mqttHost.length() > 0 &&
         creds.mqttUser.length() > 0;
}

// Write `creds` to NVS.
void saveCredentials() {
  // (Lab 5 TODO 2, done)
  prefs.begin(NVS_NAMESPACE, false);  // read-write
  prefs.putString("wifi_ssid", creds.wifiSsid);
  prefs.putString("wifi_pass", creds.wifiPass);
  prefs.putString("mqtt_host", creds.mqttHost);
  prefs.putString("mqtt_user", creds.mqttUser);
  prefs.putString("mqtt_pass", creds.mqttPass);
  prefs.end();
}

// Erase every key in our namespace (FORGET command). Given.
void forgetCredentials() {
  prefs.begin(NVS_NAMESPACE, false);
  prefs.clear();
  prefs.end();
  creds = Credentials();
  Serial.println("Credentials erased from NVS.");
}

void printCredentials() {
  Serial.print("  Wi-Fi SSID    : "); Serial.println(creds.wifiSsid);
  Serial.print("  Wi-Fi password: "); Serial.println(iotMasked(creds.wifiPass));
  Serial.print("  MQTT host     : "); Serial.println(creds.mqttHost);
  Serial.print("  MQTT username : "); Serial.println(creds.mqttUser);
  Serial.print("  MQTT password : "); Serial.println(iotMasked(creds.mqttPass));
}

// Ask for every value over Serial and save it. Blocking on purpose (setup / on request). Given.
void runProvisioning() {
  Serial.println();
  Serial.println("=== Provisioning ===");
  Serial.println("Values are stored in this board's NVS flash, never in your source code.");
  Serial.println("Type each value and press Enter.");
  do {
    creds.wifiSsid = iotAsk("Wi-Fi SSID:");
  } while (creds.wifiSsid.length() == 0);
  creds.wifiPass = iotAsk("Wi-Fi password (leave empty for an open network):");
  do {
    creds.mqttHost = iotCleanHost(iotAsk("MQTT host (EMQX address, e.g. abc123de.ala.us-east-1.emqxsl.com):"));
  } while (creds.mqttHost.length() == 0);
  do {
    creds.mqttUser = iotAsk("MQTT username:");
  } while (creds.mqttUser.length() == 0);
  creds.mqttPass = iotAsk("MQTT password:");

  saveCredentials();
  Serial.println("Saved to NVS:");
  printCredentials();
  Serial.println("Tip: type FORGET at startup to erase them (do this before you return the kit).");
}

// ============================================================================================
// Part C: MQTT over TLS
// ============================================================================================

void configureMqtt() {
  // Verify the broker (ported from Lab 6; replaces the Lab 5 setInsecure()). With a CA set,
  // mbedTLS checks that the broker's chain ends at one of the roots in iot_ca_certs.h AND that
  // the certificate name matches creds.mqttHost. If either check fails, the handshake is aborted
  // BEFORE the MQTT password is sent, so a fake hotspot/broker cannot collect it.
  // CA WRONG swaps in a real root that did not sign our broker, to prove the check happens.
  if (useWrongCa) {
    Serial.print("TLS: verifying the broker with the WRONG CA (");
    Serial.print(WRONG_CA_NAME);
    Serial.println("): expect a failure");
    net.setCACert(WRONG_CA_PEM);
  } else {
    Serial.print("TLS: verifying the broker with ");
    Serial.println(BROKER_CA_NAME);
    net.setCACert(BROKER_ROOT_CA_PEM);
  }
  net.setHandshakeTimeout(TLS_HANDSHAKE_S);   // default is 120 s, longer than the watchdog
  mqtt.setServer(creds.mqttHost.c_str(), MQTT_PORT);  // pointer kept: creds.mqttHost must not change
  mqtt.setKeepAlive(MQTT_KEEPALIVE_S);
  mqtt.setSocketTimeout(5);
  mqtt.setBufferSize(512);
}

const char* mqttStateText(int s) {
  switch (s) {
    case MQTT_CONNECTION_TIMEOUT:      return "-4 CONNECTION_TIMEOUT (no answer: host/port/firewall?)";
    case MQTT_CONNECTION_LOST:         return "-3 CONNECTION_LOST (network dropped)";
    case MQTT_CONNECT_FAILED:          return "-2 CONNECT_FAILED (TCP/TLS failed: host name? Wi-Fi blocks 8883?)";
    case MQTT_DISCONNECTED:            return "-1 DISCONNECTED";
    case MQTT_CONNECTED:               return "0 CONNECTED";
    case MQTT_CONNECT_BAD_PROTOCOL:    return "1 BAD_PROTOCOL";
    case MQTT_CONNECT_BAD_CLIENT_ID:   return "2 BAD_CLIENT_ID";
    case MQTT_CONNECT_UNAVAILABLE:     return "3 UNAVAILABLE (broker busy)";
    case MQTT_CONNECT_BAD_CREDENTIALS: return "4 BAD_CREDENTIALS (username/password)";
    case MQTT_CONNECT_UNAUTHORIZED:    return "5 UNAUTHORIZED (credential lacks permission)";
    default:                           return "unknown";
  }
}

// One connection attempt. Returns true when connected and "online" was published.
bool mqttConnect() {
  Serial.print("MQTT: connecting to ");
  Serial.print(creds.mqttHost);
  Serial.print(":");
  Serial.print(MQTT_PORT);
  Serial.print(" as ");
  Serial.println(clientId);

  // (Lab 5 TODO 4, done) connect WITH a Last Will (topic TOPIC_STATUS, QoS 1, retained, "offline").
  // If we vanish, the broker publishes the Will for us.
  if (!mqtt.connect(clientId.c_str(), creds.mqttUser.c_str(), creds.mqttPass.c_str(),
                    TOPIC_STATUS.c_str(), 1, true, "offline")) {
    // Why did TLS fail? With the wrong CA this prints an X509 verification error (-9984).
    char err[128];
    int code = net.lastError(err, sizeof err);
    if (code != 0) {
      Serial.print("TLS error ");
      Serial.print(code);
      Serial.print(": ");
      Serial.println(err);
    }
    return false;
  }
  // Announce that we are online. Retained, so a dashboard that starts later still sees it.
  mqtt.publish(TOPIC_STATUS.c_str(), "online", true);
  Serial.println("MQTT: connected over TLS, broker certificate verified; published \"online\" (retained)");
  return true;
}

// Called every pass of loop(). Never blocks for long, except inside one connect attempt.
void maintainWiFi() {
  static uint32_t lastBegin = 0;
  static bool started = false, wasUp = false;
  const bool up = (WiFi.status() == WL_CONNECTED);
  if (up && !wasUp) { Serial.print("Wi-Fi: connected, IP "); Serial.println(WiFi.localIP()); }
  if (!up && wasUp) Serial.println("Wi-Fi: connection lost");
  wasUp = up;
  if (!up && (!started || millis() - lastBegin >= WIFI_RETRY_MS)) {
    started = true;
    lastBegin = millis();
    Serial.print("Wi-Fi: connecting to ");
    Serial.println(creds.wifiSsid);
    WiFi.begin(creds.wifiSsid.c_str(), creds.wifiPass.c_str());
  }
}

void maintainMqtt() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;

  // (Lab 5 TODO 5, done) reconnect with exponential backoff + jitter. No delay(): just return and
  // let loop() come back around.
  if (millis() - lastMqttTry < backoffMs) return;
  lastMqttTry = millis();

  if (mqttConnect()) {
    Serial.println("MQTT: connected");
    backoffMs = BACKOFF_START_MS;
    reconnects++;
  } else {
    Serial.println(mqttStateText(mqtt.state()));
    // Double (capped at 30 s) and add jitter so many devices don't retry in lockstep
    // after a router reboot.
    backoffMs = min(backoffMs * 2, BACKOFF_MAX_MS) + (millis() % 500);
  }
}

// ============================================================================================
// MPU-6050 (raw registers over I2C, no extra library)
// ============================================================================================

constexpr uint8_t MPU_REG_PWR_MGMT_1 = 0x6B;   // write 0 to wake the chip (it boots asleep)
constexpr uint8_t MPU_REG_CONFIG     = 0x1A;   // digital low-pass filter
constexpr uint8_t MPU_REG_ACCEL_CFG  = 0x1C;   // full-scale range
constexpr uint8_t MPU_REG_ACCEL_X_H  = 0x3B;   // first of 6 bytes: X, Y, Z (big-endian int16)
constexpr uint8_t MPU_REG_WHO_AM_I   = 0x75;
constexpr float   MPU_LSB_PER_G      = 16384.0f;   // at +-2 g

bool mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(IoTPins::MPU6050_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool mpuInit() {
  if (!mpuWrite(MPU_REG_PWR_MGMT_1, 0x00)) return false;   // no ACK = not on the bus
  delay(50);
  mpuWrite(MPU_REG_ACCEL_CFG, 0x00);   // +-2 g: best resolution, a washer is far below 2 g
  mpuWrite(MPU_REG_CONFIG, 0x03);      // ~44 Hz low-pass: below our 50 Hz Nyquist at 100 Hz
  Wire.beginTransmission(IoTPins::MPU6050_ADDR);
  Wire.write(MPU_REG_WHO_AM_I);
  Wire.endTransmission(false);
  if (Wire.requestFrom(IoTPins::MPU6050_ADDR, (uint8_t)1) == 1) {
    Serial.print("MPU-6050 WHO_AM_I = 0x"); Serial.println(Wire.read(), HEX);  // 0x68 on genuine parts
  }
  return true;
}

// Reads acceleration in g. Returns false on an I2C error.
bool mpuReadAccel(float& ax, float& ay, float& az) {
  Wire.beginTransmission(IoTPins::MPU6050_ADDR);
  Wire.write(MPU_REG_ACCEL_X_H);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(IoTPins::MPU6050_ADDR, (uint8_t)6) != 6) return false;
  int16_t raw[3];
  for (int i = 0; i < 3; i++) raw[i] = (int16_t)((Wire.read() << 8) | Wire.read());
  ax = raw[0] / MPU_LSB_PER_G;
  ay = raw[1] / MPU_LSB_PER_G;
  az = raw[2] / MPU_LSB_PER_G;
  return true;
}

// Accumulates |a| samples. Using the magnitude makes the result independent of how the
// board is mounted on the machine.
struct VibWindow {
  uint32_t n = 0;
  double sum = 0, sumSq = 0;
  float minMag = 1e9f, maxMag = -1e9f;

  void add(float mag) {
    n++; sum += mag; sumSq += (double)mag * mag;
    if (mag < minMag) minMag = mag;
    if (mag > maxMag) maxMag = mag;
  }
  // Fills rms/peak and resets. Returns false if the window has no samples.
  bool finish(float& rms, float& peak, uint32_t& count) {
    count = n;
    if (n == 0) return false;
    const double mean = sum / n;
    const double var  = sumSq / n - mean * mean;
    rms  = (float)sqrt(var > 0 ? var : 0);
    peak = max((float)(maxMag - mean), (float)(mean - minMag));
    *this = VibWindow();
    return true;
  }
};

VibWindow pubWindow;    // covers exactly one publish period
VibWindow liveWindow;   // 1 s, for the OLED and the VIB command
float liveRms = NAN, livePeak = NAN;
uint32_t mpuErrors = 0;

void sampleVibration() {
  if (!mpuOk) return;
  float ax, ay, az;
  if (!mpuReadAccel(ax, ay, az)) { mpuErrors++; return; }
  const float mag = sqrtf(ax * ax + ay * ay + az * az);
  pubWindow.add(mag);
  liveWindow.add(mag);
}

const char* vibState(float rms) {
  if (isnan(rms)) return "UNKNOWN";
  return rms >= VIB_RUNNING_G ? "RUNNING" : "IDLE";
}

int readPotPercent() {
  return constrain((int)map(analogRead(IoTPins::POT_ADC), 0, 4095, 0, 100), 0, 100);
}

// Build one JSON message from the last publish window and publish it.
// Schema follows the Progress Report (v1), minus ts and sig which come in later milestones.
// heap / heap_min (bytes): free heap now and the lowest it has ever been since boot. Added after
// the 72 h run to test whether the two PANIC resets come from heap exhaustion/fragmentation:
// a heap_min that keeps falling over hours points at a leak.
bool publishTelemetry() {
  if (!mqtt.connected()) return false;

  float rms = NAN, peak = NAN;
  uint32_t n = 0;
  char rmsS[16] = "null", peakS[16] = "null", temp[16] = "null";   // JSON null if missing
  if (pubWindow.finish(rms, peak, n)) {
    snprintf(rmsS,  sizeof rmsS,  "%.4f", rms);
    snprintf(peakS, sizeof peakS, "%.4f", peak);
  }
  if (bmpOk) snprintf(temp, sizeof temp, "%.2f", bmp.readTemperature());

  char buf[320];
  snprintf(buf, sizeof buf,
           "{\"v\":1,\"dev\":\"%s\",\"seq\":%lu,\"state\":\"%s\","
           "\"vib_rms_g\":%s,\"vib_peak_g\":%s,\"samples\":%lu,"
           "\"temp_c\":%s,\"rssi\":%d,\"uptime_s\":%lu,"
           "\"boot\":%lu,\"reset\":\"%s\",\"heap\":%lu,\"heap_min\":%lu}",
           clientId.c_str(), (unsigned long)(++seqNo), vibState(rms),
           rmsS, peakS, (unsigned long)n,
           temp, (int)WiFi.RSSI(), (unsigned long)(millis() / 1000),
           (unsigned long)bootCount, resetReason.c_str(),
           (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap());
  const bool ok = mqtt.publish(TOPIC_TELEMETRY.c_str(), buf, false);   // retained = false
  Serial.print(ok ? "PUB " : "PUB FAILED "); Serial.println(TOPIC_TELEMETRY);
  Serial.println(buf);
  return ok;
}

// ============================================================================================
// Serial console (given)
// ============================================================================================

void printHelp() {
  Serial.println("Commands: HELP | STATUS | PUB (publish now) | VIB (live vibration) | CA GOOD | CA WRONG | PROVISION | FORGET");
}

void printStatus() {
  Serial.print("Team "); Serial.print(TEAM_ID); Serial.print("  client id "); Serial.println(clientId);
  printCredentials();
  Serial.print("  Wi-Fi: "); Serial.println(WiFi.status() == WL_CONNECTED ? "connected" : "down");
  Serial.print("  MQTT : "); Serial.println(mqttStateText(mqtt.state()));
  Serial.print("  TLS CA: "); Serial.println(useWrongCa ? WRONG_CA_NAME : BROKER_CA_NAME);
  Serial.print("  free heap: "); Serial.print(ESP.getFreeHeap());
  Serial.print(" B  (lowest since boot: "); Serial.print(ESP.getMinFreeHeap()); Serial.println(" B)");
  Serial.print("  published ok/failed: "); Serial.print(pubOk); Serial.print("/"); Serial.print(pubFail);
  Serial.print("  reconnects: "); Serial.println(reconnects);
  Serial.print("  period: "); Serial.print(PERIOD_MS); Serial.println(" ms");
  Serial.print("  MPU-6050: "); Serial.print(mpuOk ? "OK" : "MISSING");
  Serial.print("  read errors: "); Serial.println(mpuErrors);
  Serial.print("  boot #"); Serial.print(bootCount);
  Serial.print("  last reset: "); Serial.print(resetReason);
  Serial.print("  uptime: "); Serial.print(millis() / 1000); Serial.println(" s");
}

// A clean DISCONNECT tells the broker "I left on purpose", so it does NOT send the Last Will.
// That is why we publish "offline" ourselves before a planned disconnect.
void goOfflineCleanly() {
  if (mqtt.connected()) {
    mqtt.publish(TOPIC_STATUS.c_str(), "offline", true);
    mqtt.disconnect();
  }
}

void handleCommand(String line) {
  line.trim();
  line.toUpperCase();
  if (line.length() == 0) return;
  if (line == "HELP")   { printHelp(); return; }
  if (line == "STATUS") { printStatus(); return; }
  if (line == "PUB") {
    if (!mqtt.connected()) { Serial.println("ERR not connected to the broker"); return; }
    if (publishTelemetry()) pubOk++; else pubFail++;
    return;
  }
  if (line == "VIB") {
    Serial.print("vib_rms_g "); Serial.print(liveRms, 4);
    Serial.print("  vib_peak_g "); Serial.print(livePeak, 4);
    Serial.print("  -> "); Serial.println(vibState(liveRms));
    return;
  }
  // CA demo: drop the connection and reconnect right away with the chosen root CA.
  // CA WRONG must fail with an X509 error; CA GOOD must connect again.
  if (line == "CA WRONG" || line == "CA GOOD") {
    useWrongCa = (line == "CA WRONG");
    goOfflineCleanly();
    net.stop();
    configureMqtt();
    backoffMs = BACKOFF_START_MS;
    lastMqttTry = millis() - backoffMs;   // try again right away
    Serial.println("OK reconnecting with the selected CA");
    return;
  }
  // Provisioning waits for typing, so switch the loop watchdog off first or it would reset us.
  if (line == "FORGET") { disableLoopWDT(); goOfflineCleanly(); forgetCredentials(); Serial.println("Rebooting..."); ESP.restart(); return; }
  if (line == "PROVISION") { disableLoopWDT(); goOfflineCleanly(); runProvisioning(); Serial.println("Rebooting..."); ESP.restart(); return; }
  Serial.println("ERR unknown command. Type HELP");
}

void pollConsole() {
  static String buf;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') { handleCommand(buf); buf = ""; continue; }
    if (buf.length() < 60) buf += c;
  }
}

// ============================================================================================

void setup() {
  iotStartSerial("Laundromation vertical slice");
  iotInitI2C();
  iotInitSPI();
  iotInitDisplay();
  pinMode(IoTPins::POT_ADC, INPUT);

  bmpOk = bmp.begin(IoTPins::BMP280_ADDR);
  Serial.println(bmpOk ? "BMP280 OK at 0x76" : "BMP280 not found (temp_c will be null)");
  mpuOk = mpuInit();
  Serial.println(mpuOk ? "MPU-6050 OK at 0x68" : "MPU-6050 not found (vibration will be null). Check SDA 21 / SCL 22 / 3V3 / GND");

  recordBoot();

  uint64_t chip = ESP.getEfuseMac();
  char idbuf[32];
  snprintf(idbuf, sizeof idbuf, "iot-%s-%08lX", TEAM_ID, (unsigned long)(chip & 0xFFFFFFFF));
  clientId = idbuf;

  // Startup window: 3 s to type PROVISION or FORGET.
  Serial.println("Type PROVISION (new credentials) or FORGET (erase) within 3 s...");
  iotDisplayLines("Laundromation", "PROVISION/FORGET?", "(3 s, Serial)");
  String cmd = iotReadLine(3000);
  cmd.toUpperCase();
  if (cmd == "FORGET") forgetCredentials();

  bool haveCreds = loadCredentials();
  if (cmd == "PROVISION" || !haveCreds) {
    if (!haveCreds) Serial.println("No credentials in NVS yet.");
    iotDisplayLines("Laundromation", "Provisioning:", "use Serial Monitor");
    runProvisioning();
  } else {
    Serial.println("Credentials loaded from NVS:");
    printCredentials();
  }

  WiFi.mode(WIFI_STA);
  configureMqtt();
  printHelp();

  // Watchdog on the loop task, started only now because provisioning above waits for typing.
  // The Arduino core feeds it automatically after every pass of loop().
  esp_task_wdt_init(WDT_TIMEOUT_S, true);   // true = reset the chip when it fires
  enableLoopWDT();
  lastMqttUp = millis();
}

void loop() {
  pollConsole();
  maintainWiFi();
  maintainMqtt();
  mqtt.loop();   // EVERY pass: sends keepalive pings, reads incoming packets

  // Last-resort self-heal: no broker for 10 minutes (router rebooted into a bad state, stuck
  // TLS, ...) -> reboot. Shows up on the server as reset "SW:mqtt_dead".
  if (mqtt.connected()) lastMqttUp = millis();
  else if (millis() - lastMqttUp > MQTT_DEAD_RESTART_MS) restartWithReason("mqtt_dead");

  static uint32_t lastSample = 0;
  if (iotEvery(SAMPLE_MS, lastSample)) sampleVibration();

  static uint32_t lastLive = 0;
  if (iotEvery(LIVE_WINDOW_MS, lastLive)) {
    uint32_t n;
    if (!liveWindow.finish(liveRms, livePeak, n)) { liveRms = NAN; livePeak = NAN; }
  }

  static uint32_t lastPub = 0;
  if (iotEvery(PERIOD_MS, lastPub)) {
    if (mqtt.connected()) {
      if (publishTelemetry()) pubOk++; else pubFail++;
    } else {
      pubWindow = VibWindow();   // nothing to send it to; start the next window fresh
    }
  }

  static uint32_t lastDraw = 0;
  if (iotEvery(1000, lastDraw)) {
    const bool w = (WiFi.status() == WL_CONNECTED);
    String vib = mpuOk ? String(vibState(liveRms)) + " " + String(liveRms, 3) + "g"
                       : String("no MPU-6050");
    iotDisplayLines(String("Laundromation ") + TEAM_ID,
                    vib,
                    w ? "WiFi " + String((int)WiFi.RSSI()) + " dBm" : String("WiFi: down"),
                    (mqtt.connected() ? String("MQTT ok") : String("MQTT retry")) +
                        "  sent " + String((unsigned long)pubOk));
  }
}
