import struct
import unittest

from legochess_setup.mainz import MainZArchive, MainZError

_COMPRESSED = bytes([0x00, 0x04, 0x82, 0x24, 0x25, 0x8F, 0x80, 0x7F])
_PAYLOAD = b"AIAIAIAIAIAIA"


def _archive_bytes() -> bytes:
    folder_table = struct.pack("<HHH", 0, 0, 3) + b"dir" + b"\0" + struct.pack("<I", 0)
    name = b"file.txt"
    folder_off = 55
    files_off = folder_off + len(folder_table)
    entry_size = 30 + len(name) + 13
    data_off = files_off + entry_size
    total_size = data_off + len(_COMPRESSED)

    entry = (
        struct.pack(
            "<B H I I I I I I H B",
            0,
            0,
            len(_PAYLOAD),
            len(_COMPRESSED),
            data_off,
            0,
            0x20,
            entry_size,
            0,
            len(name),
        )
        + name
        + b"\0" * 13
    )
    header = (
        struct.pack(
            "<H I H I H I I I",
            0x5D13,
            0,
            0,
            0,
            1,
            0,
            total_size,
            0,
        )
        + b"\0" * 15
        + struct.pack("<I I H I", folder_off, len(folder_table), 1, files_off)
    )
    assert len(header) == 55
    return header + folder_table + entry + _COMPRESSED


class MainZTests(unittest.TestCase):
    def setUp(self):
        self.archive = MainZArchive(_archive_bytes())

    def test_lists_entries(self):
        self.assertEqual(len(self.archive), 1)
        self.assertEqual(self.archive.entries[0].path, "dir/file.txt")
        self.assertEqual(self.archive.entries[0].size, len(_PAYLOAD))

    def test_case_insensitive_lookup_and_extraction(self):
        self.assertEqual(self.archive.extract_path("DIR\\FILE.TXT"), _PAYLOAD)

    def test_unknown_entry(self):
        with self.assertRaises(KeyError):
            self.archive.find("missing.txt")

    def test_bad_signature(self):
        with self.assertRaises(MainZError):
            MainZArchive(b"not an archive" + b"\0" * 60)


if __name__ == "__main__":
    unittest.main()
