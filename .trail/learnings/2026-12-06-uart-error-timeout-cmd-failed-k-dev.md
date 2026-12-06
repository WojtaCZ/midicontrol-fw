---
title: "uart error + $$$ timeout + cmd failed: K,1 after a failed pairing = K,1 queued for a link the remote was already dropping"
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 6, tokens: 98193 }
id: l-d0801612
scope: repo
status: active
src: agent
---

## Decided
The warnings ("uart error (1)", "$$$ timeout", "cmd failed: K,1") came at the pairing handshake FAIL, not at pairing start. main.cpp (Step::FAIL)
queues K,1; the remote ends the link itself ~50-80 ms later, before the engine's "$$$" (100 ms CMD_ENTRY_GUARD). The K,1 then ran on
no link (Err), or the "$$$" landed ~80 ms after %DISCONNECT% and timed out, followed by a UART error. Fix: Bluetooth::linkGone(),
called on DISCONNECT / ERR_CONN-while-connected in main.cpp, drops K,1 that has not been sent yet (blestatus::dropUnsent, host tests BleJobQueue.*)
and holds "$$$" for 250 ms (LINK_GONE_GUARD). Bench rerun of D3 step 2 (2a-2d) on 2026-12-06: no warnings.
## Watch out
A "$$$" timeout still drops the whole job (_finishJob), including an LB + @UB unbond of a foreign remote queued with it. The 250 ms
guard makes that less likely but does not rule it out.
