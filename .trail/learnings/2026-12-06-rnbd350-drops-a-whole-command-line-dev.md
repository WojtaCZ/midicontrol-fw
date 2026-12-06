---
title: "RNBD350 drops a whole command line while storing the previous setting: resend a silent config command once"
author: Dev
date: 2026-12-06
branch: main
cost: { minutes: 15, tokens: 116993 }
id: l-2d2afed6
scope: repo
status: active
src: agent
touches:
  - TODO.md
  - src/bluetooth.cpp
---

## Decided
`cmd failed: ST,0010,0010,0000,00FA` at base boot (2026-12-06): reproduced 8/25 with SWD resets (tools/basetest dbg.Target reset, verified over the daemon /api/diag), strictly every 3rd boot. The module sends 0 bytes back for ST (sent right after SGC); a 3 s timeout did not help; the R,1 right after was answered. Sent a second time, ST gets AOK at once. So the module drops the whole line, most likely while it stores the previous setting (periodic = its NVM page compaction). Fix in src/bluetooth.cpp WAIT_RESP: a config-job command with no byte back within CMD_TIMEOUT goes out once more (`_cmdResent`, INFO "no answer to ..., sending it again"); 0/24 failures after. "cmd failed" now also says (Err) vs (no prompt, <n> B since send, aok, partial line).
## Tried and ruled out
- Longer timeout (3 s for config commands): the reply never comes, it is not slow.
- UART overrun: no `uart error` in the failing boots.
## Watch out
- The "module reboot" WARNING after config is our own R,1 (no "(unexpected)"), not a fault.
- The config job still rewrites the PDS on every boot; the retry only covers config jobs, not runtime commands.
