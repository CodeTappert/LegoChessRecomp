"""Read-only access to the files of a user-supplied LEGO Chess ISO."""

from __future__ import annotations

import io
import posixpath
import re
from dataclasses import dataclass
from pathlib import Path

_VERSION_SUFFIX = re.compile(r";\d+$")


class IsoTreeError(ValueError):
    pass


def strip_version_suffix(name: str) -> str:
    """Remove the ISO 9660 ``;version`` suffix from a file name."""
    return _VERSION_SUFFIX.sub("", name)


@dataclass(frozen=True)
class IsoFile:
    path: str
    joliet_path: str


class IsoTree:
    """An indexed Joliet view of an ISO 9660 image."""

    def __init__(self, iso, files: list[IsoFile]):
        self._iso = iso
        self._files = sorted(files, key=lambda item: item.path.casefold())
        self._by_path = {item.path.casefold(): item for item in self._files}

    @classmethod
    def open(cls, path: Path | str) -> "IsoTree":
        try:
            import pycdlib
        except ImportError as exc:
            raise IsoTreeError(
                "pycdlib is required for ISO extraction; install requirements.txt"
            ) from exc

        iso = pycdlib.PyCdlib()
        try:
            iso.open(str(path))
        except Exception as exc:  # pycdlib raises several unrelated types
            try:
                iso.close()
            except Exception:
                pass
            raise IsoTreeError(f"cannot open ISO image {path}: {exc}") from exc
        try:
            files = list(_index_iso(iso))
        except Exception:
            iso.close()
            raise
        return cls(iso, files)

    def close(self) -> None:
        self._iso.close()

    def __enter__(self) -> "IsoTree":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    def __len__(self) -> int:
        return len(self._files)

    def files_under(self, prefix: str) -> list[IsoFile]:
        prefix = prefix.replace("\\", "/").strip("/").casefold()
        if not prefix:
            return list(self._files)
        needle = prefix + "/"
        return [
            item
            for item in self._files
            if item.path.casefold().startswith(needle)
        ]

    def find(self, path: str) -> IsoFile:
        key = path.replace("\\", "/").strip("/").casefold()
        try:
            return self._by_path[key]
        except KeyError:
            raise IsoTreeError(f"file not found on ISO: {path}") from None

    def has(self, path: str) -> bool:
        key = path.replace("\\", "/").strip("/").casefold()
        return key in self._by_path

    def read(self, file: IsoFile) -> bytes:
        buffer = io.BytesIO()
        self._iso.get_file_from_iso_fp(buffer, joliet_path=file.joliet_path)
        return buffer.getvalue()

    def extract(self, file: IsoFile, destination: Path) -> None:
        destination = Path(destination)
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.exists() or destination.is_symlink():
            destination.unlink()
        self._iso.get_file_from_iso(str(destination), joliet_path=file.joliet_path)


def _index_iso(iso) -> list[IsoFile]:
    result: list[IsoFile] = []
    for root, _dirs, files in iso.walk(joliet_path="/"):
        if root == "/":
            root_rel = ""
        else:
            root_rel = root.lstrip("/")
        for name in files:
            display_name = strip_version_suffix(name)
            if display_name.startswith(";") or not display_name:
                continue
            relative = (
                f"{root_rel}/{display_name}" if root_rel else display_name
            )
            joliet = (
                posixpath.join(root, name) if root != "/" else "/" + name
            )
            result.append(
                IsoFile(path=relative.replace("\\", "/"), joliet_path=joliet)
            )
    return result
