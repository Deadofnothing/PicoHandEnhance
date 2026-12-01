import hashlib
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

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


class TestRepoBoundaries(unittest.TestCase):
    def test_repo_tree_and_metadata(self) -> None:
        self.assertEqual(check_repo.check_repo_tree(), [])
        self.assertEqual(check_repo.check_metadata_consistency(), [])


if __name__ == "__main__":
    unittest.main()
