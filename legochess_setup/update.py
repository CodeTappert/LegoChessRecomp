"""Extract the embedded game files from the official 2.06B update package.

The update's outer InstallShield executable is not a standard ZIP from Python's
point of view: it contains several embedded ZIP file records.  We therefore
locate local file headers, validate and decompress each one, and only then
consider standard ZIP nesting (for example the distributed Patch-206b.zip that
contains Upgrade206b_int.exe).
"""

from __future__ import annotations

import io
import struct
import zipfile
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

LOCAL_HEADER = b"PK\x03\x04"
LOCAL_STRUCT = struct.Struct("<HHHHHIIIHH")
MAX_ENTRY_SIZE = 512 * 1024 * 1024
MAX_ZIP_MEMBER_SIZE = 64 * 1024 * 1024
MAX_RECURSION = 3


class UpdateError(ValueError):
    """Raised when no supported update payload can be found."""


@dataclass(frozen=True)
class PatchFile:
    name: str
    data: bytes

    @property
    def size(self) -> int:
        return len(self.data)


def scan_local_zip_entries(data: bytes) -> list[PatchFile]:
    """Return all valid local ZIP entries found by scanning raw bytes.

    No central directory is required.
    """
    found: list[PatchFile] = []
    search = 0
    n = len(data)
    while True:
        offset = data.find(LOCAL_HEADER, search)
        if offset < 0:
            break
        search = offset + 1
        if offset + 30 > n:
            continue
        try:
            (
                _version,
                flags,
                method,
                _mod_time,
                _mod_date,
                crc,
                compressed_size,
                uncompressed_size,
                name_len,
                extra_len,
            ) = LOCAL_STRUCT.unpack_from(data, offset + 4)
        except struct.error:
            continue
        if method not in (0, 8):
            continue
        if flags & 0x08:
            # Sizes are in a trailing data descriptor; not used by this patch.
            continue
        if name_len == 0:
            continue
        name_start = offset + 30
        name_end = name_start + name_len
        data_start = name_end + extra_len
        data_end = data_start + compressed_size
        if data_end > n:
            continue
        if uncompressed_size > MAX_ENTRY_SIZE or compressed_size > MAX_ENTRY_SIZE:
            continue
        raw_name = data[name_start:name_end]
        if flags & 0x800:
            try:
                name = raw_name.decode("utf-8")
            except UnicodeDecodeError:
                continue
        else:
            name = raw_name.decode("cp437", "replace")
        compressed = data[data_start:data_end]
        try:
            if method == 0:
                unpacked = compressed
            else:
                unpacked = zlib.decompress(compressed, -15)
        except zlib.error:
            continue
        if len(unpacked) != uncompressed_size:
            continue
        if crc and (zlib.crc32(unpacked) & 0xFFFFFFFF) != crc:
            continue
        found.append(PatchFile(name=name, data=unpacked))
    return found


def _zip_members(data: bytes) -> list[PatchFile]:
    """Read members of a standard ZIP, with a size guard."""
    try:
        archive = zipfile.ZipFile(io.BytesIO(data))
    except (zipfile.BadZipFile, OSError):
        return []
    members: list[PatchFile] = []
    with archive:
        for info in archive.infolist():
            if info.is_dir() or info.file_size > MAX_ZIP_MEMBER_SIZE:
                continue
            try:
                members.append(PatchFile(name=info.filename, data=archive.read(info)))
            except (zipfile.BadZipFile, RuntimeError, OSError):
                continue
    return members


def load_update_payload(
    data: bytes,
    expected_names: Iterable[str],
    _depth: int = 0,
) -> dict[str, PatchFile]:
    """Find the update payload containing any of ``expected_names``.

    Returns a dictionary keyed by case-folded file name.  Both raw InstallShield
    executables and standard ZIPs wrapping an installer are accepted.
    """
    expected = {name.replace("\\", "/").casefold() for name in expected_names}
    direct = scan_local_zip_entries(data)
    direct_has_expected = any(
        item.name.replace("\\", "/").casefold() in expected for item in direct
    )
    if direct_has_expected:
        return {item.name.casefold(): item for item in direct}

    if _depth < MAX_RECURSION:
        for member in _zip_members(data):
            lower = member.name.casefold()
            if not lower.endswith((".exe", ".zip")):
                continue
            nested = load_update_payload(member.data, expected, _depth + 1)
            if any(
                name in expected for name in nested
            ):
                return nested

    return {item.name.casefold(): item for item in direct}


def read_patch_file(path: Path, expected_names: Iterable[str]) -> dict[str, PatchFile]:
    """Read an update installer (or a ZIP containing it) from disk."""
    data = Path(path).read_bytes()
    payload = load_update_payload(data, expected_names)
    if not payload:
        raise UpdateError(f"no ZIP-like update payload found in {path}")
    return payload
