---
title: Fault injection on base and remote works over SWD without firmware changes; remote overflow needs the stack copied to end-8
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 8, tokens: 195399 }
id: l-f3946e56
scope: repo
status: active
src: agent
touches:
  - tools/basetest/bootfi.py
  - tools/basetest/test_boot_remote.py
  - src/wdg.cpp
  - tools/basetest/test_remote_diag.py
---

## Decided
- NMI on either board: detach debug first (DHCSR 0xE000EDF0 = 0xA05F0000), then ICSR 0xE000ED04 = 0x80000000 (NMIPENDSET). Base -> FAULT kind 7 in INFO FAULT_LAST/`dump`; remote -> DIAG CODE_FAULT(2) arg 7 + 4 CODE_FAULT_DETAIL(3) (pc, lr, xpsr, ...).
- Base STACK_OVERFLOW (kind 8): write 0 to the canary word at (_brk+3)&~3; wdg::onTick catches it via ram::stackOverflowed.
- Remote STACK_OVERFLOW: src/wdg.cpp only checks stackedFrame < &end (no canary). Halt, copy the live stack (sp.._estack, ~500 B) to newsp = end-8, set sp, resume, detach. The stack then overlays the unused heap above `end` and the SysTick frame lands below `end`.
- After a warm reset the remote RAM DIAG ring still holds the crashed run: read records before the newest BOOT (tools/basetest/test_remote_diag.py _records_before_boot).
## Tried and ruled out
- Copying the remote stack to end - live - 64: it overwrites wdg::*, fault::_inFault/haltOnFault/testInject and diag .bss (0x20002800..0x20002cb0); the ring came back empty (BOOT at seq 0). That was the injection, not a firmware bug.
## Watch out
- Re-apply remote base::Power::autoOffDisabled=1 and Bluetooth::rssiPollDisabled=1 after each remote reboot.
