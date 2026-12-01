import builtins
import hashlib
import http.client
import io
import struct
import subprocess
import sys
import tempfile
import unittest
import urllib.error
import zipfile
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "scripts"))

import check_repo
import prepare_assets


class TestPrepareAssets(unittest.TestCase):
    def test_msgpack_roundtrip(self) -> None:
        # {"a": [1, -2, True, False, None, "ok"]}
        payload = bytes(
            [
                0x81,
                0xA1, ord("a"),
                0x96,
                0x01,
                0xFE,
                0xC3,
                0xC2,
                0xC0,
                0xA2, ord("o"), ord("k"),
            ]
        )
        self.assertEqual(prepare_assets.unpack_msgpack(payload), {"a": [1, -2, True, False, None, "ok"]})

    def test_find_payload_bin_in_zip(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            zp = Path(td) / "ota.zip"
            payload_data = b"CrAU" + b"\x00" * 120
            with zipfile.ZipFile(zp, "w", compression=zipfile.ZIP_STORED) as zf:
                zf.writestr("META-INF/com/android/metadata", b"ota-type=AB\n")
                zf.writestr("payload.bin", payload_data)

            src, fh = prepare_assets.open_local_range_source(zp)
            try:
                off, sz = prepare_assets.find_payload_bin_offset_in_zip(src)
                self.assertEqual(sz, len(payload_data))
                self.assertEqual(src.read_at(off, 4), b"CrAU")
            finally:
                fh.close()

    def test_load_op_table_from_synthetic_elf64(self) -> None:
        # Minimal ELF64 with 1 PT_LOAD, .shstrtab, .dynstr, .dynsym, .rela.dyn, and 2 op strings.
        # Layout:
        #   0x0000: ELF header (64 B)
        #   0x0040: PT_LOAD (56 B) covering [0x0000 .. 0x0400)
        #   0x0100: op table (2 x 8B pointers)
        #   0x0120: strings ("INPUT\0OUTPUT\0")
        #   0x0140: .dynstr ("\0hta_hexagon_nn_op_names\0")
        #   0x0180: .dynsym (2 entries x 24B)
        #   0x01C0: .rela.dyn (2 entries x 24B, R_AARCH64_RELATIVE = 1027)
        #   0x0200: .shstrtab ("\0.shstrtab\0.dynstr\0.dynsym\0.rela.dyn\0")
        #   0x0240: 5 section headers x 64B = 320B -> ends at 0x0380
        buf = bytearray(0x400)
        # ELF header
        buf[0:16] = b"\x7fELF\x02\x01\x01" + b"\x00" * 9
        struct.pack_into("<HHIQQQIHHHHHH", buf, 16, 3, 183, 1, 0, 0x40, 0x240, 0, 64, 56, 1, 64, 5, 1)
        # PT_LOAD
        struct.pack_into("<IIQQQQQQ", buf, 0x40, 1, 5, 0, 0, 0, 0x400, 0x400, 0x1000)
        # Op strings at 0x120
        buf[0x120 : 0x120 + 13] = b"INPUT\x00OUTPUT\x00"
        # .dynstr at 0x140
        dynstr = b"\x00hta_hexagon_nn_op_names\x00"
        buf[0x140 : 0x140 + len(dynstr)] = dynstr
        # .dynsym at 0x180 (entry 0 null, entry 1 hta_hexagon_nn_op_names at VA 0x100, size 16)
        struct.pack_into("<IBBHQQ", buf, 0x180 + 24, 1, 0x11, 0, 1, 0x100, 16)
        # .rela.dyn at 0x1C0 (two R_AARCH64_RELATIVE entries)
        struct.pack_into("<QQq", buf, 0x1C0, 0x100, 1027, 0x120)
        struct.pack_into("<QQq", buf, 0x1C0 + 24, 0x108, 1027, 0x126)
        # .shstrtab at 0x200
        shstr = b"\x00.shstrtab\x00.dynstr\x00.dynsym\x00.rela.dyn\x00"
        buf[0x200 : 0x200 + len(shstr)] = shstr
        # Section headers at 0x240: 0=NULL, 1=.shstrtab, 2=.dynstr, 3=.dynsym, 4=.rela.dyn
        struct.pack_into("<IIQQQQIIQQ", buf, 0x240 + 64 * 1, 1, 3, 0, 0, 0x200, len(shstr), 0, 0, 1, 0)
        struct.pack_into("<IIQQQQIIQQ", buf, 0x240 + 64 * 2, 11, 3, 0, 0, 0x140, len(dynstr), 0, 0, 1, 0)
        struct.pack_into("<IIQQQQIIQQ", buf, 0x240 + 64 * 3, 19, 11, 0, 0, 0x180, 48, 2, 0, 8, 24)
        struct.pack_into("<IIQQQQIIQQ", buf, 0x240 + 64 * 4, 27, 4, 0, 0, 0x1C0, 48, 3, 0, 8, 24)

        table = prepare_assets.load_op_table_from_elf64(bytes(buf))
        self.assertEqual(table, {"HTA_OP_INPUT": 0, "HTA_OP_OUTPUT": 1})

    def test_inject_into_base_zip(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td) / "base.zip"
            out = Path(td) / "ready.zip"
            with zipfile.ZipFile(base, "w") as zf:
                zf.writestr("module.prop", "id=pico_hand_enhance\n")
            assets = {
                "detv62_hta.qhta": b"QHTA1",
                "dpe30_image_encoder.qhta": b"QHTA2",
                "dpe30_fusion.qhta": b"QHTA3",
                "quest_dpe30_cpu.qbin": b"QBIN1",
            }
            prepare_assets.inject_into_base_zip(base, out, assets)
            with zipfile.ZipFile(out, "r") as zf:
                self.assertIn("module.prop", zf.namelist())
                for k, v in assets.items():
                    arc = f"system/etc/pxr/handtracking/quest/{k}"
                    self.assertEqual(hashlib.sha256(zf.read(arc)).hexdigest(), hashlib.sha256(v).hexdigest())

    def test_validate_base_zip(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)

            # Valid PicoHandEnhance base ZIP
            good = root / "PicoHandEnhance-base-v1.0.0.zip"
            with zipfile.ZipFile(good, "w") as zf:
                zf.writestr("module.prop", "id=pico_hand_enhance\nversion=v1.0.0\n")
                zf.writestr("system/lib64/libHandTracking.so", b"\x7fELF")
            prepare_assets.validate_base_zip(good)

            # Missing file
            with self.assertRaises(FileNotFoundError):
                prepare_assets.validate_base_zip(root / "does_not_exist.zip")

            # Not a valid ZIP
            bad_zip = root / "not_a_zip.zip"
            bad_zip.write_bytes(b"plain text")
            with self.assertRaisesRegex(ValueError, "not a valid ZIP"):
                prepare_assets.validate_base_zip(bad_zip)

            # Quest OTA ZIP passed by mistake
            ota_zip = root / "quest2_ota.zip"
            with zipfile.ZipFile(ota_zip, "w") as zf:
                zf.writestr("payload.bin", b"CrAU")
            with self.assertRaisesRegex(ValueError, "--quest-ota"):
                prepare_assets.validate_base_zip(ota_zip)

            # Unrelated Magisk module ZIP
            other_mod = root / "other_module.zip"
            with zipfile.ZipFile(other_mod, "w") as zf:
                zf.writestr("module.prop", "id=other_module\n")
                zf.writestr("system/lib64/libHandTracking.so", b"\x7fELF")
            with self.assertRaisesRegex(ValueError, "id=pico_hand_enhance"):
                prepare_assets.validate_base_zip(other_mod)

            # Missing libHandTracking.so
            missing_so = root / "missing_so.zip"
            with zipfile.ZipFile(missing_so, "w") as zf:
                zf.writestr("module.prop", "id=pico_hand_enhance\n")
            with self.assertRaisesRegex(ValueError, "libHandTracking.so"):
                prepare_assets.validate_base_zip(missing_so)

    def test_select_adb_serial(self) -> None:
        # Single device selected automatically
        single = "List of devices attached\nDEVICE_ONLY_01\tdevice model:A8110 device:PICOA8110\n"
        self.assertEqual(prepare_assets.select_adb_serial(single), "DEVICE_ONLY_01")

        # Multiple devices: prefer PICO 4 Pro (model:A8110)
        multi_model = (
            "* daemon started successfully\n"
            "List of devices attached\n"
            "emulator-5554          device product:sdk_gphone model:Pixel_8 device:emu64\n"
            "USB_PICO_001           device product:A8110 model:A8110 device:PICOA8110 transport_id:2\n"
        )
        self.assertEqual(prepare_assets.select_adb_serial(multi_model), "USB_PICO_001")

        # Multiple devices: prefer PICO 4 Pro (device:PICOA8110)
        multi_dev = (
            "List of devices attached\n"
            "OTHER_PHONE_01         device model:Pixel_8 device:shiba\n"
            "198.51.100.42:5555     device device:PICOA8110 transport_id:5\n"
        )
        self.assertEqual(prepare_assets.select_adb_serial(multi_dev), "198.51.100.42:5555")

        # USB + wireless of PICO 4 Pro: prefer USB serial
        usb_and_tcp = (
            "List of devices attached\n"
            "198.51.100.42:5555     device product:A8110 model:A8110 device:PICOA8110 transport_id:2\n"
            "USB_PICO_001           device product:A8110 model:A8110 device:PICOA8110 transport_id:1\n"
        )
        self.assertEqual(prepare_assets.select_adb_serial(usb_and_tcp), "USB_PICO_001")

        # No online devices
        no_online = "List of devices attached\nUSB_PICO_001\tunauthorized\n"
        with self.assertRaisesRegex(RuntimeError, "--serial.*--pico-hta-so"):
            prepare_assets.select_adb_serial(no_online)

        # Ambiguous non-PICO devices
        ambig_other = (
            "List of devices attached\n"
            "PHONE_A\tdevice model:Pixel_7\n"
            "PHONE_B\tdevice model:Pixel_8\n"
        )
        with self.assertRaisesRegex(RuntimeError, "--serial.*--pico-hta-so"):
            prepare_assets.select_adb_serial(ambig_other)

        # Ambiguous multiple USB PICO devices
        ambig_pico = (
            "List of devices attached\n"
            "USB_PICO_001\tdevice model:A8110 device:PICOA8110\n"
            "USB_PICO_002\tdevice model:A8110 device:PICOA8110\n"
        )
        with self.assertRaisesRegex(RuntimeError, "--serial.*--pico-hta-so"):
            prepare_assets.select_adb_serial(ambig_pico)

    def test_pull_pico_hta_so_via_adb_fallbacks_and_missing_bin(self) -> None:
        fake_elf = b"\x7fELF\x02\x01\x01" + b"\x00" * 64

        # Missing adb executable
        with mock.patch("subprocess.run", side_effect=FileNotFoundError("adb")):
            with self.assertRaisesRegex(RuntimeError, "Platform-Tools.*--adb.*--pico-hta-so"):
                prepare_assets.pull_pico_hta_so_via_adb("adb", "USB_PICO_001")

        # Direct exec-out cat succeeds
        with mock.patch(
            "subprocess.run",
            return_value=subprocess.CompletedProcess(["adb"], 0, stdout=fake_elf, stderr=b""),
        ) as m_run:
            self.assertEqual(prepare_assets.pull_pico_hta_so_via_adb("adb", "USB_PICO_001"), fake_elf)
            self.assertEqual(m_run.call_count, 1)
            self.assertIn("exec-out", m_run.call_args.args[0])

        # Direct exec-out cat returns non-ELF -> falls back to su -c
        side_effects = [
            subprocess.CompletedProcess(["adb"], 1, stdout=b"cat: Permission denied", stderr=b""),
            subprocess.CompletedProcess(["adb"], 0, stdout=fake_elf, stderr=b""),
        ]
        with mock.patch("subprocess.run", side_effect=side_effects) as m_run:
            self.assertEqual(prepare_assets.pull_pico_hta_so_via_adb("adb", "USB_PICO_001"), fake_elf)
            self.assertEqual(m_run.call_count, 2)
            self.assertIn("su", m_run.call_args_list[1].args[0])

    def test_delta_ota_op_types_raise_friendly_error(self) -> None:
        dummy_src = prepare_assets.ByteRangeSource(0, lambda _o, _l: b"")
        for op_type in (4, 5, 7, 9, 10, 11, 12, 13):
            part = {
                "name": "odm",
                "new_size": 4096,
                "ops": [{"type": op_type, "data_offset": 0, "data_length": 0, "dst_extents": [(0, 1)]}],
            }
            lazy = prepare_assets.LazyOtaPartition(dummy_src, 0, 4096, part)
            with self.assertRaisesRegex(ValueError, r"full Quest 2 \(hollywood\) OTA ZIP.*delta"):
                lazy._decompress_op(0)

    def test_default_out_zip_path(self) -> None:
        self.assertEqual(
            prepare_assets.default_out_zip_path(Path("PicoHandEnhance-base-v1.0.0.zip")),
            Path("PicoHandEnhance-v1.0.0-ready.zip"),
        )
        self.assertEqual(
            prepare_assets.default_out_zip_path(Path("release/PicoHandEnhance-base-v2.1.0.zip")),
            Path("release/PicoHandEnhance-v2.1.0-ready.zip"),
        )
        self.assertEqual(
            prepare_assets.default_out_zip_path(Path("custom.zip")),
            Path("custom-ready.zip"),
        )

    def test_http_range_source_resilience(self) -> None:
        class _FakeResp:
            def __init__(self, status: int, headers: dict[str, str], body: bytes, final_url: str):
                self.status = status
                self.headers = headers
                self._body = body
                self._final_url = final_url

            def geturl(self) -> str:
                return self._final_url

            def read(self) -> bytes:
                return self._body

            def __enter__(self) -> "_FakeResp":
                return self

            def __exit__(self, *_args) -> bool:
                return False

        # Reject text/html webpage URL
        html_resp = _FakeResp(200, {"Content-Type": "text/html; charset=utf-8"}, b"<html>", "https://example.test/page")
        with mock.patch("urllib.request.urlopen", return_value=html_resp):
            with self.assertRaisesRegex(RuntimeError, "HTML webpage.*--quest-ota"):
                prepare_assets.open_http_range_source("https://example.test/page")

        # Handle Content-Range: bytes 0-0/* without ValueError
        star_resp = _FakeResp(206, {"Content-Type": "application/zip", "Content-Range": "bytes 0-0/*"}, b"P", "https://example.test/ota.zip")
        with mock.patch("urllib.request.urlopen", return_value=star_resp):
            with self.assertRaisesRegex(RuntimeError, "known file size"):
                prepare_assets.open_http_range_source("https://example.test/ota.zip")

        # Wrap HTTP 403 cleanly with --quest-ota hint
        err_403 = urllib.error.HTTPError("https://example.test/ota.zip", 403, "Forbidden", {}, io.BytesIO(b""))
        with mock.patch("urllib.request.urlopen", side_effect=err_403):
            with self.assertRaisesRegex(RuntimeError, "HTTP 403.*--quest-ota"):
                prepare_assets.open_http_range_source("https://example.test/ota.zip")

        # Cache redirected URL & retry transient 503 and IncompleteRead
        seen_urls: list[str] = []
        responses = [
            _FakeResp(206, {"Content-Type": "application/zip", "Content-Range": "bytes 0-0/10"}, b"0", "https://cdn.example.test/final.zip"),
            urllib.error.HTTPError("https://cdn.example.test/final.zip", 503, "Unavailable", {}, io.BytesIO(b"")),
            http.client.IncompleteRead(b"ab", 2),
            _FakeResp(206, {"Content-Type": "application/zip", "Content-Range": "bytes 2-5/10"}, b"abcd", "https://cdn.example.test/final.zip"),
        ]

        def _fake_urlopen(req, timeout=60):
            seen_urls.append(req.full_url)
            nxt = responses.pop(0)
            if isinstance(nxt, Exception):
                raise nxt
            return nxt

        with mock.patch("urllib.request.urlopen", side_effect=_fake_urlopen), mock.patch("time.sleep") as m_sleep:
            src = prepare_assets.open_http_range_source("https://example.test/redirect")
            self.assertEqual(src.size, 10)
            self.assertEqual(src.read_at(2, 4), b"abcd")
            self.assertEqual(seen_urls[0], "https://example.test/redirect")
            self.assertEqual(seen_urls[1:], ["https://cdn.example.test/final.zip"] * 3)
            self.assertEqual([c.args[0] for c in m_sleep.call_args_list], [1, 2])

    def test_deferred_numpy_import_error(self) -> None:
        real_import = builtins.__import__

        def _block_numpy(name, *args, **kwargs):
            if name == "numpy":
                raise ImportError("No module named 'numpy'")
            return real_import(name, *args, **kwargs)

        with mock.patch.dict(sys.modules, {"numpy": None}), mock.patch.object(
            builtins, "__import__", side_effect=_block_numpy
        ):
            with self.assertRaisesRegex(RuntimeError, "pip install numpy"):
                prepare_assets._require_numpy()


class TestRepoBoundaries(unittest.TestCase):
    def test_repo_tree_and_metadata(self) -> None:
        self.assertEqual(check_repo.check_repo_tree(), [])
        self.assertEqual(check_repo.check_metadata_consistency(), [])


if __name__ == "__main__":
    unittest.main()
