---
title: "PC loss on the base: the 6 s timeout decides, and a pulled USB cable is a power cut"
author: Dev
date: 2026-12-27
branch: pc-loss-ssr-delay
cost: { minutes: 14, tokens: 423798 }
id: l-75d97c18
scope: repo
status: active
src: agent
touches:
  - CMakeLists.txt
  - src/router.cpp
  - src/logic/recovery.hpp
  - tools/basetest/test_pc_loss.py
---

## Decided
- PC_LOSS_SSR_OFF and PC_LOSS_SSR_OFF_DELAY_S are CMake options only (owner 2026-12-26): no menu, protocol or PC setting. CMakeLists.txt, src/router.cpp, src/logic/recovery.hpp PcLossPowerOff.
- The delay is capped at 7199 s because the 2 h backstop (SYS-IDLE-04) cuts the SSR anyway.
## Tried and ruled out
- Treating "USB gone" as an immediate loss: with the D+ pull-up dropped (USB BCDR DPPU cleared by the probe) and power kept, the PC still counted as alive 4.5 s later; the loss came by the 6 s keepalive timeout. Left as is.
- Timing the delay from when the test sees the log line: debug_log() through the probe takes about 0.56 s, so a 2 s delay measured 1.43 s. tools/basetest/test_pc_loss.py compares the base's own log timestamps.
## Watch out
- The base is powered from USB VBUS. A pulled cable drops the SSR at once, no delay applies, and no All Notes Off goes out until the next boot.
- systemd restarts the PC service after 5 s, so a killed service can be back inside the 6 s: then the base sees no loss and the restarted PC does the cleanup.
- An SSR switched on by a test must not use a packet: it would count as a sign of life of the PC.
