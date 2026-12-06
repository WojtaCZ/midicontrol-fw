---
title: "RNBD350 LB lists '<slot>,<MAC>,<type>' then END; U,<slot> removes one bond (AOK), Err on an empty slot"
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 7, tokens: 193441 }
id: l-b74f44fd
scope: repo
status: active
src: agent
touches:
  - CMakeLists.txt
  - src/bluetooth.cpp
  - TODO.md
---

## Decided
Owner 2026-12-06: a failed pairing (Ne, timeout, silent peer) removes only the asking device's bond, never `U,Z`.
Base: `Bluetooth::queueUnbond(mac)` queues `LB` + token `@UB`; `_matchResponse` runs `blestatus::bondIndex` on each LB line and
`@UB` becomes `U,<slot>` (nothing when no line matches). Remote: `unbondPeer` in midicontroller-fw/src/bluetooth.cpp does the same
blocking. The base skips the unbond when the asker is the stored remote. The 3-failure stale-bond self-heal `U,Z` stays.

## Watch out
- Bench-verified on the base module 2026-12-06: `LB` answers one `<idx>,<12 hex MAC>,<type>` line per bond, then `END`; with no
  bonds only `END`. `U,1` on a real bond -> AOK; `U,8` / `UB,8` on an empty slot -> Err.
- The base reply buffer `_lineBuf` was 8 chars (enough for M's "-35"): LB lines need ~16, it is now 24.
- A peer that bonded under a random/identity address does not match the MAC from `%CONNECT%`/the scan and keeps its slot.
- After the base removed its bond, a K,1 drop re-bonded by itself in 9 s (Just Works), so removing the stored remote's bond is
  survivable but needless.
