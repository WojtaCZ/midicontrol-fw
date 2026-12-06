---
title: "RNBD350 ignores \"$$$\" sent within ~30 ms of a data byte; base waits 100 ms of empty TX first"
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 27, tokens: 322787 }
id: l-caf63606
scope: repo
status: active
src: agent
touches:
  - tools/basetest/test_link_stats.py
  - tools/basetest/loglink.py
  - tools/basetest/test_log.py
  - tools/basetest/usblink.py
  - src/bluetooth.cpp
---

## Decided
src/bluetooth.cpp engine IDLE sends "$$$" only after the TX queue has been empty for CMD_ENTRY_GUARD (100 ms); _sendBytes stamps _txBusyAt so a frame queued and sent between two engine passes still counts. Bench 2026-12-06 (armed _nextRssiPoll right after a base TX frame): "$$$" 13-32 ms after the frame stayed data 6/6, 62-104 ms entered command mode 6/6.

## Tried and ruled out
Waiting only for an empty DMA queue (the old check) and for RX quiet (RSSI_POLL_QUIET is RX only). The 2 s base keepalive and the 7 s RSSI poll then collided on every other poll ("W ble: $$$ timeout" every 14 s). A phase-dependent 45 s soak-style test passed by luck; test_link_stats.py::test_base_rssi_poll_enters_command_mode forces the collision instead.

## Watch out
Three "$$$" timeouts in a row mark the module wedged and restart it: the link drops. This caused soak missed ACKs and "remote link up" setup timeouts in the remote staging tests. The poll is enabled after every base reset (conftest's _rssiPollDisabled is RAM), so it happens after any base OTA test. The remote's setMode(COMMAND) (midicontroller-fw src/bluetooth.cpp) has the same gap: waitTxIdle only. The firmware duration type counts microseconds (systick resolution_ 1000), ticks_ counts ms.
