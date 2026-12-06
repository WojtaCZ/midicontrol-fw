---
title: Base encoder push on PB1 is active low; reading high as pressed makes Enter work only on double presses
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 9, tokens: 168427 }
id: l-2e6f6237
scope: repo
status: active
src: agent
touches:
  - CLAUDE.md
  - src/base.cpp
---

## Decided
- PB1 (encoder push) is pulled up internally and the switch shorts it to GND: pressed = low. base::Encoder::process() uses `btnPress = encoder_btn.read() ? 0 : 1` (26f9003).

## Watch out
- 88b6826 inverted this. The symptom does not look like an inversion: rotation was fine and the button "missed most presses". The idle button counted as an endless hold, so PressTracker (hold_timer.hpp, LONG_MS 800) fired Long after each release, and the real press counted as the release. Enter came only from quick double presses.
- Before blaming the debounce or main-loop timing for a missing button, check the idle level over SWD (btnPress should be 0 when released).
