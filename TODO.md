# TODO

## DONE 2026-12-06: pairing UX from the m01 bench walk (owner)
The other device's address on "Sparovano"; "Potvrd na ovladaci" after the local Ano until the remote answers;
result screens close themselves after 5 s (systick, not frame counts).
Sim flow 07c; owner re-check PASS on the bench.

## DONE 2026-12-06: twin Spoustim / Zastaveno, base emergency stop removed
Base: now_playing Starting state (30 s timeout), GUI::showStarting, router SIGNAL_STARTING, flow 13b, C12 hold screen deleted.
Owner 2026-12-06, bench PASS 2026-12-06 (owner: "works great"). Protocol v3: SIGNAL_STARTING 0x35 (PC -> remote, base reads it in transit).
- Both screens show Prehravac "Spoustim" + code at once, whoever starts the song (was: base waited for SIGNAL_PLAYING after the 3 s warm-up).
- STARTING / PLAYING bring the player to the front on both; after a play ends both show "Zastaveno" + the code 1.5 s, then the main menu.
- Base hold "Nouzove stop" removed (Stop does the same); remote MF emergency hold and base "Nouzove / Preruseno" stay.
- Not committed yet: needs the protocol submodule commits in every copy.

## DIN OUT running status (owner, 2026-11-22) - implemented, organ check open

- Done: `midi::send` sends running status (`src/logic/running_status.hpp`, host tests RunningStatus.*). It leaves out a repeated
  channel status, sends Note Off as Note On velocity 0, and sends the status again after 300 ms and after SysEx or system common.
  A chord change is about 1/3 shorter on the 31250 Bd wire. Bench: `test_midi.py` and `test_midi_timing.py` (they decode both modes).
- Open: play a few hymns on the real organ and listen for missing or hanging notes. If it misbehaves, rebuild with
  `cmake ... -DMIDI_RUNNING_STATUS=OFF` (full 3-byte messages, the old behaviour) and note the organ model here.

## DONE 2026-11-22: pairing from the base failed (`$$$` sent into the running FE scan) (43e11bb)
- Fix: `blestatus::staysInCommandMode()` keeps command mode during an `FE` scan; bench test_pairing.py 3/3 twice. Open edge cases (5.3): pairing while connected (covered by disconnect_and_forget + K,1), old stored address after an upgrade.

## LED setting lost on base reboot - CLOSED 2026-11-23 (owner item 13: "might have just been a ghost, ignore it")
- Not reproduced on the bench 2026-11-22 (settings::save and reload both ways, 8922d96); no code change. Note: flash page 63 (0x0801F800) survives updates but a mass erase wipes it (defaults come back, LED on).

## Stuck base / stuck notes (watchdog) - done 2026-11-07, one organ check left

- Done: after an IWDG/WWDG reset or a fault reset the base sends All Sound Off + All Notes Off on all 16 DIN channels at boot
  (`logic/recovery`, `midi::sendStuckNoteCleanup`); PA4 (SSR) is low after any reset (static GPIO init), so the organ's
  current source is off. Hardware tests: `test_fault.py` (loop stall + IWDG, "All Notes Off sent" in the log).
- Open: check on a real organ that the notes really stop (the DIN link was never verified on the bench; SYSTEM.md section 6
  gap 28 / D31).
- Closed: the PA4 pull-down question is answered by D28 (docs/HARDWARE.md section 7 item 5: no pull-down, analysis says the
  PC817 stays off while the pin floats).

