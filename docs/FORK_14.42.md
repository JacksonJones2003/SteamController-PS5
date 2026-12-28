# PS5 firmware 14.42 fork

> **PCM haptics builds withdrawn (2026-12-28).** The experimental AudioOut2
> raw-PCM builds (`pcm`, `pcm2`, `pcm3`; source `587c4b8` and its parents) are
> not for deployment: the user reported a PS5 crash after the `pcm3`
> PortGetState/raw-capture build was installed, with the console becoming
> unreachable. No raw PCM frame or `0x86`/`0x88` output was ever observed. The
> last stable pre-PCM build remains `local/steamcontroller-ps5-fw1442-swipe-mp`
> (source `70c8289`). Do not rerun the PCM builds without a hardware crash
> review. See `project-memory/SESSION_LOG.md` and `TEST_LOG.md`.

This fork builds the upstream v1.7.0 source with PS5 Payload SDK commit
`dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0`, the SDK revision that adds firmware
14.42 support. The relevant SDK change adds `0x14420000` to the CRT kernel
address table. The firmware fix itself is therefore SDK-only. This branch also
adds a fork-only relative Swipe trackpad mode and imports the PoorDS4 14.x
max-protection recovery used by game hooks (both below); apart from those
changes, payload behavior follows upstream v1.7.0. `payload/version.h`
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

## Fork-only 14.x game-hook recovery

Game hooks need the kstuff remote-call primitive on 14.42. After kstuff-ng
v1.06 was loaded, hook installation passed that check but failed with
`-10 (mprotect failed)`. On 14.x the kernel's `max_protection` check refuses
the remote `mprotect` used to make new game memory executable.

