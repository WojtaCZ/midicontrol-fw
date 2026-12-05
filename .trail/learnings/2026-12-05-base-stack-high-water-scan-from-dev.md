---
title: "Base stack high-water: scan from the heap break, not from 'end'"
author: Dev
date: 2026-12-05
branch: main
cost: { minutes: 3, tokens: 96701 }
id: l-dee8123d
scope: repo
status: active
src: agent
touches:
  - lib/ui
  - CLAUDE.md
  - TODO.md
  - src/bluetooth.cpp
  - src/logic/link_stats.cpp
  - src/logic/link_stats.hpp
  - src/main.cpp
  - test/host/test_link_stats.cpp
  - src/ram.cpp
---

## Decided
ram::paintStack() (src/ram.cpp, called at the top of main) paints 0xC5C5C5C5 from the first word above the heap break up to SP-64.
The high-water mark is ram::stackUntouched() (debug command `stack`), or by debugger: the first run of paint words above `end`.
## Tried and ruled out
2026-11-25 a debugger scan counted paint from `end` (0x20004708) and found 0 bytes untouched: the heap sits right at `end`, so the
scan stopped at the first heap word. Measured properly on 2026-12-05: 1480 B deepest, 10.7 KB untouched.
## Watch out
The remote (midicontroller-fw) has no boot paint. Paint it from the debugger only with the core halted (an ISR frame may be live
below SP); its boot peak (diag::loadPersisted, 4 KB sector buffer) happens before any debugger paint and is known only statically.
To get .su files: the toolchain file forces CMAKE_*_FLAGS_RELEASE, so use a compiler launcher that appends -fstack-usage -fno-lto.
