---
title: "Bench log checks: one PC-loss cut-off logs two 'PC lost' lines; check base reboots via GET_INFO, not DIAG_GET"
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 3, tokens: 104641 }
id: l-29c55649
scope: repo
status: active
src: agent
touches:
  - TODO.md
---

## Watch out
- router logs each PC keepalive loss as TWO lines with the same timestamp: `PC lost: all notes off, organ power off` and `PC lost`.
  A "cut-off not repeated" check must match the long line only; matching `PC lost` gave a false FAIL in the C13 bench (2026-12-06).
- loglink.LogLink replays the no-init log ring on open (lines from before a reset, earlier runs): call `lines(0.5)` then `skip()`
  before the step whose lines you assert on.
- The base NAKs DIAG_GET addressed to itself (UNKNOWN_MSG); to tell whether the base rebooted, read INFO_RESP over USB
  (tag 0x05 uptime ms, 0x06 reset cause, 0x09 FAULT_LAST: the saved fault record persists, so compare it with earlier runs).
## Decided
- C13 PC-loss is verified without SWD: notes into the base USB MIDI, keepalive paused (usblink.pause_keepalive), DIN OUT read on the
  USB MIDI Interface, STATUS_RESP ssr afterwards.
