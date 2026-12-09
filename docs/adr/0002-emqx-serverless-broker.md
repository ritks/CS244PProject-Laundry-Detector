# ADR 0002: EMQX Serverless broker, Node-RED on a desktop

**Status:** Accepted

## Context
The course asks for free-tier or self-hosted services. We already had an EMQX Serverless
deployment and a Node-RED dashboard from Lab 5.

## Decision
- Broker: EMQX Serverless (free quota: 1 M session-minutes, 1 GB traffic per month).
- Server and dashboard: Node-RED with `@flowfuse/node-red-dashboard`, running on a desktop at home
  that stays on, started at boot by Windows Task Scheduler.

## Consequences
- $0 at our scale. One device at 5 s uses about 0.35 GB of traffic a month (in and out of the
  broker), so roughly three devices at this rate would use up the free 1 GB.
- The broker does **not** store messages. If Node-RED is down, QoS 0 messages are lost (seen once
  in the run: 10 messages). See ADR 0007.
- The dashboard is reachable only from that desktop (`localhost:1880`). We did not open it to the
  internet.
- Cost at scale is driven by session-minutes (always-connected devices), not message count. See the
  production readiness section of the final report.
