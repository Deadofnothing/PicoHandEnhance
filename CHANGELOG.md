# Changelog

## [1.0.0] - 2026-12-02

### Features
- **Hot-switchable dual-engine hand tracking (`libHandTracking.so`)**: Runs Quest 2 v2.10.0 (`DETV62` + `DPEV30MG` on Qualcomm Hexagon HTA + `MGV30MG` causal TCN on CPU) natively on PICO 4 and PICO Neo 3 (`PICO OS 5.13.7`), with instant runtime hot-switching back and forth to stock PICO hand tracking (`libHandTracking_orig.so`) and configurable detection cadence (`det_interval`).
- **System-wide OpenXR multimodal layer (`libopenxr_forwardloader.so`, 64-bit & 32-bit)**: Exposes `XR_META_simultaneous_hands_and_controllers` on top of PICO's OpenXR runtime with configurable held-hand suppression distance and transparent passthrough when a runtime natively provides the extension.
- **Rootless companion app (`com.pico.handenhance`) & privileged mailbox daemon (`pico_hand_panel`)**: Zero-permission companion APK communicating over an app-sandbox `QHS1` file mailbox verified by UID, inode, and compile-time pinned signing certificate SHA-256.
- **Zero-binary open-source distribution & local asset preparation (`scripts/prepare_assets.py`)**: Pure-Python + NumPy extractor (no PyTorch dependency) supporting local extracted directories, local Quest 2 OTA ZIPs, and user-supplied HTTP Range URLs, plus automatic Magisk `customize.sh` backup of stock `libHandTracking.so` on device.

### Design Rationale
- **Compile-time ABI stub for `libtianti_shm_dynamic.so`**: Keeps the repository and GitHub Releases free of any proprietary PICO libraries while linking against the exact `waterdrop::NamedSharedMemoryHolder` ABI exported on device.
- **Pure-Python lazy ext4 + OTA reader**: Reads only the handful of compressed `odm` blocks containing the 7 Quest 2 handtracking files rather than unpacking a full multi-gigabyte OTA archive.
- **Compile-time certificate pinning**: `scripts/build.py` extracts the signing certificate SHA-256 from whichever keystore signs the companion APK and compiles it directly into `pico_hand_panel`, preserving strict authentication for both official releases and self-built forks.

### Notes & Caveats
- Verified on **PICO 4 Pro**, **PICO 4** and **PICO Neo 3** running **PICO OS 5.13.7** (Magisk, SELinux Enforcing) with Quest 2 `hollywood` build `52371960014500150` assets.
- The base Magisk ZIP published on GitHub Releases intentionally omits proprietary Meta/PICO binaries; run `scripts/prepare_assets.py` to inject your locally obtained Quest 2 runtime assets before flashing.
