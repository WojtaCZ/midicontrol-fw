---
title: "Remote hw tests need the flashed image, OTA images and gdb ELF from one build (build-g), or the image is \"other\""
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 2, tokens: 29917 }
id: l-5db0dc59
scope: repo
status: active
src: agent
touches:
  - src/bluetooth.cpp
  - tools/basetest/test_link_stats.py
  - tools/basetest/bootfi.py
---

## Decided
tools/basetest/bootfi.py (BOARDS["remote"] update_bin/update_hex) and test_boot_remote._remote_sym read BASETEST_REMOTE_BIN / BASETEST_REMOTE_ELF, like test_ota.py and dbg.py. The bench env points both at midicontroller-fw/build-g/build (the same tree built with -O2 -g; dbg.py needs DWARF for `call GUI::keypress((ui::InputEvent)4)`). Flash the remote from build-g/build/midicontroller-fw-full.hex.

## Tried and ruled out
Flashing the remote from build/ (mcu flash) while the env points at build-g: build/ and build-g/ images differ in ~10 bytes (build time string + trailer CRC), so installed() returns "other", test_remote_staging_abort fails its precondition, and remote_ok's teardown recovery flashes the other build, which then breaks test_soak (gdb hbreak base::Keyboard::process never hits: TimeoutExpired after 20 s).

## Watch out
Rebuild BOTH trees after a remote commit only if a test uses build/; after any remote ST-Link flash write 1 to base::Power::autoOffDisabled (check its address with nm, 0x2000068c at e0eb621).
