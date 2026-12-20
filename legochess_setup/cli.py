"""Command-line setup: extract a supported build from a user-supplied ISO."""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path, PurePosixPath

from .builds import (
    BASE_EXE_NAME,
    BASE_PLUGIN_NAMES,
    GAME_CORE_FILES,
    RUNTIME_BASE_PLUGIN_NAMES,
    RUNTIME_TEXT_NAME,
    RUNTIME_UPDATE_PLUGIN_NAMES,
    SETUP_LIB_NAME,
    SETUP_TEXT_ENTRY,
    UPDATE_2_06B,
    UPDATE_EXE_NAME,
    UPDATE_GAME_FILES,
    UPDATE_PLUGIN_NAMES,
    UPDATE_RUNTIME_FILES,
    UNUSED_RENDERER_PLUGIN_NAMES,
    identify_game_build,
    identify_update,
)
from .iso import IsoTree, IsoTreeError
from .mainz import MainZArchive, MainZError
from .update import UpdateError, read_patch_file


class SetupError(RuntimeError):
    pass


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _safe_join(base: Path, relative: str) -> Path:
    """Join a relative archive member to a base directory, rejecting traversal."""
    relative = relative.replace("\\", "/")
    posix = PurePosixPath(relative)
    parts = [part for part in posix.parts if part not in ("", ".")]
    if (
        posix.is_absolute()
        or ":" in relative
        or not parts
        or any(part == ".." for part in parts)
    ):
        raise SetupError(f"unsafe relative path in game data: {relative!r}")
    return base.joinpath(*parts)


