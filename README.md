<div align="center">

# PicoHandEnhance

**Quest 2 v2.10.0 HTA hand tracking (hot-switchable) and system-wide `XR_META_simultaneous_hands_and_controllers` OpenXR multimodal support for PICO 4 Pro.**

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/PICO%204%20Pro-PICO%20OS%205.13.7-orange.svg)](#requirements)
[![Releases](https://img.shields.io/github/v/release/WolalaQAQ/PicoHandEnhance)](https://github.com/WolalaQAQ/PicoHandEnhance/releases)

**English** | [简体中文](README_zh.md)

[Features](#features) · [Installation](#installation) · [Companion App](#companion-app) · [Building from Source](#building-from-source) · [Uninstall & Rollback](#uninstall--rollback)

</div>

---

**PicoHandEnhance** replaces the hand-tracking runtime on **PICO 4 Pro** (`PICO OS 5.13.7`, Magisk, SELinux Enforcing) with a dual-engine router that runs the Quest 2 v2.10.0 (`DETV62 + DPEV30MG + MGV30MG`) pipeline natively on the Snapdragon XR2 Gen 1 Hexagon Tensor Accelerator (HTA), while allowing live hot-switching back to stock PICO hand tracking at any time.

This repository and its GitHub Releases distribute **open-source code and open-source binaries only**. No Meta models, Quest firmware files, PICO system libraries, or private signing keys are included. Stock PICO `libHandTracking.so` is backed up locally on your headset during Magisk installation, and Quest 2 runtime assets are extracted locally by `scripts/prepare_assets.py` from a firmware source you supply.

## Features

- **Native Hexagon HTA Quest 2 v2.10.0 pipeline**: Runs `DETV62` (hand detection) and `DPEV30MG` (`_image_encoder` + `_fusion`) on the PICO 4 Pro's Qualcomm HTA alongside `MGV30MG` microgesture inference on CPU, wired directly into PICO's `pvrtrackingservice` ABI and `HandDetectToSlam` shared memory.
- **Live dual-engine hot-switching**: Switch between the Quest engine and stock PICO hand tracking without rebooting, adjust detection interval (`det_interval`), reset online calibration, or retry backend initialization on the fly.
- **System-wide OpenXR multimodal layer**: Replaces 64-bit and 32-bit `libopenxr_forwardloader.so` via Magisk to expose `XR_META_simultaneous_hands_and_controllers` with configurable held-controller hand suppression distance. If an underlying runtime natively supports the extension, the layer passes calls straight through.
- **Rootless companion app (`com.pico.handenhance`)**: Zero Android permissions, zero `su` execution, and zero network access. The app communicates with the module-owned `pico_hand_panel` daemon strictly through an app-sandbox `QHS1` file mailbox authenticated by package UID, inode, and compile-time pinned APK certificate SHA-256.

## Requirements

| Item | Requirement |
| --- | --- |
| **Headset** | PICO 4 Pro (Snapdragon XR2 Gen 1) |
| **Firmware** | PICO OS 5.13.7 (Android 10 / API 29, `arm64-v8a`) |
| **Root** | Magisk v20.4+ (SELinux Enforcing supported) |
| **PC for asset prep** | Python 3.10+, `numpy`, and ADB connected to your PICO 4 Pro |
| **Quest 2 firmware** | Quest 2 (`hollywood`) v2.10.0 OTA build `52371960014500150` (user-supplied) |

## Installation

### 1. Download the open-source release files

From [Releases](https://github.com/WolalaQAQ/PicoHandEnhance/releases), download:
- `PicoHandEnhance-base-v1.0.0.zip` (base Magisk module without proprietary assets)
- `PicoHandEnhance-v1.0.0.apk` (rootless companion app)
- `prepare_assets.py` (or use `scripts/prepare_assets.py` from this repository)

Install `numpy` on your PC if needed:

```bash
pip install numpy
```

### 2. Obtain your Quest 2 firmware source

`prepare_assets.py` needs the 7 hand-tracking files from Quest 2 (`hollywood`) build `52371960014500150` and validates their SHA-256 digests before packing. You can provide any of the following sources:

- **Direct OTA URL (`--quest-url`)**: Recommended community Quest firmware archive: [cocaine.trade](https://cocaine.trade/) (locate the Quest 2 `hollywood` full OTA build `52371960014500150` and copy its direct ZIP URL). Because `prepare_assets.py` uses HTTP Range requests to read only the required ext4 blocks from the `odm` partition, it downloads roughly 10–15 MB instead of the full 1.1 GB archive.
- **Local OTA ZIP (`--quest-ota`)**: Point to a locally downloaded Quest 2 OTA ZIP file.
- **Local extracted directory (`--quest-dir`)**: Point to a local `odm/` or `etc/handtracking/runtime/` directory pulled from your own Quest 2.

### 3. Prepare the ready-to-flash Magisk ZIP

Connect your PICO 4 Pro via ADB (used once to read the HTA opcode table from `/vendor/lib64/libhta_hexagon_runtime.so` into a temporary file that is immediately removed), then run one of the commands below:

```bash
# Option A: Stream only needed blocks from a user-supplied Quest 2 OTA URL
python prepare_assets.py \
  --quest-url "<YOUR_QUEST2_HOLYWOOD_52371960014500150_OTA_URL>" \
  --base-zip PicoHandEnhance-base-v1.0.0.zip \
  --out-zip PicoHandEnhance-v1.0.0-ready.zip

# Option B: Extract lazily from a local Quest 2 OTA ZIP
python prepare_assets.py \
  --quest-ota /path/to/quest2_hollywood_52371960014500150.zip \
  --base-zip PicoHandEnhance-base-v1.0.0.zip \
  --out-zip PicoHandEnhance-v1.0.0-ready.zip

# Option C: Pack from an already extracted Quest 2 runtime directory
python prepare_assets.py \
  --quest-dir /path/to/etc/handtracking/runtime \
  --base-zip PicoHandEnhance-base-v1.0.0.zip \
  --out-zip PicoHandEnhance-v1.0.0-ready.zip
```

If you already pulled `/vendor/lib64/libhta_hexagon_runtime.so` locally, pass `--pico-hta-so /path/to/libhta_hexagon_runtime.so` to run completely offline without ADB.

### 4. Flash the module and install the companion app

1. Flash `PicoHandEnhance-v1.0.0-ready.zip` in **Magisk** on your PICO 4 Pro. During installation, `customize.sh` automatically backs up your headset's genuine stock `/system/lib64/libHandTracking.so` to `libHandTracking_orig.so` inside the module.
2. Install the companion app:
   ```bash
   adb install -r PicoHandEnhance-v1.0.0.apk
   ```
3. Reboot the headset once so Magisk mounts `libHandTracking.so` and the 64/32-bit `libopenxr_forwardloader.so` cleanly into `zygote` and `pvrtrackingservice`.

## Companion App

Open **PicoHandEnhance** in the headset launcher to:
- View live `pvrtrackingservice` PID, active/desired backend, Quest HTA readiness, and OpenXR multimodal mount state.
- Hot-switch between **Quest 2 v2.10.0** and **Stock PICO** hand tracking.
- Tune detection cadence (`det_interval`: every 1 / 2 / 3 / 4 frames).
- Toggle system-wide OpenXR multimodal support, held-hand suppression, and suppression radius (`10` / `13` / `16` / `20` cm).
- Reset online hand calibration, retry backend initialization, or restart `pvrtrackingservice`.

## Building from Source

The cross-platform build script compiles all native libraries (using a clean-room compile-time ABI stub for `libtianti_shm_dynamic.so`), runs ELF/ABI verification, signs `PicoHandEnhance.apk`, embeds the signing certificate's SHA-256 into `pico_hand_panel`, and packs the base Magisk ZIP.

Prerequisites: Android NDK `26.1.10909125`, Android SDK Platform `android-35` + Build-Tools `35.0.0`, JDK 17+, and Python 3.10+.

```bash
# Local development build (generates an ephemeral keystore under build/)
python scripts/build.py --allow-ephemeral-keystore --test-host

# Production build with your own persistent keystore
python scripts/build.py \
  --keystore /path/to/release.keystore \
  --ks-pass "<STORE_PASS>" \
  --key-alias "<KEY_ALIAS>" \
  --key-pass "<KEY_PASS>" \
  --test-host

# Verify repository hygiene, release boundaries, and Python unit tests
python scripts/check_repo.py --base-zip build/release/PicoHandEnhance-base-v1.0.0.zip
python -m unittest discover -s tests -p "test_*.py" -v
```

### GitHub Actions Release Secrets

Pushing a tag `vX.Y.Z` (matching `version=X.Y.Z` in `magisk/module.prop`, `app/AndroidManifest.xml`, and both changelogs) triggers `.github/workflows/release.yml`. Configure these repository secrets before publishing a signed tag:
- `PHE_KEYSTORE_BASE64`: Base64-encoded PKCS12/JKS signing keystore
- `PHE_KEYSTORE_PASS`: Keystore password
- `PHE_KEY_ALIAS`: Key alias
- `PHE_KEY_PASS`: Key password (optional if identical to `PHE_KEYSTORE_PASS`)

## Uninstall & Rollback

1. Remove or disable **PicoHandEnhance** in Magisk Manager and reboot.
2. Uninstall the companion app (`com.pico.handenhance`) if no longer needed.

Because all system overrides are mounted via Magisk, disabling or removing the module restores the stock PICO hand-tracking and OpenXR libraries cleanly on the next boot.

## License

[MIT](LICENSE)
