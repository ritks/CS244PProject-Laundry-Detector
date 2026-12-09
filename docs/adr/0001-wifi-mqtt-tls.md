# ADR 0001: Wi-Fi + MQTT over TLS as the device link

**Status:** Accepted

## Context
The device sits on a home dryer, within range of the household access point. Each message is about
300 bytes. We need a link that reaches a cloud service without extra hardware and tells the server
when the device disappears.

## Decision
Use the ESP32's built-in Wi-Fi and publish JSON with MQTT (PubSubClient 2.8) over TLS on port 8883.
The device connects with a Last Will (`iot/T03/status` = `offline`, QoS 1, retained) and a 15 s
keepalive, so the broker announces a dead device after about 22 s.

## Alternatives
- **LoRa:** needs a second radio and a gateway. The range is not needed in a laundry room.
- **BLE:** needs a phone or hub nearby. No history when nobody is home.
- **HTTPS POST:** no Last Will, and a new TLS handshake per request unless we hold a keep-alive.

## Consequences
- No extra parts, and offline detection comes from the broker.
- Wi-Fi is the most power-hungry option (see ADR 0008: about 109 mA measured).
- Depends on the home router. Recovery from Wi-Fi drops is handled in firmware (ADR 0006).
