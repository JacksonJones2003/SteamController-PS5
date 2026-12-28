# PCM haptics crash review — 2026-12-28

Status: **withdrawn; not deployed.** The stable pre-PCM payload is the running build.

## Timeline / evidence

- `pcm2` (source `b6e4282`, fast hook attach, no GetState) and `pcm3` (source `587c4b8`, added
  in-game `sceAudioOut2PortGetState` discovery) were installed on the 14.42 console.
- Astro Bot openings that worked showed `audio ports hap=1 ... kind=1 api=2 fmt=1 ch=2
  len=256 rate=48000 pcm=0`.
- In the successful-port launches, the game exited immediately after the haptic port was
  adopted and before any `raw PCM haptics active`, game-hook PCM report, or `0x86`/`0x88`
  output was observed. Game 415 (no GetState) and games 424/436 (GetState) all did this.
- After the `pcm3` build, the user reported "this crashed my ps5"; the console became
  network-unreachable. After re-jailbreaking at a new address, `kstuff` was absent, the
  `pcm3` payload was still running, and every game-hook install returned `-6 (kstuff remote
  calls unavailable)` — explaining the total loss of vibration. Killing `pcm3`, loading
  `kstuff`, and restoring `local/steamcontroller-ps5-fw1442-swipe-mp` restored hooks:
  `install → 1`, `first vibration`, `first trigger effect`.

## Suspects (not proven)

1. **`pcm3` in-game `sceAudioOut2PortGetState` call** from inside the game's
   `sceAudioOut2PortSetAttributes` hook. This was the only new code in the build after the
   console crash and is the leading suspect for a console-level failure. It is now reverted.
2. **Raw capture bounds.** `pcm2`/`pcm3` read up to 256 frames (8 bytes/frame for stereo
   float) from the game's AudioOut2 buffer; the previous peak path read only 128. The PS5
   haptic grain is not verified and may be smaller. The game exits after the port are
   consistent with an over-read or ring-handling fault in the game process. Raw capture is
   now bounded to 128 frames.
3. No evidence that the `0x86`/`0x88` SC2 output path ran at all; it was never reached.

## Safe changes on the branch

- Reverted `587c4b8` (GetState discovery); no in-game AudioOut2 state query.
- `PB_PCM_MAX_FRAMES` reduced to 128 so the raw ring cannot read past the prior peak window.
- Full host suite + target compile pass. No PCM build has been installed since the crash.

## Remaining work before any retest

- Reliable port capture without GetState (early audio-only hook before `libScePad`, or
  explicit two-phase audio/pad pages).
- Confirm the real AudioOut2 capture grain and frame count instead of assuming.
- User consent for another hardware test; keep the stable slot and kstuff rollback ready.
