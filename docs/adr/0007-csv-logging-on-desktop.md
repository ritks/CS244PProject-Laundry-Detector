# ADR 0007: CSV logging from Node-RED

**Status:** Accepted for the course; known weak point

## Context
The Node-RED chart keeps only one hour in memory, and the broker stores nothing. We needed a
complete record of the 72-hour run.

## Decision
Node-RED appends every telemetry message to `<user folder>/laundromation-logs/telemetry-YYYY-MM-DD.csv`
with the time it was received (`rx_iso`, `rx_epoch_ms`). Online/offline changes, Node-RED restarts
and a 30 s "no telemetry" alarm go to `events-YYYY-MM-DD.csv`. `analysis/analyze_week.py` reads
both.

## Consequences
- Simple, no database to run, easy to read and to analyze with Python.
- Timestamps are receive times. The device has no clock yet (no NTP).
- **Single point of failure:** if the desktop or Node-RED is down, data is lost because the device
  publishes QoS 0 and Node-RED uses a clean session. This happened once (10 messages, Nov 20 20:29).
- About 2 MB per device per day. Fine for one device, not for 1,000.
- Better options for later: a persistent session with QoS 1, or an EMQX data integration writing
  straight to a hosted time-series database.
