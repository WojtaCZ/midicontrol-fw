---
title: "Leaked LogLink after reboot() hid the base's log-port close; log fixture closes leftovers, close_port drops DTR"
author: Dev
date: 2026-12-05
branch: main
cost: { minutes: 9, tokens: 38998 }
id: l-4f726325
scope: repo
status: active
replaces: l-243398b0
src: agent
---

## Decided
- loglink.LogLink.live tracks open LogLinks; the `log` fixture (test_log.py) closes every one its test left open. Helpers such as test_fault.reboot() / test_log.reset_and_reopen() return a NEW LogLink, and tests that only rebind `log, _ = reboot(...)` (test_ble_down.py x2) never closed it.
- usblink.close_port(ser): `ser.dtr = False` then close; used by LogLink.close, UsbLink.detach, UsbLink.close.

## Why
- Symptom: test_fault.py::test_hardfault_record failed only after test_ble_down (no "I usb: log port closed" before the injected fault), then a teardown SerialException "multiple access on port".
- Cause 1 (the order dependence): the leaked LogLink kept the log tty open. The next test opened it a second time (two readers), and closing that second fd is not the last close, so Linux never lowered DTR.
- Cause 2 (independent, latent): Linux lowers DTR on close only with HUPCL, and cdc-acm keeps termios per ttyACM minor across devices. The base's CDCs change numbers after resets (seen as ttyACM6), and a number used earlier by the PPK2 / ST-Link VCP can carry -hupcl. Reproduced with `stty -F /dev/ttyACMn -hupcl`: the close is not logged without close_port and is logged with it.

## Tried and ruled out
- An open/close race (log port open only ~70 ms before the close): a quick open/close is logged fine.

## Watch out
- `stty -F` itself opens the port, so the base logs an open/close.
