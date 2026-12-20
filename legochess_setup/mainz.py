"""Reader for LEGO Chess ``main.z`` archives.

The container format was documented by Luigi Auriemma's QuickBMS script
``lego_chess_z.bms``; this is an independent Python implementation for the
setup tool.  All entries use PKWARE DCL "implode" compression.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from pathlib import Path

from .dcl import explode

SIGNATURE = 0x5D13
HEADER_SIZE = 55
_FOLDER_FIELDS = struct.Struct("<HHH")
_FILE_FIELDS = struct.Struct("<B H I I I I I I H B")
_U16 = struct.Struct("<H")
_U32 = struct.Struct("<I")


class MainZError(ValueError):
    """Raised when a main.z archive is malformed or unsupported."""


@dataclass(frozen=True)
class MainZEntry:
    """One file in a main.z archive."""

    path: str
    folder: str
    name: str
    size: int
    compressed_size: int
    offset: int
    crc: int
    flags: int
    entry_size: int


class MainZArchive:
    """An in-memory, read-only view of a main.z archive."""

    def __init__(self, data: bytes, source: str = "<memory>"):
        if len(data) < HEADER_SIZE:
            raise MainZError(f"{source}: file is too small to be a main.z archive")
        self._data = data
        self.source = source
        self._folders: list[str] = []
        self._entries: list[MainZEntry] = []
        self._by_path: dict[str, MainZEntry] = {}
        self._parse()

    @classmethod
    def from_path(cls, path: Path) -> "MainZArchive":
        path = Path(path)
        return cls(path.read_bytes(), source=str(path))

    @property
    def entries(self) -> tuple[MainZEntry, ...]:
        return tuple(self._entries)

    def __len__(self) -> int:
        return len(self._entries)

    def find(self, path: str) -> MainZEntry:
        """Find an entry case-insensitively.

        Both ``folder/name`` and Windows-style ``folder\\name`` are accepted.
        """
        key = _normalise_path(path).casefold()
        try:
            return self._by_path[key]
        except KeyError:
            raise KeyError(f"main.z entry not found: {path}") from None

    def has(self, path: str) -> bool:
        return _normalise_path(path).casefold() in self._by_path

    def extract(self, entry_or_path: MainZEntry | str) -> bytes:
        entry = (
            entry_or_path
            if isinstance(entry_or_path, MainZEntry)
            else self.find(entry_or_path)
        )
        compressed = self._data[entry.offset:entry.offset + entry.compressed_size]
        try:
            result = explode(compressed)
        except ValueError as exc:
            raise MainZError(
                f"{self.source}: cannot decompress {entry.path}: {exc}"
            ) from exc
        if len(result) != entry.size:
            raise MainZError(
                f"{self.source}: {entry.path} expanded to {len(result)} bytes, "
                f"expected {entry.size}"
            )
        return result

    def extract_path(self, path: str) -> bytes:
        return self.extract(self.find(path))

    def _parse(self) -> None:
        data = self._data
        (
            signature,
            _field1,
            _field2,
            _field3,
            file_count,
            _field4,
            archive_size,
            _field5,
        ) = struct.unpack_from("<HIHIHIII", data, 0)
        if signature != SIGNATURE:
            raise MainZError(
                f"{self.source}: not a main.z archive (signature {signature:#06x})"
            )
        if file_count == 0:
            raise MainZError(f"{self.source}: archive has no files")
        if archive_size > len(data):
            raise MainZError(
                f"{self.source}: header claims {archive_size} bytes but only "
                f"{len(data)} are present"
            )

        folders_off, folders_size, folder_count, files_off = struct.unpack_from(
            "<IIHI", data, 41
        )
        if folders_off + folders_size > len(data):
            raise MainZError(f"{self.source}: folder table is outside the file")
        if files_off >= len(data):
            raise MainZError(f"{self.source}: file table is outside the file")

        self._folders = self._parse_folders(folders_off, folder_count)
        self._parse_files(files_off, file_count)

    def _parse_folders(self, offset: int, count: int) -> list[str]:
        data = self._data
        pos = offset
        folders: list[str] = []
        for _ in range(count):
            if pos + _FOLDER_FIELDS.size > len(data):
                raise MainZError(f"{self.source}: truncated folder table")
            _a, _b, name_len = _FOLDER_FIELDS.unpack_from(data, pos)
            pos += _FOLDER_FIELDS.size
            if pos + name_len + 5 > len(data):
                raise MainZError(f"{self.source}: truncated folder name")
            raw = data[pos:pos + name_len]
            pos += name_len + 1 + 4          # NUL + two unused fields
            name = _normalise_path(raw.decode("latin-1"))
            folders.append(name)
        return folders

    def _parse_files(self, offset: int, count: int) -> None:
        data = self._data
        pos = offset
        for index in range(count):
            start = pos
            if pos + _FILE_FIELDS.size > len(data):
                raise MainZError(f"{self.source}: truncated file table")
            (
                marker,
                folder_index,
                size,
                compressed_size,
                data_offset,
                crc,
                flags,
                entry_size,
                _zero,
                name_len,
            ) = _FILE_FIELDS.unpack_from(data, pos)
            pos += _FILE_FIELDS.size
            if marker != 0:
                raise MainZError(
                    f"{self.source}: unexpected file-table marker {marker:#x} "
                    f"at record {index}"
                )
            if folder_index >= len(self._folders):
                raise MainZError(
                    f"{self.source}: file record {index} uses folder "
                    f"{folder_index}, but only {len(self._folders)} folders exist"
                )
            if entry_size < _FILE_FIELDS.size + name_len:
                raise MainZError(f"{self.source}: bad entry size at record {index}")
            if name_len == 0 or pos + name_len > len(data):
                raise MainZError(f"{self.source}: truncated file name")
            name = data[pos:pos + name_len].decode("latin-1")
            pos = start + entry_size
            if entry_size == 0 or start + entry_size > len(data):
                raise MainZError(f"{self.source}: bad entry size at record {index}")
            if data_offset + compressed_size > len(data):
                raise MainZError(
                    f"{self.source}: data for {name!r} is outside the archive"
                )
            folder = self._folders[folder_index]
            path = _join_path(folder, name)
            entry = MainZEntry(
                path=path,
                folder=folder,
                name=name,
                size=size,
                compressed_size=compressed_size,
                offset=data_offset,
                crc=crc,
                flags=flags,
                entry_size=entry_size,
            )
            self._entries.append(entry)
            self._by_path[_normalise_path(path).casefold()] = entry


def _normalise_path(path: str) -> str:
    path = path.replace("\\", "/")
    while path.startswith("/"):
        path = path[1:]
    while "//" in path:
        path = path.replace("//", "/")
    return path.rstrip("/")


def _join_path(folder: str, name: str) -> str:
    folder = _normalise_path(folder)
    name = _normalise_path(name)
    if not folder:
        return name
    if not name:
        return folder
    return f"{folder}/{name}"
