# Documentation

**Firmware 14.42 fork:** see [Firmware 14.42 fork](FORK_14.42.md) for the SDK `dfcd88c` build, the fork-only relative Swipe trackpad mode, the PoorDS4 14.x max-protection recovery for game hooks, the measured console behavior and the Media-tile fallback. The upstream v1.7.0 documentation below remains the baseline.

The [v1.7.0-experimental](https://github.com/MNeroba/SteamController-PS5/releases/tag/dev/v1.7.0-experimental) prerelease combines the December 27 updates and F127–F217. See the [loading guide](development/LOADING.md) for first launch and phone setup, the [changelog](../CHANGELOG.md#v170-experimental) for changes and [release evidence](development/DEV_RELEASE.md) for verified downloads. Physical PS5 behavior remains unverified.

The [v1.6.12 follow-up audit (Russian)](development/RELEASE_AUDIT_1.6.12.md) compares F197–F207 across two source revisions. It records the [F208–F217 fixes](development/RELEASE_AUDIT_1.6.12.md#исправления-f208f217) and the limits of host testing.

The [1.6.11 follow-up audit (Russian)](development/RELEASE_AUDIT_1.6.11.md) covers F197–F203. The [first-launch and phone audit (Russian)](development/FIRST_LAUNCH_AUDIT_1.6.11.md) covers the ELF contents, filesystem layout, Media registration, QR pairing and F204–F207. The [1.6.10 follow-up audit (Russian)](development/RELEASE_AUDIT_1.6.10.md) covers F187–F196.

The [1.6.9 follow-up audit (Russian)](development/RELEASE_AUDIT_1.6.9.md) covers F177–F186. The [1.6.8 follow-up audit (Russian)](development/RELEASE_AUDIT_1.6.8.md) covers F158–F165. The [console and mobile WebUI review (Russian)](development/WEBUI_AUDIT_1.6.8.md) covers F166–F176.

Earlier reports include the [v1.6.7 follow-up audit (Russian)](development/RELEASE_AUDIT_1.6.7.md), the [v1.6.6 regression audit (Russian)](development/RELEASE_AUDIT_1.6.6.md), the [earlier release audit (Russian)](development/RELEASE_AUDIT_2026-12-27.md) and the [Issue #12 audit](development/ISSUE12_REGRESSION_AUDIT_2026-12-01.md).

Start with the [project overview](../README.md) and [current status](../project-memory/CURRENT_STATUS.md). [Loading](development/LOADING.md), [build](BUILDING.md), [tile](development/SETTINGS_TILE.md) and [VDA/storage checklist](development/VDA_PENDING.md) describe the current version. Dated reviews and archived specifications retain the versions and results they actually reviewed.

| Area | Read |
| --- | --- |
| Development | [Fresh build and host checks](BUILDING.md) · [DEV prerelease](development/DEV_RELEASE.md) · [Changelog](../CHANGELOG.md) · [Loading/configuration](development/LOADING.md) · [PS5 settings tile](development/SETTINGS_TILE.md) · [File audit](development/REPOSITORY_AUDIT.md) · [Contribution rules](../CONTRIBUTING.md) · [Public-repository preparation](development/PUBLIC_READINESS.md) |
| Architecture | [Core/runtime contracts](ARCHITECTURE.md) · [Foundation selection](BASE_SELECTION_ADR.md) · [Mapping UI](WEBUI_REMAP.md) |
| Evidence | [Feature status](../STEAM_CONTROLLER_2026.md) · [Test plan](TEST_PLAN.md) · [Hardware matrix](../project-memory/HARDWARE_MATRIX.md) · [Memory index](../project-memory/README.md) |
| Research | [BLE, identity and platform plan — 28 November](research/BLE_IDENTITY_PLATFORM_2026-11-28.md) · [Runtime/SDK comparison — 3 November](development/UPSTREAM_RUNTIME_COMPARISON.md) · [Sources and evidence](SOURCES_AND_EVIDENCE.md) · [BLE feasibility](BLE_FEASIBILITY.md) · [BLE decision](BLE_DECISION.md) |
| Security | [Reporting policy](../SECURITY.md) · [Runtime safety review](development/PUBLIC_RUNTIME_REVIEW.md) · [Library VDA contract/tester checklist](development/VDA_PENDING.md) · [LAN/enrollment/recovery](development/LOADING.md) |
| Legal | [GPL text](../LICENSE) · [Provenance/pinned sources](PROVENANCE.md) · [Controller artwork notice](../payload/web/controllers/NOTICE.md) · [Icon license](../payload/web/icons/LICENSE.txt) |
| Archive | [Original full execution specification](archive/CODEX_TASK-1.1.md) · [Historical build notes](archive/BUILDING-history.md) · [Upstream documents](archive/upstream/README.md) |

Active engineering documents keep stable paths to preserve evidence links. Source files remain in their current directories; there is no cosmetic ABI/module relocation.
