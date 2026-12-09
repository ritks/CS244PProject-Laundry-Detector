# ADR 0005: Verify the broker's TLS certificate

**Status:** Accepted (replaced Lab 5's `setInsecure()` on Nov 29)

## Context
Lab 5 encrypted the link but did not check who was on the other end. A fake access point or broker
could then receive the MQTT password in the CONNECT packet.

## Decision
`WiFiClientSecure::setCACert()` with the DigiCert roots EMQX uses (`include/iot_ca_certs.h`). mbedTLS
checks both the chain and that the certificate name matches the configured host. The TLS handshake
timeout is 20 s, below the 60 s watchdog.

## Verification
Serial command `CA WRONG` reconnects with a real but unrelated root (ISRG Root X1). The handshake
fails with `TLS error -9984` (X509 verification failed) before the password is sent. `CA GOOD` or
any reboot restores the real root.

## Consequences
- A man-in-the-middle can no longer collect the password or read the data.
- If EMQX changes certificate authority, devices cannot connect until the firmware is updated. We
  have no over-the-air update, so this means reflashing by USB. We pin both DigiCert Global Root
  G2 and Global Root CA to reduce the risk.
