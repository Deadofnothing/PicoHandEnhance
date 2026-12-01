<div align="center">

# PicoHandEnhance

**为 PICO 4 Pro 带来原生 Hexagon HTA 加速的 Quest 2 v2.10.0 热切换手部追踪，以及系统级 `XR_META_simultaneous_hands_and_controllers` OpenXR 多模态支持。**

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/PICO%204%20Pro-PICO%20OS%205.13.7-orange.svg)](#环境要求)
[![Releases](https://img.shields.io/github/v/release/WolalaQAQ/PicoHandEnhance)](https://github.com/WolalaQAQ/PicoHandEnhance/releases)

[English](README.md) | **简体中文**

[主要功能](#主要功能) · [安装指南](#安装指南) · [配套应用](#配套应用) · [从源码构建](#从源码构建) · [卸载与回滚](#卸载与回滚)

</div>

---

**PicoHandEnhance** 是面向 **PICO 4 Pro**（`PICO OS 5.13.7`，Magisk，SELinux Enforcing）的手部追踪增强模块。它通过双引擎路由库在骁龙 XR2 Gen 1 的 Hexagon Tensor Accelerator（HTA）上原生运行 Quest 2 v2.10.0（`DETV62 + DPEV30MG + MGV30MG`）手追流水线，同时保留随时热切回 PICO 原厂手追的能力。

本仓库与 GitHub Releases **仅分发纯开源代码与开源构建产物**，不包含任何 Meta 模型、Quest 固件文件、PICO 系统库或签名私钥。PICO 原厂 `libHandTracking.so` 会在刷入 Magisk 模块时从你的头显本机自动备份，Quest 2 运行时资产则由你在本地运行 `scripts/prepare_assets.py` 从自备固件源提取并注入模块。

## 主要功能

- **原生 Hexagon HTA 运行 Quest 2 v2.10.0 手追**：在 PICO 4 Pro 的高通 HTA 上执行 `DETV62` 手部检测与 `DPEV30MG`（`_image_encoder` + `_fusion`），在 CPU 上执行 `MGV30MG` 微手势推理，完整对接 PICO `pvrtrackingservice` ABI 与 `HandDetectToSlam` 共享内存。
- **双引擎实时热切换**：无需重启即可在 Quest 2 与 PICO 原厂手追之间切换，支持在线调节检测间隔（`det_interval`）、重置在线标定与重试后端初始化。
- **系统级 OpenXR 多模态扩展层**：通过 Magisk 挂载 64/32 位 `libopenxr_forwardloader.so`，向支持该扩展的 OpenXR 应用暴露标准 `XR_META_simultaneous_hands_and_controllers`，支持握柄手部抑制距离调节；若底层运行时已原生支持该扩展则自动透明直通。
- **免 Root 配套应用（`com.pico.handenhance`）**：零 Android 权限、零 `su`/子进程执行、零联网权限，仅通过应用沙盒内的 `QHS1` 文件邮箱与模块自带的 `pico_hand_panel` 守护进程通信，后者强制校验包 UID、目录 inode 及编译期固化的 APK 签名证书 SHA-256。

## 环境要求

| 项目 | 要求 |
| --- | --- |
| **头显** | PICO 4 Pro（Snapdragon XR2 Gen 1） |
| **系统固件** | PICO OS 5.13.7（Android 10 / API 29，`arm64-v8a`） |
| **Root** | Magisk v20.4+（支持 SELinux Enforcing） |
| **资产准备环境（PC）** | Python 3.10+、`numpy`、已连接 PICO 4 Pro 的 ADB |
| **Quest 2 固件源** | Quest 2（`hollywood`）v2.10.0 OTA 构建号 `52371960014500150`（用户自备） |

## 安装指南

### 1. 下载开源发布文件

前往 [Releases](https://github.com/WolalaQAQ/PicoHandEnhance/releases) 下载：
- `PicoHandEnhance-base-v1.0.0.zip`（不含专有资产的基础 Magisk 模块）
- `PicoHandEnhance-v1.0.0.apk`（免 Root 配套应用）
- `prepare_assets.py`（或直接使用本仓库 `scripts/prepare_assets.py`）

在电脑端安装 `numpy`（无需 PyTorch）：

```bash
pip install numpy
```

### 2. 准备 Quest 2 固件来源

`prepare_assets.py` 需要 Quest 2（`hollywood`）构建号 `52371960014500150` 中的 7 个手追运行时文件，并在打包前校验各自的 SHA-256。你可以任选以下一种来源传入脚本：

- **固件直链（`--quest-url`，最省流量）**：推荐从社区 Quest 固件归档站 [cocaine.trade](https://cocaine.trade/) 查找 Quest 2（`hollywood`）完整 OTA 构建号 `52371960014500150`，复制其 ZIP 下载直链传入 `--quest-url`。脚本通过 HTTP Range 只拉取 `odm` 分区中手追文件所在的少量 ext4 数据块，实际仅下载约 10–15 MB，无需下载完整 1.1 GB 固件包。
- **本地 OTA ZIP（`--quest-ota`）**：指向已下载到电脑本地的 Quest 2 OTA ZIP 文件，脚本按需读取，无需整包解压镜像。
- **本地已解压目录（`--quest-dir`）**：指向你从自有 Quest 2 提取的 `odm/` 或 `etc/handtracking/runtime/` 目录。

### 3. 提取资产并合成可刷入的 Magisk ZIP

通过 ADB 连接你的 PICO 4 Pro（脚本会临时读取 `/vendor/lib64/libhta_hexagon_runtime.so` 的 HTA Op 表并在解析后立即删除临时文件），然后按你的固件来源执行对应命令：

```bash
# 方式 A：填入自备 Quest 2 OTA 直链，按需 HTTP Range 提取
python prepare_assets.py \
  --quest-url "<你自行获取的 Quest 2 hollywood 52371960014500150 OTA 直链>" \
  --base-zip PicoHandEnhance-base-v1.0.0.zip \
  --out-zip PicoHandEnhance-v1.0.0-ready.zip

# 方式 B：从本地 Quest 2 OTA ZIP 惰性提取
python prepare_assets.py \
  --quest-ota /path/to/quest2_hollywood_52371960014500150.zip \
  --base-zip PicoHandEnhance-base-v1.0.0.zip \
  --out-zip PicoHandEnhance-v1.0.0-ready.zip

# 方式 C：从本地已解压的 Quest 2 手追运行时目录打包
python prepare_assets.py \
  --quest-dir /path/to/etc/handtracking/runtime \
  --base-zip PicoHandEnhance-base-v1.0.0.zip \
  --out-zip PicoHandEnhance-v1.0.0-ready.zip
```

如果你本地已有从 PICO 4 Pro 拉取的 `libhta_hexagon_runtime.so`，也可以加上 `--pico-hta-so /path/to/libhta_hexagon_runtime.so` 完全离线运行。

### 4. 刷入模块并安装配套应用

1. 将生成的 `PicoHandEnhance-v1.0.0-ready.zip` 复制到头显，在 **Magisk** 中刷入。刷入时 `customize.sh` 会自动把你本机原厂 `/system/lib64/libHandTracking.so` 备份为模块内的 `libHandTracking_orig.so`，供热切回原厂使用。
2. 安装免 Root 配套应用：
   ```bash
   adb install -r PicoHandEnhance-v1.0.0.apk
   ```
3. 重启头显一次，使 Magisk 将 `libHandTracking.so` 与 64/32 位 `libopenxr_forwardloader.so` 挂载进 `zygote` 和 `pvrtrackingservice`。

## 配套应用

在头显应用列表中打开 **PicoHandEnhance** 即可：
- 实时查看 `pvrtrackingservice` 进程状态、当前生效引擎、Quest HTA 就绪度及 OpenXR 多模态层挂载状态。
- 一键热切换 **Quest 2 v2.10.0** 与 **PICO 原厂** 手部追踪。
- 调节检测间隔（`det_interval`：每 1 / 2 / 3 / 4 帧检测一次）。
- 开关系统级 OpenXR 多模态扩展、握柄手部抑制与抑制半径（`10` / `13` / `16` / `20` cm）。
- 重置在线手部标定、重试后端初始化或重启 `pvrtrackingservice`。

## 从源码构建

跨平台构建脚本 `scripts/build.py` 会通过纯空壳 ABI Stub 链接 `libHandTracking.so`、编译 64/32 位 `libopenxr_forwardloader.so`、执行严格的 ELF/ABI 校验、签名 `PicoHandEnhance.apk` 并将其证书 SHA-256 自动编入 `pico_hand_panel`，最终打包出不含任何专有文件的基础 Magisk ZIP。

构建依赖：Android NDK `26.1.10909125`、Android SDK Platform `android-35` 与 Build-Tools `35.0.0`、JDK 17+、Python 3.10+。

```bash
# 本地开发构建（在 build/ 下自动生成临时测试 keystore）
python scripts/build.py --allow-ephemeral-keystore --test-host

# 使用自有持久化 keystore 的正式构建
python scripts/build.py \
  --keystore /path/to/release.keystore \
  --ks-pass "<STORE_PASS>" \
  --key-alias "<KEY_ALIAS>" \
  --key-pass "<KEY_PASS>" \
  --test-host

# 运行仓库边界校验与单元测试
python scripts/check_repo.py --base-zip build/release/PicoHandEnhance-base-v1.0.0.zip
python -m unittest discover -s tests -p "test_*.py" -v
```

### GitHub Actions 自动发布配置

推送符合 `magisk/module.prop`、`app/AndroidManifest.xml` 与双语 `CHANGELOG` 版本号的 `vX.Y.Z` tag 时，`.github/workflows/release.yml` 会自动构建并发布 GitHub Release。正式发版前请在仓库 Settings → Secrets and variables → Actions 中配置：
- `PHE_KEYSTORE_BASE64`：Base64 编码的 PKCS12/JKS 签名 keystore
- `PHE_KEYSTORE_PASS`：keystore 密码
- `PHE_KEY_ALIAS`：签名密钥别名
- `PHE_KEY_PASS`：密钥密码（与 `PHE_KEYSTORE_PASS` 相同时可省略）

## 卸载与回滚

1. 在 Magisk Manager 中禁用或卸载 **PicoHandEnhance** 模块并重启头显。
2. 如不再需要，卸载配套应用 `com.pico.handenhance`。

所有系统库覆盖均通过 Magisk 挂载实现，卸载模块并重启后即可完整恢复 PICO 原厂手追与 OpenXR 运行时。

## 开源协议

[MIT](LICENSE)
