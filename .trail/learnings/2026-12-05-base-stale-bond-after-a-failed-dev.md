---
title: "Base: stale bond after a failed D3 handshake; 3 setup failures in a row -> U,Z on the base"
author: Dev
date: 2026-12-05
branch: main
cost: { minutes: 19, tokens: 303601 }
id: l-d644c9c1
scope: repo
status: active
src: agent
touches:
  - test/host/test_link_stats.cpp
  - src/main.cpp
  - src/bluetooth.cpp
---

## Decided
- 2026-12-05: src/main.cpp DISCONNECT/ERR_CONN handler sends `U,Z` after `linkstats::Stats::STALE_BOND_SETUP_FAILS` (3) links in a row to the stored remote (`_peerAddrMatched`) ended before %STREAM_OPEN% outside pairing. Counter in src/logic/link_stats (reset on stream open), host test ConsecutiveSetupFailuresSuspectAStaleBond.
- Threshold 3, not 1: one setup failure right after a base boot is normal (FAULTS 2.2).
- The reconnect job's `Z` answering Err (no attempt running) is now a DEBUG line, not `cmd failed: Z` every 5 s.

## Tried and ruled out
- `U,Z` on the remote module alone does not recover; only the base's `U,Z` (both tables empty) lets the next reconnect bond again.
- The 2026-11-25 hypothesis "remote refuses the base until its window is reopened" was wrong: the remote module simply has no bond while the base module still has one (`LB` on the base via queueCommand("LB") shows it).

## Watch out
- Cause chain: failed handshake on a bonded pair -> both `U,Z` -> base reconnects within the remote's 60 s window -> remote treats its stored base as pending (s_pair 01 01), no PAIR_REQ comes, abort after 5 s -> `K,1` + `U,Z` on the remote module only. Each cycle inside the window repeats this (~22 s), so recovery takes ~65 s after a Ne. The remote-side fix (do not treat the stored base as pending) is an owner question.
- The base debug ring (1536 B) wraps in ~60 s of BLE traffic: poll it (scratch poll_log.py) to see a whole recovery.
