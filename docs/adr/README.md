# Architecture decision records

Each record states one decision, why we made it, and what it costs us. Status is as of the final
report (Dec 2026).

| # | Decision | Status |
|---|---|---|
| [0001](0001-wifi-mqtt-tls.md) | Wi-Fi + MQTT over TLS (port 8883) as the device link | Accepted |
| [0002](0002-emqx-serverless-broker.md) | EMQX Serverless as the cloud broker, Node-RED on a desktop as server and dashboard | Accepted |
| [0003](0003-vibration-metric.md) | Vibration = standard deviation of \|a\| over a 5 s window, threshold 0.02 g | Accepted |
| [0004](0004-credentials-in-nvs.md) | Credentials typed over Serial and stored in NVS, never in Git | Accepted |
| [0005](0005-verify-broker-certificate.md) | Verify the broker's TLS certificate against pinned DigiCert roots | Accepted |
| [0006](0006-self-healing-and-reset-diagnostics.md) | Watchdog, self-restart, and `boot`/`reset` in every message | Accepted |
| [0007](0007-csv-logging-on-desktop.md) | Log telemetry to daily CSV files from Node-RED | Accepted (known weak point) |
| [0008](0008-always-on-5s-publishing.md) | Always-on radio, publish every 5 s, mains power | Accepted for the prototype; superseded for a product |
