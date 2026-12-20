import struct
import tempfile
import unittest
from pathlib import Path

from legochess_setup.cli import _extract_mainz_assets, _extract_setup_text
from legochess_setup.mainz import MainZArchive

# A tiny PKWARE DCL "implode" stream whose expansion is _PAYLOAD.
_COMPRESSED = bytes([0x00, 0x04, 0x82, 0x24, 0x25, 0x8F, 0x80, 0x7F])
_PAYLOAD = b"AIAIAIAIAIAIA"


def _archive_bytes(entries):
    folders = []
    for folder, _name, _payload, _compressed in entries:
        if folder not in folders:
            folders.append(folder)

    folder_table = b"".join(
        struct.pack("<HHH", 0, 0, len(folder.encode("latin-1")))
        + folder.encode("latin-1")
        + b"\0"
        + struct.pack("<I", 0)
        for folder in folders
    )

    folder_off = 55
    files_off = folder_off + len(folder_table)
    file_table_size = sum(
        30 + len(name.encode("latin-1")) + 13 for _folder, name, _p, _c in entries
    )
    data_off = files_off + file_table_size
    total_size = data_off + sum(len(compressed) for _f, _n, _p, compressed in entries)

    records = []
    for folder, name, payload, compressed in entries:
        name_bytes = name.encode("latin-1")
        entry_size = 30 + len(name_bytes) + 13
        records.append(
            struct.pack(
                "<B H I I I I I I H B",
                0,
                folders.index(folder),
                len(payload),
                len(compressed),
                data_off,
                0,
                0x20,
                entry_size,
                0,
                len(name_bytes),
            )
            + name_bytes
            + b"\0" * 13
        )
        data_off += len(compressed)

    header = (
        struct.pack("<H I H I H I I I", 0x5D13, 0, 0, 0, len(entries), 0, total_size, 0)
        + b"\0" * 15
        + struct.pack("<I I H I", folder_off, len(folder_table), len(folders), files_off)
    )
    assert len(header) == 55
    return header + folder_table + b"".join(records) + b"".join(
        compressed for _f, _n, _p, compressed in entries
    )


class SetupDataTests(unittest.TestCase):
    def test_setup_text_is_read_from_archive_root(self):
        archive = MainZArchive(
            _archive_bytes([("", "Text.txt", _PAYLOAD, _COMPRESSED)])
        )
        self.assertEqual(_extract_setup_text(archive), _PAYLOAD)

    def test_mainz_assets_are_installed_and_unused_plugins_are_skipped(self):
        archive = MainZArchive(
            _archive_bytes(
                [
                    ("", "Text.txt", _PAYLOAD, _COMPRESSED),
                    ("", "keep.txt", _PAYLOAD, _COMPRESSED),
                    ("dir", "nested.txt", _PAYLOAD, _COMPRESSED),
                    ("", "KLIB_Glide_PlugIn.dll", _PAYLOAD, _COMPRESSED),
                    ("V1 Glide Plugin", "KLIB_Glide_PlugIn.dll", _PAYLOAD, _COMPRESSED),
                    ("", "KLIB_Software_Plugin.dll", _PAYLOAD, _COMPRESSED),
                ]
            )
        )
        with tempfile.TemporaryDirectory() as temp:
            game_dir = Path(temp)
            extracted = _extract_mainz_assets(archive, game_dir)

            self.assertEqual(
                extracted,
                [
                    "Text.txt",
                    "keep.txt",
                    "dir/nested.txt",
                    "KLIB_Software_Plugin.dll",
                ],
            )
            self.assertEqual((game_dir / "keep.txt").read_bytes(), _PAYLOAD)
            self.assertEqual((game_dir / "dir" / "nested.txt").read_bytes(), _PAYLOAD)
            self.assertFalse((game_dir / "KLIB_Glide_PlugIn.dll").exists())
            self.assertFalse(
                (game_dir / "V1 Glide Plugin" / "KLIB_Glide_PlugIn.dll").exists()
            )
            self.assertTrue((game_dir / "KLIB_Software_Plugin.dll").exists())


if __name__ == "__main__":
    unittest.main()
