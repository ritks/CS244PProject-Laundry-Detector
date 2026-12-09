# ADR 0006: Self-healing firmware and reset diagnostics

**Status:** Accepted

## Context
The device has to run unattended for at least 72 hours and every gap in the data has to be
explainable afterwards, without a serial cable attached.

## Decision
- Non-blocking loop. Wi-Fi retries every 20 s. MQTT reconnects with exponential backoff from 1 s
  to 30 s, plus up to 0.5 s of jitter.
- Task watchdog: if `loop()` stalls for 60 s, the chip resets (`TASK_WDT`).
- If the broker has been unreachable for 10 minutes, the device restarts itself (`SW:mqtt_dead`).
- Every message carries `seq` (resets to 1 at boot), `boot` (persistent counter in NVS), `reset`
  (why the last restart happened) and, since Nov 29, `heap`/`heap_min`.

## Evidence
In the 8-day run, two `PANIC` crashes recovered on their own in 15-16 s, and the analysis script
traced every gap to a boot or a logger restart from these fields alone.

## Consequences
- A crash costs about 15 s of data instead of the rest of the run.
- The watchdog and self-restart hide problems unless someone reads the `reset` field. The dashboard
  should alert on reboots, not only on offline.
- `boot` is written to flash on every start (flash wear is negligible at a few boots a day).
