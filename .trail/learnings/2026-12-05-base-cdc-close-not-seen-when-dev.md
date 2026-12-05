---
title: Base CDC close not seen when ttyACMn comes back with -hupcl; close_port drops DTR explicitly
author: Dev
date: 2026-12-05
branch: main
cost: { minutes: 4, tokens: 75755 }
id: l-243398b0
scope: repo
status: active
src: agent
touches:
  - tools/basetest/usblink.py
---

## Decided
- tools/basetest/usblink.py `close_port(ser)` sets `ser.dtr = False` before `ser.close()`; LogLink.close, UsbLink.detach and UsbLink.close use it.
- Why: Linux lowers DTR on close only when HUPCL is set, and cdc-acm keeps termios per minor number (ttyACMn) across devices. The base's CDCs move between numbers after resets (log port seen as ttyACM6), and a number used earlier by the PPK2 or the ST-Link VCP can come back with -hupcl. The base then never sees the port close (no "I usb: log port closed"), DTR stays high.

## Tried and ruled out
- A race between open and close (port open ~70 ms): a quick open/close is logged fine with hupcl set. Reproduced deterministically with `stty -F /dev/ttyACMn -hupcl`: no close logged; with close_port it is.

## Watch out
- Symptom was test_fault.py::test_hardfault_record failing only after test_ble_boot + test_ble_down (order-dependent): `assert any("I usb: log port closed" ...)`.
- `stty -F` itself opens the port, so the base logs an open/close.
