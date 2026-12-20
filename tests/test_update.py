import io
import struct
import unittest
import zipfile
import zlib

from legochess_setup.update import load_update_payload, scan_local_zip_entries


def _raw_deflate(data: bytes) -> bytes:
    compressor = zlib.compressobj(9, zlib.DEFLATED, -15)
    return compressor.compress(data) + compressor.flush()


def _local_entry(name: str, data: bytes, *, crc: int | None = None) -> bytes:
    compressed = _raw_deflate(data)
    if crc is None:
        crc = zlib.crc32(data) & 0xFFFFFFFF
    header = struct.pack(
        "<H H H H H I I I H H",
        20,
        0,
        8,
        0,
        0,
        crc,
        len(compressed),
        len(data),
        len(name.encode("ascii")),
        0,
    )
    return b"PK\x03\x04" + header + name.encode("ascii") + compressed


class UpdateTests(unittest.TestCase):
    def test_scanning_installer_style_payload(self):
        blob = (
            b"junk" + _local_entry("one.txt", b"hello") + b"junk"
            + _local_entry("two.bin", b"goodbye")
        )
        files = {item.name: item.data for item in scan_local_zip_entries(blob)}
        self.assertEqual(files, {"one.txt": b"hello", "two.bin": b"goodbye"})

    def test_bad_crc_is_skipped(self):
        blob = _local_entry("bad.txt", b"hello", crc=0x12345678)
        self.assertEqual(scan_local_zip_entries(blob), [])

    def test_not_a_zip_returns_empty(self):
        self.assertEqual(scan_local_zip_entries(b"nothing here" * 20), [])

    def test_finds_payload_nested_in_standard_zip(self):
        update = _local_entry("Lego Chess.exe", b"MZ-update") + _local_entry(
            "puzzles2.cdf", b"data"
        )
        outer = io.BytesIO()
        with zipfile.ZipFile(outer, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("readme.txt", "read me")
            archive.writestr("Upgrade206b_int.exe", update)
        payload = load_update_payload(
            outer.getvalue(), ["Lego Chess.exe", "puzzles2.cdf"]
        )
        self.assertEqual(payload["lego chess.exe"].data, b"MZ-update")
        self.assertEqual(payload["puzzles2.cdf"].data, b"data")


if __name__ == "__main__":
    unittest.main()
