# Fork — PS5 firmware 14.42 (`fw-14.42`)

- Fork: [JacksonJones2003/SteamController-PS5](https://github.com/JacksonJones2003/SteamController-PS5), branch `fw-14.42`, based on upstream `daea76a3436203f90ba270b704f0d1fd081f454d` (v1.7.0).
- Payload/runtime change: none in source logic. Build with PS5 Payload SDK commit `dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0`, which adds `0x14420000` to the CRT kernel address table. `payload/version.h` reports SDK `dfcd88c`; the internal version stays `v1.7.0-experimental`.
- Upstream v1.7.0 release, its release freeze and the official hardware rows are unchanged. This fork is not an upstream release.

## Records

- **FORK-01 — build (2026-12-28).** macOS arm64, LLVM 18.1.8, SDK source at `dfcd88c`. `scripts/build_fw1442.sh` completed; `dist/SteamController-PS5-fw1442.elf` is 2,375,864 bytes with SHA-256 `eac453250effca7de4a5c71cdbe6c845de3c80f58e648826249922d21cd23c5c`. The ELF embeds source `35bdd0db7927e1f34201f4851e2e01965fd5e0f4`, version `v1.7.0-experimental` and SDK `dfcd88c`. `llvm-objdump` shows the new `cmpl $0x14420000` case; the official v1.7.0 ELF does not contain it.
- **FORK-02 — host tests (2026-12-28).** `make -C tests test` exited 0 on the final tree (including `test_changelog`, `test_release_gate`, `test_dev_release`). Sanitizers and browser suites were not run.
- **FORK-03 — hardware observation (2026-12-28).** PS5 Slim CFI-2015 B01X, firmware 14.42, Payload Manager 0.6.6. The final ELF was uploaded as `local/steamcontroller-ps5-fw1442`, the earlier test build was stopped cleanly ("all owned devices removed and workers joined"), and the final payload started. Log evidence: Puck at `/dev/ugen2.2` VID/PID `28de:1304`; interfaces 2–5 mapped; active endpoint `0x83`; virtual-device Add pending `0x803b0006`, one correlated virtual event; repeated virtual-device insert calls returned `0x00000000`; button activity observed. The running title was `PPSA21564` (ASTRO BOT) and it used the Default profile.
- **FORK-04 — deployment state (2026-12-28).** Payload Manager autoload list changed to `repo/pkg-manager@e8cce5d1,local/steamcontroller-ps5-fw1442`. The upstream `local/steamcontroller` remains installed. Temporary test/helper payloads, their data, and the BFpilot Media tile were removed.
- **FORK-05 — game bridge / haptics attempt (2026-12-28).** Read-only game-bridge check on Minecraft (`PPSA17221`): `firmware_gate=structural-runtime`, `structural_abi=1`, all wrapper shape/target checks passed, result -4 `waiting_for_game_pad_handle`, probe `kekcall=-1`. Enabling game hooks produced repeated `game hooks: install on PPSA17221 (input=0 vibration=1) → -6 (kstuff remote calls unavailable)`; no hooks were installed. The 14.42 environment lacks the kstuff remote-call primitive. PS5-native haptics and trigger capture remain blocked. The console policy currently has `ENABLE_GAME_HOOKS=1` and `ENABLE_BRIDGE_PROBE=0`.
- **FORK-06 — console touchpad profile (2026-12-28).** On the user's request, the on-console Default profile changed from `LPAD=TOUCH`, `RPAD=TOUCH`, and both clicks `TOUCHPAD` to `LPAD=DPAD`, `RPAD=DPAD`, and both clicks `CROSS` for menu swipes and selection. This is a user-profile setting, not a fork source change. The pre-change profile content is retained locally as `/tmp/default-profile-before-touchpads.ini` on the build Mac.

## Not run / limitations

Gameplay and user assignment, native DualSense coexistence, full gameplay haptics (game-hook capture is blocked by the missing kstuff remote-call primitive on 14.42), motion/touch, sanitizers, Chromium/WebKit, phone access, 13.60 behavior and DualSense hand-off/bridge/direct HID were not tested. The automatic per-title Media tile installer reports `TitleDir unavailable` on 14.42; use the WebUI global installer fallback with its separate confirmation.

## Next

Test actual controller input in ASTRO BOT or another game. If the virtual controller is not assigned, press Steam/PS and follow the console picker. Open `http://127.0.0.1:8090/` on the PS5 for settings and the tile fallback. Do not expect PS5-native haptics on 14.42 until a kstuff remote-call primitive is available; the test evidence is FORK-05. See [Fork 14.42](../docs/FORK_14.42.md).
