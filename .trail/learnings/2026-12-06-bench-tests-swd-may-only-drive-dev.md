---
title: "Bench tests: SWD may only drive; results are verified over MIDI, USB CDC or the BLE link; no internal-bus tests"
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 12, tokens: 234529 }
id: l-002d2595
scope: repo
status: active
src: agent
---

## Decided
Owner 2026-12-06: autonomous bench tests are either firmware-only (host/sim) or verified through accessible interfaces: DIN/USB MIDI
(USB MIDI Interface on base DIN OUT/IN), the base protocol CDC (STATUS_RESP, DIAG_GET to ADDR_REMOTE -> DIAG_RESP from the remote
proves the BLE link), the base log CDC, the PC daemon. SWD (ST-Link) may drive: reset, flash, key injection, base.call, autoOffDisabled.
Reading firmware variables, GPIO or screens over SWD does not count as a result.
## Watch out
Never run tests on internal buses (module UART lines, I2C, logic analyzer captures): skip them, do not schedule them again.
Many tools/basetest hw tests (conftest.remote_alive, base.gpio, s_pair reads) verify over SWD: adapt the check before counting a PASS.
Screen-only checks (remote "Stav neznamy", popups) stay with the owner.