## Intermittent: remote OTA staging_abort loses the base CDC (seen 2026-11-21 and 2026-11-22)
`tools/basetest` `test_boot_remote.py::test_remote_staging_abort[stop_50]` (and once `base_reset_50`) sometimes fails in a
full `-m hw` run: fwclient reports "END NAK status None", then usblink raises SerialException ("device reports readiness to
read but returned no data") because the base USB CDC disappears, and the run hangs. Alone it passes; paired with
`test_base_glitch_erase_trailer_page` it failed 1 of 2. It failed before the phase C/D merges too (bench run 5.1,
2026-11-21), so it is not a regression. Not a field issue so far (host stop at 50 % is a test-only path), but the base
dropping off USB is worth a root cause: next step is a run with base fault/reset-cause readout (`fault::` / RCC_CSR) right
after the CDC disappears.

## D3 Pairing confirmation on both devices (2026-11-24) DONE 2026-12-06: steps 1-3 PASS 2026-12-05/06, steps 4-5 PASS (owner)
The base pairing now ends in a handshake (see CLAUDE.md, Pairing): code shown on base and remote, Ano on both stores the bond; Ne, timeout or a silent peer: `K,1` + unbond of the asking remote only (`LB`, `U,<slot>`; not when it is the stored remote), settings untouched. Also `Y` after config/reboot/disconnect (audit B1). Flash BOTH devices (an old remote does not answer `PAIR_REQ`, pairing then fails after 5 s). Already bonded boards stay bonded (a bonded reconnect needs no handshake), no re-pair needed.
Bench steps:
1. Pair new: base Nastaveni -> Sparovat ovladac; remote Nastaveni -> Sparovat zakl. Both show `Sparovat? Kod nnnnnn` (same number, cursor on Ne). Left+OK (Ano) on both: base says Sparovano, link reconnects, MIDI/PC path works.
2. Reject: repeat, Ano on one and Ne on the other (and once with Ne on both, once with no answer for 30 s): base `Zamitnuto`/`Parovani selhalo`, remote `Zamitnuto, znovu`, base settings keep the old remote, link does not stay up.
3. Bonded reconnect: reset the remote, then the base: reconnects with NO popup on either device.
4. Power cycle both together and each alone: reconnect without prompt.
5. Phone check: a phone (nRF Connect) cannot connect to the base at any time (Y) and cannot finish pairing with the remote window (no `Sparovat?` ever completes).

**Bench 2026-11-25: step 1 failed; root cause found and base fixed 2026-12-05.** On 2026-12-05 Ano on both devices pairs fine
(DONE on both, link back over Coded). The endless `connect failed during setup` came after a FAILED handshake on an already bonded
pair: both modules `U,Z`, the base reconnects while the remote's 60 s window is still open, the link re-bonds (Just Works), the
remote takes its own base as a pending peer, gets no `PAIR_REQ`, aborts after 5 s and runs `K,1` + `U,Z` on its module only. The
base module keeps its bond, the remote module has none, and every reconnect then drops ~120 ms after `%CONNECT%`, forever (`LB` on
the base showed the bond). Fix (base): 3 setup failures in a row on the stored remote outside pairing -> `U,Z` and log
`stale bond, unbonding` (`linkstats::Stats::staleBondSuspected`, host test ConsecutiveSetupFailuresSuspectAStaleBond). Bench: after
a Ne on the remote the link is back by itself after ~65 s (the cycle repeats while the remote window is open). The `cmd failed: Z`
every 5 s was the reconnect job's `Z` answering `Err` with no attempt running: now a DEBUG line.
Owner decisions 2026-12-06: (a) the remote trusts its stored base inside the window (bond, not pending; only a `PAIR_REQ` from it
starts a re-pair). (b) Ne/timeout removes only the asking device's bond on both sides (`LB` -> `U,<slot>`, `Bluetooth::queueUnbond`),
never `U,Z`; the 3-failure self-heal `U,Z` stays. Pairing a different base: the old base must be off/out of range during the
window (it reconnects as the bond). A peer bonded under another (random) address does not match by MAC and keeps its slot.
Bench 2026-12-06 (base b60c6c7, remote 2eae7cf; SWD only drove window/keys/resets, results from the base log CDC + DIAG_GET
answered by the remote): step 2 PASS 4/4 - Ano base/Ne remote `pairing failed (3)`, Ne base/Ano remote `(2)`, Ne both `(3)`, no
answer `(3)` at +30 s (the remote's timeout rejects first); never `pairing done`, stored remote kept, bonded link back in 12-15 s.
After a reject the log shows `uart error (1)`, `$$$ timeout`, `cmd failed: K,1` and 2 `connect failed during setup` before the
reconnect (harmless, noted). Step 3 PASS 3/3: reset remote / base / both -> bonded reconnect in ~6.3 s, no pairing lines.
Step 4 PASS 2026-12-06 (owner): power cycle base / remote -> bonded reconnect, no pairing prompt. Step 5 PASS 2026-12-06 (owner, nRF Connect): no connect/bond to the base, the remote window never reaches `Sparovat?` from the phone, stored base kept.
## Base encoder button: polarity fixed (26f9003, 2026-12-06), owner confirmed working 2026-12-06 (DONE)
Owner: rotation fine, the push registered only a fraction of presses (switch checked with a multimeter). Cause: 88b6826 read PB1
high as pressed, but the switch pulls PB1 to GND against the internal pull-up. Released counted as an endless hold, so Long fired
800 ms after every real release and a press read as a release: Enter came only from quick double presses. Fix verified at idle
over SWD (btnPress 0, no spurious Long). Owner confirmed on the bench 2026-12-06.

## Stack headroom: measured, ample (2026-12-05)
- Base paints from the heap break up to SP-64 at boot (`ram::paintStack`, main.cpp); the 2026-11-25 "0 untouched" scan started at
  `end`, inside the heap. Measured from the paint: deepest stack 1480 B after ~40 min of pairing/heal traffic, 10.7 KB never
  touched (`stack` debug command shows the same). Static (-fstack-usage, no LTO): deepest chain main 248 > router::process 248 >
  handleLocal 336 > sendCdc 304 > encode 168 (~1.5 KB), no dynamic frames.
- Remote has no boot paint; painted from the debugger (halted 0.29 s, `end`..SP-256): 1024 B deepest in normal use. Its boot peak is
  static: main 496 + diag::loadPersisted 4224 (4 KB sector image on the stack) + loadSlotPage 272, ~5 KB of 24.9 KB free RAM.
- Re-check after a full `pytest -m hw` run (plan step 4). No firmware change needed.

## RNBD350 migration: checks still to run on a full bench (open since 2026-11-05)

Verified by hand on 2026-11-05: pairing (F, X, C, bond, settings saved), reconnect after a base reset with the stored
bond, `diag`/`status` round trip through the remote. NOT run, because the bench lacked the base ST-Link
(AP access fails, only IDCODE reads) and the fx2lafw logic analyzer:

- `tools/basetest` `pytest -m hw`: ran 2026-11-07 (96 passed, 21 failed). Failures are not BLE regressions: no logic analyzer attached (test_display, test_relay, test_pairing/test_ble_security UART parts; since 2026-11-22 those tests read MCU state instead), remote DWARF ELF missing (`BASETEST_REMOTE_ELF`, KeyError `&GUI::mainScreen`, test_relay), `BASETEST_UPDATE_*` unset (test_ota), DIN dead (test_midi; gap 28), `test_log::test_positions_survive_uint32_wrap` gets a stray partial line `ype 0x01 len 1` in the `level d` reply (not analysed). Re-run with the -g remote ELF. Passing now: test_ble_down (window widened to 95 s), test_link_loss (new), test_fault, test_lifecycle, test_cdc_robust.
- `test_pairing.py` and `test_ble_security.py`: the remote address is already the RNBD350 remote `40843204625F` (done;
  the old RN4870 address `D88039FE5996` remains only as the RN4870 scan-format example in `src/logic/ble_status.hpp` and its
  host tests). They assert the firmware's own `ble: cmd` log lines (DEBUG), not the UART. The firmware log text
  "RN4870 init failed" is matched by `test_ble_down.py`; renaming it is an owner question (audit Q-BD-4), leave both alone.
- `midicontroller-fw/tools/bletest` (remote over BLE): `test_inbound`, `test_robust`, `test_outbound`,
  `test_lifecycle`, `test_ota`, `SOAK_SECONDS=600 test_soak`; needs the PC BLE adapter (the remote is now bonded to the
  base: forget the bond or pair the PC first) and the logic analyzer.
- ~~Pairing edge cases: SCANNING timeout, old bond, old stored RN4870 address, pairing while connected~~ DONE 2026-12-06
  (BENCH 5.3 PASS; a remote bonded to a *different* base not covered: one base on the bench).
- ~~Some base boots log `cmd failed: ST,0010,0010,0000,00FA` then `module reboot`~~ DONE 2026-12-06: the module drops the ST
  line whole on every 3rd-4th boot (0 bytes back, also with a 3 s wait; reproduced 8/25 with SWD resets, checked over CDC diag),
  so a silent config command is now sent once more; 0/24 failures after, link up every boot. "module reboot" is our own R,1.
- Every base boot: the first reconnect ~5.3 s after boot logs `connect failed during setup` (rssi -128, conn 0/0/0) and the
  second ~0.3-1.9 s later succeeds (seen 2026-12-06 in every one of ~60 SWD-reset boots). Find out why the first CE fails (module not
  ready after R,1 + Y?); it costs up to ~2 s of link-up at boot.
- Reconnect soak: 20+ base resets and remote power cycles, link back each time without the 5 s Z/C loop.
- Base ST-Link AP access (`examination failed`): find out whether it is the probe, the SWD cable or a locked/low-power
  MCU state; until then the base is updated over USB (`midicontrol --cmd "update base ..."`).
- Boot banner shows a stale `rev` because the tracked `inc/git.hpp` is regenerated by the build: rebuild after the
  merge and flash, check `rev` matches `git rev-parse --short HEAD` (owner question Q-BD-1: untrack `inc/git.hpp`).
  The generator now emits `inline constexpr char name[]`, so branch names longer than 15 chars build again (BD-1).
- Replace the temporary `exit cmd: END/timeout` debug line in `src/bluetooth.cpp` if it is too chatty at debug level
  (it logs once per command-mode session).

## BLE range / link tuning: still to verify (2026-11-07)

Applied and verified on the bench: `SGA/SGC,0F` (module caps at +14 dBm), `ST` + per-connection `T` (20 ms / 0 / 2.5 s), Coded PHY S8 via `CSPHY` after `%SECURED%`, RSSI by `M` (hex), INFO_RESP tags 0x14 / 0x15 / 0x17 on both nodes (packed, written last: the remote INFO payload is 122 of 128 bytes), RSSI in KEEPALIVE/KEEPALIVE_ACK (`tools/basetest/test_link_stats.py`, `test_link_loss.py`).

- **Range itself is unverified**: the bench only shows the settings were applied and the RSSI plausible (-45 dBm at the bench). Walk the church with the remote and compare the Bluetooth page (signal, link losses, last reconnect) with the previous settings; if Coded S8 is a problem, S2 is `CSPHY,<h>,04,04,01`, 2M/1M is `03`.
- Coded S8 and the firmware relay (OTA): a remote update from the PC (`midicontrol --cmd "update remote ..."`, 68.8 kB) took 2 min 32 s on 2026-11-07 (3 transient NAK BUSY, retried, image accepted, remote back with the link up). The RN4870 bench notes in `../REVIEW.md` recorded 35-75 s for similar images, so this is 2-4x slower, but the RNBD350 swap and Coded S8 are not separated: an A/B run with `CSPHY` off on both nodes would tell. The relay never runs the RSSI poll (traffic is not quiet).
- A 1-2 s flip-flop (2M / 720 ms) after every stream open before the final Coded / 2.5 s state: the remote module re-proposes its defaults even with `ST` set in its config. Harmless, but see whether the remote can be silenced.
- Charting of the RSSI (PC) is not built: the values are in `/api/status` fields (`link_rssi`, `link_peer_rssi`, ...) and on the Bluetooth page only.
- Base side has no diag ring: an unexpected module `%REBOOT%` is a WARNING log line plus the counter (the remote writes diag records `BLE_MODULE_REBOOT` / `BLE_ERR_CONN`).
- The base's first connection attempt after every boot ends in `%ERR_CONN%` and a retry ~0.2 s later (older behaviour); it now counts as one link loss in `link_losses` / `link_err_conn`, so those counters start at 1 after each boot.
- Basetest conftest turns the RSSI polls off (`Bluetooth::_rssiPollDisabled`, remote `Bluetooth::rssiPollDisabled`); a base reset clears the flag, `test_link_stats.py` turns them on itself. Packet ids restart at 1 in every process and the base drops a request with the id of the last one it executed: a second script/pytest run whose first reliable request is pid 1 gets only an ACK (`test_link_stats.info()` retries).
- `test_ble_down::test_dead_rn4870_no_reset_loop_and_retry` passes alone (211 s) but failed once after other tests in the same run (timing).
- DONE 2026-11-07 (3): reconnect and pairing on the Coded PHY. The remote advertises extended, connectable, on a Coded primary + secondary PHY (`IPE,0001,0200,07,0F,03,03` + `IAE` flags/name + `A,0200,0000,01,01`; legacy and extended sets cannot both be connectable, so legacy advertising is off; `Bluetooth::extAdvMode` = 0 restores it). The base scans with `FE,01E0,0190,03,00` (1M + Coded) and connects with `CE,<type>,<addr>,05,<1M set>,<Coded set>` (reconnect and pairing; plain `C` never connects to a Coded advertiser, bench-verified). The extended set uses the same public address, the existing bond works, `B` follows `%STREAM_OPEN%` as before. Bench: fresh pairing against a remote with a stale bond 3/3, base reset and remote reset reconnect, `test_link_loss.py` + `test_link_stats.py` 8/8. Finding: a link created together with a NEW bond over Coded advertising goes silent after ~4 s (module link up, no frames; legacy advertising and later reconnects are fine), so `pairingFinished(true)` drops the link once (`K,1`) and the auto-reconnect picks the bond up ~5 s later. Cause not found. Still unverified: real range (church walk), phones/old bases cannot see the remote any more (legacy advertising off), CE job slots stay 32 B (the CE line is built into `_ceLine` at send time, token `@CE`).

## Indicator bus: check on a real display (2026-11-12)
- SYSTEM.md section 6 gaps 24/29 are CLOSED on the bench without a display (`display::connected` forced by the probe). On a real indicator bus
  check: the base's own echo never shows up as a received frame (`display::rxAccepted`/`rxRejected` stay put while only
  the base sends), a frame from another sender right after ours is mirrored, and the base never starts a frame while
  another sender is talking (LA on both directions).

## Owner answers 2026-11-16: implementation backlog (base firmware) - finished items
Source: audit/OWNER-ANSWERS.md, plans/2026-11-16-owner-answers-impl.md, plans/2026-11-23-owner-answers.md (2026-11-23 overrides older plans). All merged into main.
- C1 DONE 2026-11-22: All Notes Off at every boot (fea1ac9). Bench PASS 2026-12-06: 32 messages on DIN OUT (USB MIDI interface) after a base reset.
- C2 DONE 2026-11-22: master LED off darkens every rear LED, no start-up colour flash (76c9820). Bench: rear LEDs with master off.
- C3 DONE 2026-11-22/23: Nahraj recording screen (894a8b0, d295364); redone 2026-11-23 like Prehravani with the same Stop icon, owner item 7 (38908a1). Bench: look on the OLED, Nahraj against the real PC.
- C4 DONE 2026-11-22: knob on NowPlaying selects Stop / Pridat sloku (2031ae9). Bench: add verse sends REPLAY_ANCHOR 0x14.
- C5 DONE 2026-11-22: repeated signal PacketId skipped (282b199).
- C6 DONE 2026-11-22: dead code removed (8ce1ec8); signalError/frontStrip kept, owner item 8 2026-11-23: front LEDs may stay unused for now, fault handling is item 8 below.
- C7 DONE 2026-11-22: Ident. MIDI under Nastaveni > Servis (46e4193).
- C8 DONE 2026-11-22: power-cut-safe settings storage, CRC slots in page 63 (626b5e8). Bench: save LED toggle, reset, value kept; pair, reset, remote kept.
- C9 DONE in code 2026-11-23: 3 ECC repairs, then the bootloader stays in update mode (lib/bootloader ac1db5d, 4c584e7). Bench: only that a normal boot still reaches the app (TAMP BKP3R reads 0xB0CE0000 after 10 s).
- C10 DONE in code 2026-11-23: bootloader bump ac1db5d, protocol e63f2f5, BP-12 screen "Chybi firmware / Pripojte PC", diag 19 STAGE_CLEAR_FAILED (4c584e7). Bench: flash only the bootloader (`mcu flashBootloader`), check the screen, then update over USB.
- C11 DONE 2026-11-22: short song codes right-aligned with blanks (47ef1fc).
- C12 REMOVED 2026-12-06 (owner: Stop does the same). Was: DONE 2026-11-23, FOLDED into the emergency abort 2026-11-24 (owner item 12): the base hold ("Nouzove stop" / "Drzte 3 s") now ends in `router::emergencyAbort` like the remote MF hold (notes off, organ off, own play/record state cleared, "Preruseno" 5 s, main menu, 0x15 forwarded to the PC). Bench: hold the base button while playing, and MF 3 s on the remote; the PC must stop and send SIGNAL_STOPPED.
- C13 DONE 2026-11-22/23: base silences the organ on PC keepalive loss (SYS-PC-03, 6 s; e212c5c); remote EMERGENCY_OFF 0x15 handler (b8e04c4); 2026-11-24: the base also forwards 0x15 reliably to the PC and shows "Preruseno" (branch backlog/abort-1124). Bench: stop the PC process during playback (DIN silent, SSR off within 6 s); hold MF 3 s on the remote. PC-loss half PASS 2026-12-06 (no SWD: notes to the base USB MIDI, keepalive stopped; DIN read on the USB MIDI Interface): 16x CC123 + 16x CC120 at +5.45 s, log `PC lost: all notes off, organ power off` once, DIN silent after, STATUS_RESP ssr 0 when the PC returns. MF 3 s half: owner (remote key hold, covered by 8.x).
- C18 DONE 2026-11-23: long press of the base Enter leaves the song list, Zpet row stays (88b6826). Bench: hold the button in the song list.
- E3 DONE 2026-11-22: per-screen timing flows (e212c5c).
- Item 8 fault audit DONE 2026-11-23: fresh-stack capture, NMI + STACK_OVERFLOW kinds, INFO FAULT_LAST (0d1831d; remote d0efa06). Bench: force stack overflow and NMI on base and remote, read FAULT_LAST from the PC, provoke a remote HardFault and find the DIAG record after reboot.
- Item 9 unused clocks DONE 2026-11-23: TIM1/TIM2/TIM4/TIM7/RTCAPB off (810035a). Bench: Servis > update via bootloader still enters the bootloader.
- D4 base half DONE 2026-11-23: status icons on the PC-lost overlay (876fe95). Open: base shows the BLE icon only when connected and static full, the remote shows wireless_1 while linked without keepalive (icon consistency, owner item 16 asked to double-check).
- Item 14 DONE 2026-11-23: origin/display-refactoring archived as tag archive/display-refactoring, branch deleted (00b0e5d).
- Base side of A1..A9 DONE 2026-11-16..21: A1 b7d13af+51d8a83, A2 b6bd127, A3 37b68e9, A4 84fd5bd, A5 aa16fd7, A6 9750846, A7 894a8b0, A8 9febe7c, A9 e81907e.

## Open bench list (base, owner present)
- Flash set: base, bootloader and remote together, then run tools/basetest.
- ~~BP-1: force a W25Q header write failure and check the diag record and that the app still boots~~ DONE 2026-12-06 on the remote (BENCH 8.3: SWD-injected `stageClearFailed`, diag 19 seen via the daemon, the app boots). The base bootloader has no W25Q staging.
- Q2-17: remote connected while the base updates over USB: remote shows "Zakladna: aktualizace", Play refused BUSY (A8).
- Rear LED labels and order (USB, DISPLAY, CURRENT, MIDI A, MIDI B, BLUETOOTH, pixel order 0..5) against the printed labels, colours with master LED on/off.
- Q3-11: capture the RNBD350 module UART after a connect (stuck command mode, see the remote's open item "stuck cmd mode"), and a long old-set batch.
- DIN probe (postponed since 2026-11-13): U14.17, DIN pin 4 voltage.
- Open consistency: owner 2026-11-23 item 17 (shared error / connection-lost screen, Timeout = lost connection?): proposal in plans/2026-11-23-owner-answers.md, no code until the owner approves.

- Item 17 DONE in code 2026-11-24 (backlog/abort-1124): one timed error screen over any screen ("Odpojeno"/"Bez odpovedi"/"Chyba", 5 s or a key, ui::LinkErrorPolicy); the base "PC neodpovida" wording is gone. TimedSplash (lib/ui) also drives the abort notice. Bench: unplug the PC during a song list request and a STOP, check the wording and the 10 s rule.
