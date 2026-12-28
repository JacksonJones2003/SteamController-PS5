# PS5 firmware 14.42 fork

This fork builds the upstream v1.7.0 source with PS5 Payload SDK commit
`dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0`, the SDK revision that adds firmware
14.42 support. The relevant SDK change adds `0x14420000` to the CRT kernel
address table. No payload source logic was changed. `payload/version.h` now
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
  no payload setting can supply it.
- **Optional features:** DualSense hand-off, bridge probing and direct HID
  remain off by default. They target the 13.60 source and were not verified on
  14.42. Leave them off apart from the read-only bridge check.
- **Unverified:** input in a named game, account/user assignment, native
  DualSense coexistence, motion/touch, full gameplay haptics, phone access,
  cleanup, disconnect/reconnect and 13.60 behavior.

## Safety

This is experimental software. Keep the native DualSense available, support one
Steam Controller session, and do not repeatedly relaunch the payload while
virtual-device ownership or cleanup is unresolved.

## Build receipt

- Artifact: 2,375,864 bytes, SHA-256 `eac453250effca7de4a5c71cdbe6c845de3c80f58e648826249922d21cd23c5c`
- Source commit embedded in the ELF: `35bdd0db7927e1f34201f4851e2e01965fd5e0f4`
- SDK commit: `dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0`
- Host tests: `make -C tests test`, exit 0
- Console test: PS5 Slim CFI-2015 B01X, firmware 14.42, Payload Manager 0.6.6; final ELF loaded as `local/steamcontroller-ps5-fw1442` and serving while ASTRO BOT (`PPSA21564`) was running.
- Documentation and memory commits after the embedded source commit do not change runtime code.

## References

- [PS5 Payload SDK commit that adds 14.42 support](https://github.com/ps5-payload-dev/sdk/commit/dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0)
- [Payload Manager issue #219](https://github.com/itsPLK/ps5-payload-manager/issues/219), which documented the same older-SDK startup failure on 14.42 and the SDK-updated build
- [Upstream v1.7.0-experimental release](https://github.com/MNeroba/SteamController-PS5/releases/tag/dev/v1.7.0-experimental)
