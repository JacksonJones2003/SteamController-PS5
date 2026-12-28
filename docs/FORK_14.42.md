# PS5 firmware 14.42 fork

This fork builds the upstream v1.7.0 source with PS5 Payload SDK commit
`dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0`, the SDK revision that adds firmware
14.42 support. The relevant SDK change adds `0x14420000` to the CRT kernel
address table. The firmware fix itself is therefore SDK-only. This branch also
adds one fork-only input feature, a relative Swipe trackpad mode (below); apart
from that mode, payload behavior follows upstream v1.7.0. `payload/version.h`
reports SDK version `dfcd88c`; the internal version string remains
`v1.7.0-experimental` so upstream metadata, changelog and release checks remain
valid.

The fork lives at
[JacksonJones2003/SteamController-PS5](https://github.com/JacksonJones2003/SteamController-PS5)
on branch `fw-14.42`. The upstream v1.7.0 release, its release freeze and its
hardware rows are unchanged. This fork is experimental and is not an upstream
release.

## Build

Prerequisites: LLVM 18, `make`, Python 3, Git and a POSIX shell.

```sh
scripts/build_fw1442.sh
```

The script:

- clones the PS5 Payload SDK if needed and checks out `dfcd88c`;
- builds and installs the SDK under `.build-cache/`;
- rebuilds the payload with that SDK;
- copies the result to `dist/SteamController-PS5-fw1442.elf` and writes its
  SHA-256 next to it.

The cached SDK is reused only when its marker matches the pinned commit.
`LLVM_CONFIG` can point to another LLVM 18 installation. The payload embeds its
source SHA from the checked-out commit.

## Fork-only trackpad Swipe mode

The profile editor and `LPAD`/`RPAD` settings now accept `SWIPE` in addition to
`OFF`, `TOUCH`, `STICK` and `DPAD`. In Swipe mode:

- touching the pad records the finger's starting point as neutral;
- dragging maps the displacement from that point to the corresponding stick
  (left pad → left stick, right pad → right stick), so a short drag is a partial
  deflection and a longer drag is stronger;
- lifting the finger clears the gesture and returns that stick to its physical
  source.

`SWIPE` is relative rather than absolute, so touching off-center does not jump
the stick to that position. It is intended for menus and lists. `TOUCH` remains
the DualSense touch surface, `STICK` remains absolute, and `DPAD` remains the
discrete direction mode. Existing profiles are unchanged until one of these
values is selected. Assignment clicks are independent and were not changed by
this mode.

## Measured console behavior

Environment:

- PS5 Slim CFI-2015 B01X, firmware 14.42
- PS5 Payload Manager 0.6.6
- Steam Controller 2026 via the official Valve Puck (`28DE:1304`)
- Payload version string `v1.7.0-experimental`, SDK `dfcd88c`
- Build host: macOS arm64, LLVM 18.1.8

The payload starts and remains running. The current log shows:

- `runtime policy: opt-ins bridge=0 hooks=0 dualsense=0 webui=1`
- WebUI loopback listener ready on port 8090
- the Valve Puck at `/dev/ugen2.2`, VID/PID `28de:1304`
- Puck interfaces 2–5 mapped and the active controller endpoint on `0x83`
- a Default game profile (no per-title profile was saved for the current title)
- one bounded virtual-device Add event (pending result `0x803b0006`) and
  repeated virtual-device insert calls returning `0x00000000`
- controller input active and button activity observed

This confirms the runtime can load, detect the Steam Controller 2026 through
the Puck, and begin injecting the virtual DualSense. It does not by itself
establish full gameplay, user assignment, native DualSense coexistence,
rumble/haptics, motion, touch or cleanup. Those checks remain to be performed.

## Known limitations

- **Media tile:** automatic per-title registration reports `TitleDir
  unavailable` on 14.42. The controller payload continues normally. On the
  console, open `http://127.0.0.1:8090/`, go to **Settings & help → PS5 tile**
  and use **Create tile on PS5**. That uses the global `AppInstallAll` fallback,
  may register other staged applications and requires separate confirmation.
  The global fallback is known to work for a Media tile on this firmware
  (BFpilot, built with a newer SDK, used it), but it was not confirmed for the
  SteamController tile in this test.
- **PS5-native haptics / game hooks — blocked on 14.42 (tested 2026-12-28):**
  the read-only game-bridge check on Minecraft reached
  `firmware_gate=structural-runtime` with `structural_abi=1` and all wrapper
  shape/target checks passing, but enabling game hooks failed before patching
  with `-6 (kstuff remote calls unavailable)`. The currently installed 14.42
  environment does not expose the kstuff remote-call primitive used by the
  PoorDS4 bridge. Classic PS4-style rumble and the local Vibration test use
  separate paths. A 14.42-compatible kstuff layer is required for game hooks;
  no payload setting can supply it. **Loader finding (external, 2026-12-28):**
  [kstuff-ng v1.06](https://github.com/EchoStretch/kstuff-ng/releases/tag/v1.06)
  advertises 1.00–14.42 support (`kstuff-14xx.elf` for 14.xx) and requires an
  existing exploit/loader that supplies kernel R/W. The current console does
  not load a kstuff payload, which is consistent with the failing kekcall
  check. Installing a kernel payload requires explicit approval and was not
  done.
- **Optional features:** DualSense hand-off, bridge probing and direct HID
  remain off by default. They target the 13.60 source and were not verified on
  14.42. Leave them off apart from the read-only bridge check.
- **Unverified:** input in a named game, account/user assignment, native
  DualSense coexistence, motion/touch, full gameplay haptics, physical feel of
  the Swipe mode, phone access, cleanup, disconnect/reconnect and 13.60
  behavior.

## Safety

This is experimental software. Keep the native DualSense available, support one
Steam Controller session, and do not repeatedly relaunch the payload while
virtual-device ownership or cleanup is unresolved.

> **Trigger-state hook (2026-12-28).** The first trigger build (`71beb53`)
> matched `scePadGetTriggerEffectState` (`3 vibration/trigger`) and then crashed
> Astro Bot after the first trigger effect because the hook called the original
> `GetTriggerEffectState` and `scePadReadState` from inside the hook. Those
> re-entrant calls were removed in `e301b84`: the payload publishes SC2 trigger
> travel into `PbArgs.tf_l2/tf_r2` and the hook only computes/writes the state.
> Deployed as `local/steamcontroller-ps5-fw1442-trigstate2`; in-game
> confirmation pending. The stable pre-trigger slot remains installed.

## Adaptive-trigger state reporting (2026-12-28)

Astro Bot's two-stage trigger actions (map boost, Twin-Frog Gloves) query
`scePadGetTriggerEffectState` and act on the state of the adaptive-trigger
effect they requested. The fork's game hooks now intercept that query and
report off/feedback/weapon/vibration state from the game's 56-byte trigger
command plus the SC2 trigger travel, with the weapon-fired latch. This reports
the requested effect state; it does not add physical trigger resistance. See
FORK-11 and `payload/sc2_trigger_state.h`.

## Build receipt

- Artifact: 2,377,080 bytes, SHA-256 `851cf7fc804dd5276e57e0f2e33c2572f1aefd70e12ed28ad3e9ffaa6e3aca11`
- Source commit embedded in the ELF: `c83fe3560d81b05387931475307f90df89829ecf`
- SDK commit: `dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0`
- Host tests: `make -C tests test`, exit 0 (mapping 29 checks, profile 60 checks, SC2 relative-swipe case included)
- Browser tests: NOT_RUN (`playwright-cli` not installed on the build host)
- Console test: PS5 Slim CFI-2015 B01X, firmware 14.42, Payload Manager 0.6.6; the Swipe build is loaded as `local/steamcontroller-ps5-fw1442-swipe` and serving while ASTRO BOT (`PPSA21564`) was running. The Default profile is left-pad `SWIPE`, right-pad `DPAD`, both clicks `CROSS`.
- Pre-Swipe artifact preserved at `dist/SteamController-PS5-fw1442-pre-swipe.elf`: 2,375,864 bytes, SHA-256 `eac453250effca7de4a5c71cdbe6c845de3c80f58e648826249922d21cd23c5c`, source `35bdd0db7927e1f34201f4851e2e01965fd5e0f4`.
- Documentation and memory commits after the embedded source commit do not change runtime code.

## References

- [PS5 Payload SDK commit that adds 14.42 support](https://github.com/ps5-payload-dev/sdk/commit/dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0)
- [Payload Manager issue #219](https://github.com/itsPLK/ps5-payload-manager/issues/219), which documented the same older-SDK startup failure on 14.42 and the SDK-updated build
- [Upstream v1.7.0-experimental release](https://github.com/MNeroba/SteamController-PS5/releases/tag/dev/v1.7.0-experimental)