def _write_bytes(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def _remove_case_insensitive(directory: Path, name: str) -> None:
    """Remove an existing runtime module whose name differs only in case.

    The retail 1.0 plugins use ``PlugIn`` in their names while the 2.06B update
    uses ``Plugin``. Windows treats those as the same file, but a case-sensitive
    filesystem does not.  Overlaying the update must therefore remove the old
    spelling explicitly.
    """
    folded = name.casefold()
    if not directory.is_dir():
        return
    for candidate in directory.iterdir():
        if candidate.name.casefold() != folded:
            continue
        if candidate.is_dir():
            raise SetupError(
                f"cannot install runtime module {name}: a directory with the same name exists"
            )
        candidate.unlink()


def _extract_setup_text(archive: MainZArchive) -> bytes:
    """Return the game's UI string table from an InstallShield setup library."""
    if not archive.has(SETUP_TEXT_ENTRY):
        raise SetupError(
            f"{archive.source} does not contain the required {SETUP_TEXT_ENTRY} entry"
        )
    text = archive.extract_path(SETUP_TEXT_ENTRY)
    if not text:
        raise SetupError(f"{archive.source}: {SETUP_TEXT_ENTRY} is empty")
    return text


def _extract_setup_text_from_tree(tree: IsoTree, game_dir: Path) -> str:
    if not tree.has(SETUP_LIB_NAME):
        raise SetupError(
            f"required installer library is missing from the ISO: {SETUP_LIB_NAME}"
        )
    try:
        library = MainZArchive(
            tree.read(tree.find(SETUP_LIB_NAME)), source=SETUP_LIB_NAME
        )
    except MainZError as exc:
        raise SetupError(
            f"cannot read the game's UI text from {SETUP_LIB_NAME}: {exc}"
        ) from exc
    text = _extract_setup_text(library)
    _write_bytes(game_dir / RUNTIME_TEXT_NAME, text)
    return hashlib.sha256(text).hexdigest()


def _extract_mainz_assets(archive: MainZArchive, game_dir: Path) -> list[str]:
    """Install every loose asset from main.z into the runtime game directory."""
    extracted: list[str] = []
    for entry in archive.entries:
        if entry.name.casefold() in UNUSED_RENDERER_PLUGIN_NAMES:
            continue
        destination = _safe_join(game_dir, entry.path)
        _write_bytes(destination, archive.extract(entry))
        extracted.append(entry.path)
    return extracted


def _remove_managed_update_files(game_dir: Path) -> None:
    for name in UPDATE_RUNTIME_FILES:
        path = game_dir / name
        if path.is_file() or path.is_symlink():
            path.unlink()


def _extract_iso_game_data(
    iso_path: Path, game_dir: Path
) -> tuple[list[str], dict[str, str], str]:
    runtime_files: list[str] = []
    core_hashes: dict[str, str] = {}
    with IsoTree.open(iso_path) as tree:
        for name in GAME_CORE_FILES:
            if not tree.has(name):
                raise SetupError(f"required game file is missing from the ISO: {name}")
            item = tree.find(name)
            destination = game_dir / name
            tree.extract(item, destination)
            runtime_files.append(name)
            core_hashes[name] = sha256_file(destination)

        intro_files = tree.files_under("intro")
        if not intro_files:
            raise SetupError("the ISO has no intro/ directory")
        for item in intro_files:
            destination = _safe_join(game_dir, item.path)
            tree.extract(item, destination)
            runtime_files.append(item.path.replace("\\", "/"))

        text_sha256 = _extract_setup_text_from_tree(tree, game_dir)
        runtime_files.append(RUNTIME_TEXT_NAME)
    return runtime_files, core_hashes, text_sha256


def _extract_base_modules(
    archive: MainZArchive,
    destination: Path,
    *,
    allow_unknown: bool,
    build_hashes: dict[str, str] | None,
) -> list[dict[str, str]]:
    """Extract the base exe/plugins from main.z for later static recompilation."""
    result: list[dict[str, str]] = []
    wanted = [BASE_EXE_NAME, *BASE_PLUGIN_NAMES]
    for name in wanted:
        if not archive.has(name):
            raise SetupError(f"main.z does not contain required module: {name}")
        data = archive.extract_path(name)
        out = destination / name
        _write_bytes(out, data)
        digest = hashlib.sha256(data).hexdigest()
        if build_hashes is not None and name in build_hashes:
            expected = build_hashes[name]
            if digest != expected and not allow_unknown:
                raise SetupError(
                    f"extracted {name} hash {digest} does not match the known "
                    f"build ({expected})"
                )
        result.append({"path": name, "sha256": digest})
    return result


def _check_known_hashes(
    actual: dict[str, str],
    expected: dict[str, str],
    label: str,
    *,
    allow_unknown: bool,
) -> None:
    mismatches = [
        f"{name}: expected {expected[name]}, got {actual.get(name, 'missing')}"
        for name in expected
        if actual.get(name) != expected[name]
    ]
    if mismatches and not allow_unknown:
        raise SetupError(
            f"input does not match the known {label} build:\n  "
            + "\n  ".join(mismatches)
            + "\nUse --allow-unknown-build only for explicitly unsupported experiments."
        )


def _extract_update(
    patch_path: Path,
    game_dir: Path,
    work_dir: Path,
    *,
    allow_unknown: bool,
) -> tuple[dict[str, object], list[dict[str, str]]]:
    payload = read_patch_file(patch_path, UPDATE_GAME_FILES)
    missing = [
        name for name in UPDATE_GAME_FILES if name.casefold() not in payload
    ]
    if missing:
        raise SetupError(
            "the supplied update is missing game files: " + ", ".join(missing)
        )

    runtime_hashes: dict[str, str] = {}
    updater_hashes: dict[str, str] = {}
    for name in UPDATE_GAME_FILES:
        item = payload[name.casefold()]
        digest = hashlib.sha256(item.data).hexdigest()
        if name in UPDATE_RUNTIME_FILES:
            runtime_hashes[name] = digest
        else:
            updater_hashes[name] = digest

    all_hashes = {**runtime_hashes, **updater_hashes}
    update_build = identify_update(all_hashes)
    if update_build is None and not allow_unknown:
        expected = dict(UPDATE_2_06B.file_hashes)
        mismatches = [
            f"{name}: expected {expected[name]}, got {all_hashes.get(name, 'missing')}"
            for name in expected
            if all_hashes.get(name) != expected[name]
        ]
        raise SetupError(
            "the supplied update does not match the known 2.06B international "
            "build:\n  " + "\n  ".join(mismatches)
        )
    if update_build is None:
        print("[setup] WARNING: unknown update build; continuing by request")

    update_label = update_build.label if update_build else "Unknown update build"

    # The installer's loose runtime data (new cdf and registration/scrapbook BMPs).
    for name in UPDATE_RUNTIME_FILES:
        _write_bytes(_safe_join(game_dir, name), payload[name.casefold()].data)

    # Patch the runtime executable.  No retail renderer plugin is installed:
    # the DirectX/Glide/Software DLLs are deliberately excluded (see
    # RUNTIME_UPDATE_PLUGIN_NAMES) and the host supplies the OpenGL driver.
    # Their original files remain under work/ for reference.
    for name in (UPDATE_EXE_NAME, *RUNTIME_UPDATE_PLUGIN_NAMES):
        _remove_case_insensitive(game_dir, name)
        _write_bytes(game_dir / name, payload[name.casefold()].data)

    # Code inputs for the later recompilation stage.  These are user-supplied
    # binaries and are kept under work/, never under the published source tree.
    modules_dir = work_dir / "original" / "2.06b"
    modules: list[dict[str, str]] = []
    for name in (UPDATE_EXE_NAME, *UPDATE_PLUGIN_NAMES):
        item = payload[name.casefold()]
        _write_bytes(_safe_join(modules_dir, name), item.data)
        modules.append({"path": name, "sha256": hashlib.sha256(item.data).hexdigest()})

    info: dict[str, object] = {
        "label": update_label,
        "code": update_build.code if update_build else "unknown",
        "files": {name: hashlib.sha256(payload[name.casefold()].data).hexdigest()
                  for name in UPDATE_GAME_FILES},
    }
    return info, modules


def _write_extraction_manifest(game_dir: Path, work_dir: Path, manifest: dict) -> tuple[Path, Path]:
    """Write the extraction manifest in the work directory and the game data.

    The host reads ``game_build.code`` from the copy in the data directory to
    pick the language automatically when ``--language``/``--langid`` are not
    given. The copy contains metadata only, never game files.
    """
    text = json.dumps(manifest, indent=2) + "\n"
    work_manifest = work_dir / "extracted.json"
    work_manifest.write_text(text, encoding="utf-8")
    game_manifest = game_dir / "extracted.json"
    game_manifest.write_text(text, encoding="utf-8")
    return work_manifest, game_manifest


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Extract a supported LEGO Chess installation from a user-supplied ISO. "
            "No game data is downloaded or stored in this repository."
        )
    )
    parser.add_argument("--iso", required=True, type=Path, help="path to LEGO Chess ISO")
    parser.add_argument(
        "--patch",
        type=Path,
        help="path to Upgrade206b_int.exe or the ZIP that contains it",
    )
    parser.add_argument(
        "--game-dir",
        type=Path,
        default=Path("game"),
        help="directory for extracted runtime data (default: game)",
    )
    parser.add_argument(
        "--work-dir",
        type=Path,
        default=Path("work"),
        help="directory for extracted original modules and build metadata (default: work)",
    )
    parser.add_argument(
        "--allow-unknown-build",
        action="store_true",
        help="proceed with an unverified/unsupported ISO or update build",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    iso_path = args.iso
    game_dir = args.game_dir
    work_dir = args.work_dir

    if not iso_path.is_file():
        print(f"error: ISO not found: {iso_path}", file=sys.stderr)
        return 2
    if args.patch is not None and not args.patch.is_file():
        print(f"error: update file not found: {args.patch}", file=sys.stderr)
        return 2

    try:
        game_dir.mkdir(parents=True, exist_ok=True)
        work_dir.mkdir(parents=True, exist_ok=True)
        _remove_managed_update_files(game_dir)

        print(f"[setup] opening {iso_path}")
        runtime_files, core_hashes, text_sha256 = _extract_iso_game_data(
            iso_path, game_dir
        )
        print(f"[setup] extracted {len(runtime_files)} ISO runtime files")

        game_build = identify_game_build(core_hashes)
        if game_build is None:
            if not args.allow_unknown_build:
                details = "\n  ".join(
                    f"{name}: {digest}" for name, digest in sorted(core_hashes.items())
                )
                raise SetupError(
                    "the ISO does not match a known supported build. Extracted "
                    "files are left in place for inspection.\nCore hashes:\n  "
                    + details
                )
            game_label = "Unknown game build"
            game_code = "unknown"
            game_language = None
            game_title = None
            print("[setup] WARNING: unknown game build; continuing by request")
        else:
            game_label = game_build.label
            game_code = game_build.code
            game_language = game_build.language
            game_title = game_build.title
            print(f"[setup] detected {game_build.language} build: {game_build.label}")

        archive = MainZArchive.from_path(game_dir / "main.z")
        base_dir = work_dir / "original" / "base"
        base_expected: dict[str, str] | None = None
        if game_build is not None:
            base_expected = {
                BASE_EXE_NAME: game_build.base_exe_sha256,
                **game_build.base_plugin_hashes,
            }
        base_modules = _extract_base_modules(
            archive,
            base_dir,
            allow_unknown=args.allow_unknown_build,
            build_hashes=base_expected,
        )
        print(f"[setup] extracted {len(base_modules)} base modules to {base_dir}")

        runtime_assets = _extract_mainz_assets(archive, game_dir)
        print(f"[setup] installed {len(runtime_assets)} main.z assets in {game_dir}")

        update_info: dict[str, object] | None = None
        selected: dict[str, object]
        if args.patch is not None:
            update_info, update_modules = _extract_update(
                args.patch,
                game_dir,
                work_dir,
                allow_unknown=args.allow_unknown_build,
            )
            print(f"[setup] applied update: {update_info['label']}")
            selected = {
                "label": update_info["label"],
                "exe": {"path": "original/2.06b/" + UPDATE_EXE_NAME,
                        "sha256": next(
                            item["sha256"] for item in update_modules
                            if item["path"] == UPDATE_EXE_NAME
                        )},
                "plugins": [
                    {"path": "original/2.06b/" + item["path"],
                     "sha256": item["sha256"]}
                    for item in update_modules
                    if item["path"] in UPDATE_PLUGIN_NAMES
                ],
            }
        else:
            print("[setup] no update supplied; selecting base 1.0 code")
            selected = {
                "label": game_label,
                "exe": {"path": "original/base/" + BASE_EXE_NAME,
                        "sha256": next(
                            item["sha256"] for item in base_modules
                            if item["path"] == BASE_EXE_NAME
                        )},
                "plugins": [
                    {"path": "original/base/" + item["path"],
                     "sha256": item["sha256"]}
                    for item in base_modules
                    if item["path"] in BASE_PLUGIN_NAMES
                ],
            }

        if args.patch is not None:
            runtime_modules = [UPDATE_EXE_NAME, *RUNTIME_UPDATE_PLUGIN_NAMES]
        else:
            runtime_modules = [BASE_EXE_NAME, *RUNTIME_BASE_PLUGIN_NAMES]

        manifest = {
            "tool": "legochess_setup",
            "schema": 2,
            "iso": {"file": iso_path.name, "files": core_hashes},
            "game_build": {
                "code": game_code,
                "language": game_language,
                "title": game_title,
                "label": game_label,
                "runtime_files": sorted(set(runtime_files)),
            },
            "main_z": {
                "archive_entries": len(archive),
                "runtime_assets": len(runtime_assets),
                "skipped_unused_plugins": len(archive) - len(runtime_assets),
            },
            "setup_text": {"path": RUNTIME_TEXT_NAME, "sha256": text_sha256},
            "runtime_modules": runtime_modules,
            "base_modules": base_modules,
            "update": update_info,
            "selected_baseline": selected,
        }
        manifest_path, game_manifest_path = _write_extraction_manifest(game_dir, work_dir, manifest)
        print(f"[setup] wrote {manifest_path}")
        print(f"[setup] wrote {game_manifest_path}")
        print(f"[setup] selected baseline: {selected['label']}")
        return 0
    except (SetupError, IsoTreeError, MainZError, UpdateError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
