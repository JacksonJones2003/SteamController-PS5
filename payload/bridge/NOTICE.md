# Vendored: PoorDS4

`wireless_ds4.c`, `wireless_ds4.h` and `pad_types.h` come from
[PoorDS4](https://github.com/ItsBlurf/PoorDS4) by ItsBlurf (GPL-3.0-or-later),
which builds on Ghostcontrol by StonedModder and uses the remote-syscall
interface documented by kstuff-lite.

Upstream revision: 476b0b667ce82c6e51ffd9e96d7ef1f5bfc74d4b

PuckbridgePS5 changes are marked at the top of `wireless_ds4.c`.

## 14.x permission recovery

`protection_limit.h` and `game_process_watch.h` were imported from PoorDS4
v0.3.1-beta.6 (tag `fe635a3d7221f81013133e954583d6fc98603221`, protection-fix
commit `9ed664edab03a2229f2582a7dcf62a4f43811c27`, GPL-3.0-or-later).
`wireless_ds4.c` was adapted to use the max-protection widening at its remote
mprotect sites and to use the game-process watch for image-state checks. The
upstream credits are retained: mja00 for the kstuff-ng `max_protection`
approach, Fenix46 for later 14.x, and 311budz for the PoorDS4 14.42 report.
