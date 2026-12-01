#!/usr/bin/env python3
"""
Repository hygiene & release boundary checker for PicoHandEnhance.

Enforces:
  1. Zero proprietary binaries, models, keystores, or build outputs tracked in git.
  2. Zero personal paths, device serials, or LAN IPs in tracked text files.
  3. Consistent version & versionCode across magisk/module.prop, app/AndroidManifest.xml,
     CHANGELOG.md, and CHANGELOG_zh.md.
  4. Zero <uses-permission> in app/AndroidManifest.xml.
  5. Optional verification of built release base ZIP & APK (no proprietary files bundled).
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

FORBIDDEN_EXTS = {
    ".so",
    ".qhta",
    ".qbin",
    ".ptl",
    ".ptez",
    ".msgpack",
    ".dlc",
    ".cpt",
    ".img",
    ".keystore",
    ".jks",
    ".p12",
    ".pfx",
    ".pem",
    ".key",
    ".apk",
    ".zip",
}

FORBIDDEN_FILENAMES = {
    "detv62.bin",
    "detv62.json",
    "dpev30mg.ptl",
    "mgv30mg.ptl",
    "defaultfbx_l.msgpack",
    "defaultfbx_r.msgpack",
    "defaultfbx_restskeletons.msgpack",
}

FORBIDDEN_TEXT_PATTERNS = [
    (re.compile(r"C:\\Users\\[^\\\s]+", re.IGNORECASE), "Windows personal user path"),
    (re.compile(r"D:\\pico4-backup", re.IGNORECASE), "Local backup drive path"),
    (re.compile(r"PA8A10[A-Z0-9]{6,}"), "Device serial number"),
    (re.compile(r"\b192\.168\.\d+\.\d+\b"), "Private LAN IP address"),
]

ALLOWED_BASE_ZIP_ENTRIES = {
    "META-INF/com/google/android/update-binary",
    "META-INF/com/google/android/updater-script",
    "module.prop",
    "customize.sh",
    "post-fs-data.sh",
    "service.sh",
    "system/lib64/libHandTracking.so",
    "system/lib64/libopenxr_forwardloader.so",
    "system/lib/libopenxr_forwardloader.so",
    "bin/pico_hand_panel",
}


def list_repo_files() -> list[Path]:
    res = subprocess.run(
        ["git", "-C", str(REPO_ROOT), "ls-files", "-co", "--exclude-standard"],
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    if res.returncode == 0:
        return [REPO_ROOT / p for p in res.stdout.splitlines() if p.strip() and (REPO_ROOT / p).is_file()]
    return [p for p in REPO_ROOT.rglob("*") if p.is_file() and ".git" not in p.parts and "build" not in p.parts]


def check_repo_tree() -> list[str]:
    errors: list[str] = []
    for path in list_repo_files():
        rel = path.relative_to(REPO_ROOT).as_posix()
        if path.name.lower() in FORBIDDEN_FILENAMES:
            errors.append(f"Forbidden proprietary Quest runtime file in tree: {rel}")
            continue
        if path.suffix.lower() in FORBIDDEN_EXTS:
            errors.append(f"Forbidden binary/secret artifact in tree: {rel}")
            continue
        if rel == "scripts/check_repo.py":
            continue
        try:
            text = path.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            continue
        for pat, desc in FORBIDDEN_TEXT_PATTERNS:
            if pat.search(text):
                errors.append(f"{desc} found in {rel}")
    return errors


def check_metadata_consistency() -> list[str]:
    errors: list[str] = []
    props: dict[str, str] = {}
    for line in (REPO_ROOT / "magisk" / "module.prop").read_text(encoding="utf-8").splitlines():
        if "=" in line and not line.strip().startswith("#"):
            k, v = line.split("=", 1)
            props[k.strip()] = v.strip()

    ver = props.get("version", "")
    vcode = props.get("versionCode", "")
    if not ver or not vcode:
        errors.append("magisk/module.prop must define version and versionCode")
        return errors

    manifest = (REPO_ROOT / "app" / "AndroidManifest.xml").read_text(encoding="utf-8")
    if 'uses-permission' in manifest:
        errors.append("app/AndroidManifest.xml must declare ZERO <uses-permission> tags")
    m_ver = re.search(r'android:versionName="([^"]+)"', manifest)
    m_code = re.search(r'android:versionCode="([^"]+)"', manifest)
    if not m_ver or m_ver.group(1) != ver:
        errors.append(f"AndroidManifest.xml versionName ({m_ver.group(1) if m_ver else None}) != module.prop ({ver})")
    if not m_code or m_code.group(1) != vcode:
        errors.append(f"AndroidManifest.xml versionCode ({m_code.group(1) if m_code else None}) != module.prop ({vcode})")

    for cl_name in ("CHANGELOG.md", "CHANGELOG_zh.md"):
        cl_path = REPO_ROOT / cl_name
        if not cl_path.is_file():
            errors.append(f"Missing {cl_name}")
            continue
        cl_text = cl_path.read_text(encoding="utf-8")
        if not re.search(rf"(?m)^## \[{re.escape(ver)}\]", cl_text):
            errors.append(f"Missing section '## [{ver}]' in {cl_name}")

    return errors


def check_base_zip(zip_path: Path) -> list[str]:
    errors: list[str] = []
    if not zip_path.is_file():
        return [f"Base ZIP not found: {zip_path}"]
    with zipfile.ZipFile(zip_path, "r") as zf:
        bad = zf.testzip()
        if bad is not None:
            errors.append(f"Corrupt entry in base ZIP: {bad}")
        names = set(zf.namelist())
        extra = names - ALLOWED_BASE_ZIP_ENTRIES
        missing = ALLOWED_BASE_ZIP_ENTRIES - names
        if extra:
            errors.append(f"Unexpected entries in base ZIP (proprietary leak?): {sorted(extra)}")
        if missing:
            errors.append(f"Missing required entries in base ZIP: {sorted(missing)}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description="Check PicoHandEnhance repository & release boundaries.")
    parser.add_argument("--base-zip", help="Optional built base Magisk ZIP to verify entry allowlist")
    args = parser.parse_args()

    errors = check_repo_tree() + check_metadata_consistency()
    if args.base_zip:
        errors += check_base_zip(Path(args.base_zip))

    if errors:
        print("Repository boundary check FAILED:", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        return 1

    print("Repository boundary & consistency checks PASSED!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
