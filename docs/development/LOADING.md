# Experimental DEV build: loading and configuration

Current prerelease: [v1.7.0-experimental](https://github.com/MNeroba/SteamController-PS5/releases/tag/dev/v1.7.0-experimental). Use its one ELF and matching checksum. The FW 13.20 result in issue #11 applies to the reporter's patch. This release still needs controlled console verification.

After updating to v1.7.0-experimental, reload any open settings pages. If the profile list is unavailable, the selector keeps the profile you are editing. After deleting a profile, use **Retry loading** if Default fails to open. On the console you can also restore a local draft with **Restore profile** if the ID is still available.


**Experimental development build. Not verified on physical PS5 hardware. PS5 firmware 13.60 is the intended test environment, not a confirmed compatible firmware. Use at your own risk.**

Published experimental downloads are listed on the [GitHub Releases page](https://github.com/MNeroba/SteamController-PS5/releases). Select the exact prerelease you intend to test, then download its ELF and matching checksum from that same release. Confirm the version and source SHA in its release notes; never substitute an older or locally built ELF. Every DEV build remains experimental. Pending VDA recovery uses event correlation; actual PS5 input and native DualSense coexistence are unverified. Read the [contract and tester checklist](VDA_PENDING.md).

## Before loading

This is a native PS5 ELF, not a PKG/FPKG. A stock console cannot load it using these instructions. Independently confirm that your development environment, exact installed firmware and payload loader support this type of ELF. The project has not established a working loader/runtime combination on FW 13.60. Do not update firmware to follow an upstream example.

1. Download the ELF and its matching `.elf.sha256` from the same experimental prerelease. Read its exact source SHA, SDK version, warnings and notices.
2. Verify the files in their download directory:

   ```sh
   # Linux
   ELF=SteamController-PS5-v1.7.0-experimental.elf
   sha256sum --check "$ELF.sha256"
   # macOS
   ELF=SteamController-PS5-v1.7.0-experimental.elf
   shasum -a 256 -c "$ELF.sha256"
   ```

3. Keep the native DualSense available. Use a recoverable development environment; retain local console access. Do not enable hooks or built-in-radio experiments for a first test.
4. Start your independently confirmed compatible payload loader. If it accepts an ELF over TCP, send the verified file to its actual port:

   ```sh
   ELF=SteamController-PS5-v1.7.0-experimental.elf
   nc -w 8 <PS5-IP> <loader-port> < "$ELF"
   ```

   Port 9021 is an inherited convenience default, not a compatibility guarantee. This project has not tested the transfer or loading procedure on physical hardware. Do not repeatedly send the payload when a loader has failed or become unresponsive.

## Updating

Stop the running payload and wait for its shutdown to finish. Verify and load the current ELF using the steps above. Keep the previous verified file for rollback.

## First launch — v1.7.0-experimental

1. Load the verified ELF once. It creates its data directory and Default profile on first use. The WebUI, metadata and icon are embedded. You do not need to upload a separate folder or icon.
2. Wait for **WebUI ready**, then connect the controller by USB-C or Puck. Look for **Media → Steam Controller Settings** (Russian title **Настройки Steam Controller**). Automatic registration depends on the per-title installer.
3. Open the tile on the PS5. The local page needs no pairing code. Select **Default**, edit a setting, choose **Save changes** and wait for **Saved**.
4. After a reboot, run the ELF again before opening the tile. The tile launches the local settings page. It cannot start the controller service.

**If Default does not load**, choose **Retry loading** after resolving any storage error. Choose **Create Default** on the console if the file is missing. **Recover Default** is for a damaged file. The editor reloads the profile after a successful write. Automatic game selection can resume without restarting the payload. A failed recovery keeps the original file and reuses its backup on retry.

**If the tile is missing**, open `http://127.0.0.1:8090/` in an available browser on the PS5 itself while the ELF is running. You can use that page directly. To retry registration, select **Settings & help → PS5 tile → Create tile on PS5**. The optional global installer may register other staged apps and requires a separate confirmation. If the result is unclear, check Media before making another request. The page stops waiting for a reply after eight seconds. Registration may still finish. If another request reports that registration is already in progress, wait for the first one and check Media again. A console without a registered tile or an available browser has no supported way to display the phone code.

The console listener keeps its IPv4 loopback binding and Host/Origin validation. Other processes with console loopback access can use the local WebUI. Tile registration and console browser behavior remain unverified on physical hardware.

## Edit from your phone

1. Put the phone and PS5 on the same trusted home network. On the PS5 WebUI, open **On phone** in the header and select **Enable phone access**.
2. Scan the QR code or enter the displayed `http://IP:port/` address. Enter the two groups of four digits on your phone within five minutes. You can enter or paste them with or without the space.
3. Select **Default** or another existing profile and edit your bindings. You can tap **Save changes** directly after typing a number. Wait for **Saved**. Saving reloads the active profile. The setup window can be closed on PS5 while the phone remains paired.
4. Select **Turn off** on PS5 to revoke access. **New code** revokes the preceding session and starts a fresh one. Access also expires after one hour or when the payload stops.

If the PS5 changes networks, connect both devices to the same network again. On the console choose **On phone → New code**. Scan the current QR code and enter the new digits. The service keeps its current address if it remains available and checks the subnet again. If the console cannot open a local address, check the network and enable phone access again. Never enter the console’s 127.0.0.1 address on a phone.

The listener binds a specific local IPv4 address. Phone peers must be on its local subnet. Enrollment is single-use and limited to five attempts. The phone credential is held in memory and scoped to the paired address. Phone access uses unencrypted HTTP, so enable it on a trusted home network. PS5 system controls, logs, diagnostics, profile creation and deletion remain available from the console. A physical PS5-to-phone session is still unverified.

### Profile editing and feedback in v1.7.0

Wait for the profile to load before editing. If Save times out, the editor reads the stored profile once. Use **Check save** to repeat this check without sending another save. The check compares the stored profile with the values you sent. If a restored profile is still missing or was deleted again, choose **Restore profile** on the console and confirm the retry. This requires a free profile ID. Save, Rename and the prompt to save before leaving also check an unresolved write first. Later edits remain unsaved until you choose **Save changes** again. Reconnecting a phone refreshes a clean profile and preserves an open draft. If access expired before the console accepted the save, review the draft and choose **Save changes** to submit it. If a locked profile cannot be read, the console identifies the temporary fallback and keeps your choice. If the pairing code expires or is replaced, use the current code shown on the console.

If the profile was deleted while your phone was offline, use **Export draft** to keep a copy. Choose **Open Default** to leave that profile. Only the console can recreate it. If the profile you just copied changes before it opens, the original draft stays open.

If another editor saves the same profile, keep the draft using **Export draft** before choosing **Reload saved version**. After a library error, **Retry list** restores the selector without replacing an open draft. If you edit a profile while its copy is being created, the editor keeps your newer changes open. Pause and Resume are disabled until the page receives a fresh status after a connection loss.

**Quick setup** saves preferences. The **In games** switch is a separate opt-in that survives a restart. The status shows the saved switch, running worker and available feedback source separately. Game Hooks retries a stalled status read after eight seconds. Auto uses the latest vibration level while waiting to retry a failing USB output. If both USB methods fail repeatedly, Auto spaces out new vibration attempts. Stop commands bypass that delay. Check the motor stop result separately from the last USB transfer in Diagnostics. An accepted vibration request can still fail during USB delivery. Confirm the result by feel.

## Safe defaults and in-game feedback

Bridge probing, game hooks and DualSense handoff start disabled on a fresh installation. Classic PS4-style rumble is read back from the virtual pad's remote setting and forwarded automatically (v1.5.1). PS5-native vibration and trigger effects are converted by the system into DualSense haptic audio and never appear as motor values. To capture them, open the WebUI → **In games** and enable **Enable game hooks (Experimental)** (confirmation required), then the vibration/audio switches; the checkbox persists and starts the protected policy without manual file editing. The pre-boot `ENABLE_GAME_HOOKS=1` file form remains supported for scripted setups. Manual haptics from the WebUI test can work while a PS5 game is silent. USB scanning is restricted to known Steam Controller identities. `ENABLE_WEBUI=0` in the protected runtime policy disables WebUI startup and its automatic tile attempt. Existing profiles remain under `/data/ghostpad/profiles/`; a corrupt Default profile can be explicitly recovered with a backup.

## Stop, recover and report

The implementation handles SIGINT/SIGTERM and coordinates neutral input, USB cancellation, service shutdown and owned slot cleanup. Physical rollback and ProsperoOS timing are unverified. Use your development environment's known recovery procedure if it becomes unresponsive; do not improvise firmware/system patches.

For a test report, record the exact payload SHA, ELF checksum, SDK, measured console firmware/model, controller revision, USB-C/Puck transport and outcome. Never copy serials, tokens, Bluetooth addresses or bonding keys into the report. Follow `docs/TEST_PLAN.md` and `project-memory/HARDWARE_MATRIX.md` in the corresponding source. Stable release remains blocked until the required physical evidence is recorded and validated.

## Media tile, diagnostics and pending registration

The same ELF contains the icon and fixed Media/deeplink metadata. The first-run worker attempts registration automatically and only reuses existing files that pass the ownership and content checks. A successful installer return is not proof that the tile appears or opens on a particular firmware. See [SETTINGS_TILE.md](SETTINGS_TILE.md) for errors and retry. The tile opens settings; it does not start the payload. Remove it using the normal console Delete action.

The Media tile is not required for diagnostics. While the payload is running, open an available browser on the PS5 itself (for example through the system's browser entry point) and enter `http://127.0.0.1:8090/`. From the WebUI, **Settings & help → Diagnostics → Show report** displays filtered application details. Choose **Download text file** to save a copy. **Troubleshooting log → Copy log** copies the sanitized application log. Review the report before sharing. Native PS5 browser/download behavior is unverified.

The file logs are `/data/ghostpad/gc_status.log` (current run) and `/data/ghostpad/gc_status.log.prev` (previous run). If the WebUI does not start, use the console file-transfer tool already available in the test setup to retrieve those two files. A failed file-log sink is reported to kernel logging; controller startup continues after the PID lock has been acquired. If the work directory or PID lock itself is unavailable, the payload stops before claiming controller ownership and reports the failure to kernel logging.

Pending virtual-controller identification remains experimental; keep other virtual-controller payloads stopped. Press Steam/PS and follow the console picker. Native DualSense coexistence and USB/rest-wake cleanup remain unverified. Avoid repeated reloads when ownership is unresolved.

## Dev.8 direct HID and rest/wake

The default backend remains libScePad. The experimental direct backend is selected only at startup by `ENABLE_DIRECT_HID=1` in the protected `/data/ghostpad/runtime-policy.ini`; other existing policy flags and file protections still apply. Do not combine it with hooks, bridge probing or DualSense handoff. It requires one confirmed foreground account and a successfully read disconnected native pad; connected/unknown DualSense state or no readable native handle leaves registration waiting. No native controller is opened, disconnected or unbound. A raced or ambiguous Add may inhibit creation until the process is safely shut down; do not repeatedly reload it.

The full168-byte raw report includes Create, two touch contacts, quaternion, gyro(rad/s) and acceleration(g). It is source-reviewed and host-tested, not validated on our target console. Automatic rest/wake quiescence uses read-only state observations and existing owned cleanup; active-game suspend/resume timing is NOT_RUN. Before any controlled console test, read [candidate limitations](DEV8_CANDIDATE.md) and [source evidence](RAW_HID_REPORT.md). Dev.8 is published as an experimental prerelease; the physical test requirements still apply.
