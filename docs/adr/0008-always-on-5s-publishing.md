# ADR 0008: Always-on radio, 5 s publishing, mains power

**Status:** Accepted for the prototype; to be replaced for a product

## Context
The Progress Report budget assumed sleep between samples, state-change messages plus a 5-minute
heartbeat, and a 2,000 mAh battery: 8.3 mA average, about 190 hours of battery life.

## Decision
For the vertical slice, the demo and the reliability run we kept Wi-Fi connected all the time,
sampled continuously at 100 Hz and published every 5 s. That way tapping the board shows on the
dashboard within 5 s, and the run gives fine-grained data to tune the threshold. The device was
powered from a 5 V USB wall charger next to the dryer.

## Evidence
Measured with a USB power meter between the wall charger and the board: 162 mA (0.81 W) while
booting and connecting, 109 mA (0.52 W) steady, +5-10 mA during each publish, 127 mA (0.64 W) while
Wi-Fi was down and reconnecting.

## Consequences
- 13 times the budgeted current. On the budgeted 1,600 mAh usable battery it would last about 15 h,
  not 190 h. Mains power is reasonable next to a dryer, so we accepted it.
- For battery power: MPU-6050 wake-on-motion interrupt (GPIO 35) plus light sleep, Wi-Fi only on
  state changes plus a 5-minute heartbeat, OLED off, and a board without the USB-serial chip and
  power LED.
