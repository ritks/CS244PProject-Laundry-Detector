# ADR 0004: Credentials in NVS, typed over Serial

**Status:** Accepted

## Context
The repository is public. The device needs a Wi-Fi password and an MQTT username/password.

## Decision
On first boot (or when `PROVISION` is typed within 3 s of reset) the firmware asks for the Wi-Fi
SSID/password and the EMQX host/username/password over the Serial Monitor and stores them in the
ESP32's NVS flash (namespace `iot-lab5`). `FORGET` erases them. Passwords are never printed back
(masked). `.gitignore` also blocks `secrets.h`, `.env` and Node-RED's `flows_cred.json`.

## Consequences
- No secret is in Git, so cloning the repo leaks nothing.
- NVS is **not encrypted**: anyone with the board and a USB cable can dump the credentials with
  `esptool.py read_flash`. Accepted for a home prototype. A product would enable flash and NVS
  encryption (burns eFuses, irreversible, so we did not do it on course kits).
- The Serial console has no authentication: physical access = full control (see the STRIDE table).
- Every board needs a person at a laptop to provision it. That does not scale (see the 100-device
  analysis).