This fork imports the PoorDS4 v0.3.1-beta.6 `protection_limit.h` and
`game_process_watch.h` helpers. The vendored bridge widens the
`vm_map_entry.max_protection` fields for the exact page entries and retries
the remote `mprotect`; it validates the entry layout, current protection and
image state before writing. The read-only bridge probe does not widen or
change the game; game hooks use the writing path. The upstream model test was
not imported. Provenance and credits are in
[`payload/bridge/NOTICE.md`](https://github.com/JacksonJones2003/SteamController-PS5/blob/fw-14.42/payload/bridge/NOTICE.md).

The fork does not bundle kstuff. On the test console,
[kstuff-ng v1.06](https://github.com/EchoStretch/kstuff-ng/releases/tag/v1.06)
`kstuff-14xx.elf` is installed as `local/kstuff`; the Payload Manager
autoload list begins with that slot. See the measured test and remaining
feel checks below.

## Measured console behavior

Environment:

- PS5 Slim CFI-2015 B01X, firmware 14.42
- PS5 Payload Manager 0.6.6
- Steam Controller 2026 via the official Valve Puck (`28DE:1304`)
- Payload version string `v1.7.0-experimental`, SDK `dfcd88c`
- Build host: macOS arm64, LLVM 18.1.8

The payload starts and remains running. The current log shows:

- `runtime policy: opt-ins bridge=0 hooks=1 dualsense=0 webui=1`
- WebUI loopback listener ready on port 8090
- the Valve Puck at `/dev/ugen2.2`, VID/PID `28de:1304`
- Puck interfaces 2–5 mapped and the active controller endpoint on `0x83`
- a Default game profile (no per-title profile was saved for the current title)
- one bounded virtual-device Add event (pending result `0x803b0006`) and
  repeated virtual-device insert calls returning `0x00000000`
- controller input active and button activity observed

With kstuff loaded and this fork's max-protection recovery, the game-hook
worker installed on PPSA02225 (Ghost of Tsushima) and logged
`game hooks: install on PPSA02225 (input=0 vibration=1) → 1 (hooked 0 input,
1 vibration/trigger, 2 audio slot(s))` followed by
`Steam Controller now controls the player`.

This confirms the runtime can load, detect the Steam Controller 2026 through
the Puck, begin injecting the virtual DualSense, and install game hooks on
14.42. It does not by itself establish full gameplay, user assignment,
native DualSense coexistence, actual haptic/trigger feel, motion, touch,
reboot autoload or cleanup. Those checks remain to be performed.

## Known limitations

- **Media tile:** automatic per-title registration reports `TitleDir
  unavailable` on 14.42. The controller payload continues normally. On the
  console, open `http://127.0.0.1:8090/`, go to **Settings & help → PS5 tile**
  and use **Create tile on PS5**. That uses the global `AppInstallAll` fallback,
  may register other staged applications and requires separate confirmation.
  The global fallback is known to work for a Media tile on this firmware
  (BFpilot, built with a newer SDK, used it), but it was not confirmed for the
  SteamController tile in this test.
- **PS5-native haptics / game hooks — works with kstuff plus this fork
  (tested 2026-12-28):** With
  [kstuff-ng v1.06](https://github.com/EchoStretch/kstuff-ng/releases/tag/v1.06)
  loaded, hook installation first reached `-10 (mprotect failed)`, then
  succeeded after the PoorDS4 14.x max-protection recovery was installed:
  `→ 1 (hooked 0 input, 1 vibration/trigger, 2 audio slot(s))` on PPSA02225.
  Without a compatible kstuff payload, installation still returns
  `-6 (kstuff remote calls unavailable)`. The kstuff payload requires an
  existing exploit/loader that supplies kernel R/W and was installed with the
  user's explicit approval. Actual Astro Bot haptic/trigger feel and the
  post-reboot autoload path still need confirmation. Classic PS4-style rumble
  and the local Vibration test use separate paths.
- **Optional features:** DualSense hand-off, bridge probing and direct HID
  remain off by default. They target the 13.60 source and were not verified on
  14.42. The read-only bridge check intentionally does not widen
  `max_protection`; on 14.x it can still stop at code mprotect. The game-hook
  install path is the writing path.
- **Unverified:** account/user assignment, native DualSense coexistence,
  motion/touch, actual Astro Bot haptic/trigger feel, physical feel of the
  Swipe mode, post-reboot kstuff autoload, phone access, cleanup,
  disconnect/reconnect and 13.60 behavior.

## Safety

This is experimental software. Keep the native DualSense available, support one
Steam Controller session, and do not repeatedly relaunch the payload while
virtual-device ownership or cleanup is unresolved.

## Build receipt

- Artifact: 2,399,096 bytes, SHA-256 `8b21d277dd2a6285e58abe360ad30626007d64500ccdba8d5377cf81b04a32e8`
- Source commit embedded in the ELF: `70c8289c123f409117843c97ffd5146795081662`
- SDK commit: `dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0`
- Host tests: `make -C tests test`, exit 0 (full suite; mapping 29 checks, profile 60 checks). The imported upstream protection model test was not added.
- Browser tests: NOT_RUN (`playwright-cli` not installed on the build host)
- Console test: PS5 Slim CFI-2015 B01X, firmware 14.42, Payload Manager 0.6.6. The current build is installed as `local/steamcontroller-ps5-fw1442-swipe-mp`; the autoload list is `local/kstuff,repo/pkg-manager@e8cce5d1,local/steamcontroller-ps5-fw1442-swipe-mp`. kstuff-ng v1.06 `kstuff-14xx.elf` (2,173,752 bytes, SHA-256 `4774ca67f714d2ea2e26b7cd24f59ea949ecf51ecd3545908e84b903046df002`) is installed as `local/kstuff` and was loaded as pid 352. Game hooks installed on PPSA02225 (Ghost of Tsushima) with `→ 1 (hooked 0 input, 1 vibration/trigger, 2 audio slot(s))`. The Default profile is left-pad `SWIPE`, right-pad `DPAD`, both clicks `CROSS`.
- Previous builds retained: `local/steamcontroller-ps5-fw1442-swipe` (Swipe, source `c83fe35…`, SHA `851cf7…`), `local/steamcontroller-ps5-fw1442` (pre-Swipe, SHA `eac453…`), and the local `dist/SteamController-PS5-fw1442-pre-swipe.elf` artifact.
- Documentation and memory commits after the embedded source commit do not change runtime code.

## References

- [PS5 Payload SDK commit that adds 14.42 support](https://github.com/ps5-payload-dev/sdk/commit/dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0)
- [Payload Manager issue #219](https://github.com/itsPLK/ps5-payload-manager/issues/219), which documented the same older-SDK startup failure on 14.42 and the SDK-updated build
- [kstuff-ng v1.06](https://github.com/EchoStretch/kstuff-ng/releases/tag/v1.06) — external 14.42-capable kstuff payload used for the hook test
- [PoorDS4 v0.3.1-beta.6](https://github.com/ItsBlurf/PoorDS4/releases/tag/v0.3.1-beta.6) — source of the 14.x max-protection recovery and its upstream credits
- [Upstream v1.7.0-experimental release](https://github.com/MNeroba/SteamController-PS5/releases/tag/dev/v1.7.0-experimental)
