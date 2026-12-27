<div align="center">

# SteamController-PS5

![Steam Controller on PS5. A Steam Controller 2026 connects through the payload as a virtual DualSense.](docs/images/remap/hero.png)

[![Download v1.7.0 Experimental](https://img.shields.io/badge/Download-v1.7.0_Experimental-4f73db)](https://github.com/MNeroba/SteamController-PS5/releases/tag/dev/v1.7.0-experimental)
[![USB-C and Valve Puck](https://img.shields.io/badge/Connection-USB--C_%2B_Valve_Puck-267a68)](#quick-start)
[![GPL-3.0-or-later](https://img.shields.io/badge/License-GPL--3.0--or--later-8555b6)](LICENSE)

[![Host tests](https://github.com/MNeroba/SteamController-PS5/actions/workflows/host-tests.yml/badge.svg?branch=main)](https://github.com/MNeroba/SteamController-PS5/actions/workflows/host-tests.yml)
[![PS5 cross-build](https://github.com/MNeroba/SteamController-PS5/actions/workflows/ps5-cross-build.yml/badge.svg?branch=main)](https://github.com/MNeroba/SteamController-PS5/actions/workflows/ps5-cross-build.yml)
[![PS5 Payload SDK v0.43](https://img.shields.io/badge/PS5_Payload_SDK-v0.43-395a88)](docs/BUILDING.md)

[Quick start](#quick-start) · [Controller gallery](#visual-remapping) · [Build from source](#build-from-source) · [Documentation](docs/README.md)

</div>

> [!IMPORTANT]
> **Experimental PS5 homebrew.** The project has passed host tests and PS5 cross-builds. Physical console validation is pending. Firmware **13.60** is the intended test target and compatibility is unverified. Running the ELF requires an independently confirmed compatible development loader.

## Make the controller yours

One native payload takes input from one **Steam Controller 2026** over USB-C or the official Valve Puck and maps it to a regular virtual DualSense. The settings editor runs on the console and gives each game its own layout.

| **Buttons that do more** | **Gyro and Flick Stick** |
| --- | --- |
| Put all four rear buttons to work. Give a button a combo, a long press, a double press, or a second job on a Shift layer. | Aim with gyro and use the right stick to turn quickly with Flick Stick. Tune motion and stick response per profile. |
| **Two trackpads, two jobs** | **Profiles you can take with you** |
| Set either pad to touchpad, stick, or D-pad mode. Assign each pad click independently. | Keep a default layout, customize individual games, and import or export profiles as files. Preview assignments before saving. |

**Game feedback** uses classic PS4-style rumble automatically when the virtual pad exposes it. PS5-native haptics use opt-in experimental game hooks, which are off by default. Trigger effects can translate into vibration. Use **Vibration test** to check feedback from the controller itself. [Feedback and setup details](docs/development/LOADING.md#safe-defaults-and-in-game-feedback)

### Changes in v1.7.0-experimental

One ELF combines the December 27 updates from v1.6.6 through v1.6.12 and the final fixes. **Reload any open settings pages after updating.**

- **First launch.** After fixing a storage problem, choose **Create Default** for a missing profile or **Recover Default** for a damaged one. Automatic game selection can resume without restarting the payload.
- **Profiles and phone editing.** The editor keeps your draft if another editor changes the profile. Reconnect after an interrupted save to check what reached the console. Both profile selectors follow renames.
- **Input and vibration.** Switching games clears held Toggle buttons. The USB reader handles input before feedback, preserves pending motor stops and keeps late game vibration from cancelling the pause signal.
- **Diagnostics.** Check which settings are running, which were saved and whether each vibration channel confirmed a stop.

[Full changelog](CHANGELOG.md#v170-experimental) · [Build and test results](https://github.com/MNeroba/SteamController-PS5/actions/runs/52121397801)

## Visual remapping

Pick a Steam input, choose one or more DualSense outputs, then confirm the assignment. The rear views put the bumpers, triggers and Steam rear buttons on the same screen. Physical **L is on the right** and **R on the left** in those views.

![Main WebUI showing profile controls, visual remapping and the On phone button in the header](docs/images/remap/webui-main.png)

| Steam Controller | DualSense |
| --- | --- |
| ![Steam Controller front with every button outlined](docs/images/remap/steam-controller-front.png) | ![DualSense front with every button outlined](docs/images/remap/dualsense-front.png) |
| ![Steam Controller rear view with bumpers, triggers and rear buttons outlined](docs/images/remap/steam-controller-back.png) | ![DualSense rear view with all four bumpers and triggers outlined](docs/images/remap/dualsense-back.png) |

The host preview shows the current source. The four separate views highlight every button for inspection. [Binding editor](docs/images/remap/editor.png) · [Editor guide](docs/WEBUI_REMAP.md)

## Quick start

1. Download the [v1.7.0-experimental ELF](https://github.com/MNeroba/SteamController-PS5/releases/download/dev/v1.7.0-experimental/SteamController-PS5-v1.7.0-experimental.elf) and its [SHA-256 file](https://github.com/MNeroba/SteamController-PS5/releases/download/dev/v1.7.0-experimental/SteamController-PS5-v1.7.0-experimental.elf.sha256). The ELF includes the settings page and icon. [Release notes](https://github.com/MNeroba/SteamController-PS5/releases/tag/dev/v1.7.0-experimental)
2. Verify the checksum, keep your native DualSense handy, and load the ELF with your compatible development loader. [Loading guide](docs/development/LOADING.md)
3. Wait for the WebUI ready message and connect your Steam Controller over USB-C or through the official Puck. On first launch the payload creates the Default profile.
4. Open **Media → Steam Controller Settings**. After a reboot, start the ELF again before opening the tile. The tile opens settings for a running payload.

**No tile?** On the PS5 itself, open `http://127.0.0.1:8090/` in an available browser. You can use settings there or retry from **Settings & help → PS5 tile → Create tile on PS5**. Automatic registration requires the per-title installer. The optional global fallback requires separate confirmation and may register other staged applications.

If registration times out, check **Media** before trying again. If you see **Registration already in progress**, wait for the first request to finish.

### Edit from your phone

Connect your phone and PS5 to the same trusted home network. On the console, open **On phone → Enable phone access** in the WebUI. Scan the QR code or enter the displayed IP address and port, then enter the two groups of four digits shown on the console. On your phone, select **Default** or another existing profile. Choose **Save changes** and wait for **Saved**. The payload reloads the active profile without a restart.

![Phone setup popup with QR code, full IPv4 address and port, and a PIN in two groups of four](docs/images/remap/phone-setup.png)

The screenshot uses an example address and PIN. Use the values shown on your PS5.

Phone access starts off, lasts up to one hour and can be ended from **On phone → Turn off**. The code is valid for five minutes and one use. Phone access uses local HTTP and is limited to existing profile edits. [Phone setup and limits](docs/development/LOADING.md#edit-from-your-phone)

If the connection drops during a save, reconnect and look at the save bar. **Check save** reads what reached the console. **Save changes** submits the open draft. If your access expired, request **New code** on the console and pair again. If the profile was deleted on the console, choose **Export draft** before **Open Default** to keep a local copy.

For troubleshooting, open **Settings & help → Diagnostics** to copy or download a report with build, USB and virtual-controller status. If the Media tile is absent, type `http://127.0.0.1:8090/` in an available PS5 browser while the payload is running. The app log files are `/data/ghostpad/gc_status.log` and `/data/ghostpad/gc_status.log.prev`; retrieve them with the console file-transfer tool already in use if the WebUI is unavailable. Review logs before sharing. [Report a problem](.github/ISSUE_TEMPLATE/bug_report.yml)

## How it fits together

**USB-C or Puck → Steam input engine → profile mapping → virtual DualSense**

The USB layer owns device I/O. The shared input model keeps Steam-specific motion, touch and rear-button data available to the mapper. One slot manager owns the virtual pad and neutralizes stale input. The ELF embeds the WebUI, controller artwork and Media tile assets. The WebUI saves profiles atomically and confirms writes by reading them back. [Architecture](docs/ARCHITECTURE.md)

The test suite covers the protocol, controller lifecycle, profile storage and the remapping interface in Chromium. Console validation focuses on both transports, native DualSense coexistence, gameplay, motion and feedback. Native Bluetooth LE and cross-transport identity are research tracks. [Hardware matrix](project-memory/HARDWARE_MATRIX.md) · [BLE research](docs/research/BLE_IDENTITY_PLATFORM_2026-11-28.md)

## Build from source

Set up LLVM 18 and the community PS5 Payload SDK v0.43. The payload build produces `payload/ghost-control-ps5.elf`. [Build and verification guide](docs/BUILDING.md)

```sh
make -C tests test
make -C payload
```

[Changelog](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)

## Credits and license

The project builds on **PuckbridgePS5** by ThisIsAkill and the inherited work of **Ghostcontrol** (StonedModder) and **PoorDS4** (ItsBlurf). Thanks to **TheBrokenG0d** for hardware investigation and WebUI fixes, the **PS5 Payload SDK** maintainers for the community toolchain, **Xelu** for the controller prompts, and **Akhil Moola** for the inherited controller drawing. **OmniPad-PS5** and **LibrePadPS5** informed the engineering review. [Upstream credits and source pins](docs/PROVENANCE.md) · [Contributor PR](https://github.com/MNeroba/SteamController-PS5/pull/8)

Code is **GPL-3.0-or-later**. The supplied controller photos and tile artwork have separate publication terms. Steam, PlayStation and DualSense are trademarks of their respective owners. [License](LICENSE) · [Controller artwork](payload/web/controllers/NOTICE.md) · [Tile artwork](payload/settings-tile/NOTICE.md)
