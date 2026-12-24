#!/usr/bin/env python3
"""Repository hygiene self-test for public checkouts.

This check is data-independent: it does not require a game image, a compiler
toolchain, or any third-party Python package. It verifies that the public
repository files and disclosures exist and that no game data or binaries have
been added under tracked/source paths.

The separate unit test suite is run with:

    python -m unittest discover -s tests
"""
from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

AI_DISCLAIMER = (
    "This project was written with the help of AI coding assistants. "
    "All changes are reviewed and tested by the maintainer."
)

REQUIRED_FILES = (
    "README.md",
    "LICENSE",
    "THIRD_PARTY_NOTICES.md",
    "LICENSES/PCRECOMP_MIT.txt",
    "LICENSES/blast-zlib.txt",
    ".gitmodules",
    ".gitignore",
    ".github/workflows/ci.yml",
    "build.ps1",
    "build.sh",
    "patches/pcrecomp-win64-host.patch",
    "docs/BUILD.md",
    "docs/X64_HOST.md",
    "docs/LOCALIZED_TITLES.md",
    "extract_game.py",
    "tools/lift_game.py",
    "tools/self_test.py",
    "src/host_main.c",
    "tests/__init__.py",
)

FORBIDDEN_SUFFIXES = {
    ".iso", ".cue", ".bin", ".chd", ".sbi", ".mcr", ".mcd",
    ".exe", ".dll", ".res", ".z", ".cdf", ".wav", ".avi", ".mid",
    ".bmp", ".tga", ".7z", ".zip",
}

SKIP_DIRS = {
    ".git", ".venv", ".pytest_cache", "__pycache__",
    "build", "work", "game", "third_party",
}

GITIGNORE_PATTERNS = (
    "/game/", "/work/", "/build/",
    "*.iso", "*.cue", "*.bin", "*.chd", "*.sbi", "*.mcr", "*.mcd",
    "*.exe", "*.dll", "*.res", "*.z", "*.cdf", "*.wav", "*.avi", "*.mid",
    "*.bmp", "*.tga", "*.7z", "*.zip",
)


def normalized(text: str) -> str:
    return " ".join(text.split())


def tracked_files() -> list[str] | None:
    """Return the tracked path list, or None when git is unavailable."""
    try:
        result = subprocess.run(
            ["git", "-C", str(ROOT), "ls-files", "-z"],
            capture_output=True,
            check=True,
        )
    except (OSError, subprocess.CalledProcessError):
        return None
    return [p for p in result.stdout.decode("utf-8", "replace").split("\0") if p]


def main() -> int:
    problems: list[str] = []

    for name in REQUIRED_FILES:
        if not (ROOT / name).is_file():
            problems.append(f"required public file missing: {name}")

    readme_path = ROOT / "README.md"
    if readme_path.is_file():
        readme = normalized(readme_path.read_text(encoding="utf-8"))
        if AI_DISCLAIMER not in readme:
            problems.append("README.md: AI-assistance disclosure missing")
        if "The repository contains no game data." not in readme:
            problems.append("README.md: no-game-data disclosure missing")

    license_path = ROOT / "LICENSE"
    if license_path.is_file():
        license_text = license_path.read_text(encoding="utf-8")
        if "MIT License" not in license_text:
            problems.append("LICENSE: expected the MIT License")

    gitignore_path = ROOT / ".gitignore"
    if gitignore_path.is_file():
        gitignore = gitignore_path.read_text(encoding="utf-8")
        for pattern in GITIGNORE_PATTERNS:
            if pattern not in gitignore:
                problems.append(f".gitignore: missing protection for {pattern}")

    # Check tracked paths as well as untracked files outside the generated
    # directories. The working tree normally contains the player's own game
    # data in game/ and work/; those directories are intentionally skipped.
    tracked = tracked_files()
    if tracked is not None:
        for path in tracked:
            suffix = Path(path).suffix.lower()
            if suffix in FORBIDDEN_SUFFIXES:
                problems.append(f"game data or binary tracked by git: {path}")
            elif path.startswith(("game/", "work/", "build/")):
                problems.append(f"generated or game-data directory tracked by git: {path}")

    for dirpath, dirnames, filenames in os.walk(ROOT):
        dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
        for name in filenames:
            if Path(name).suffix.lower() in FORBIDDEN_SUFFIXES:
                problems.append(
                    "game data or binary in repository: "
                    + os.path.relpath(os.path.join(dirpath, name), ROOT)
                )

    if problems:
        print(f"FAIL: {len(problems)} problem(s)")
        for problem in problems:
            print("  " + problem)
        return 1

    print(
        "PASS: required public files and disclosures are present; "
        "no game data or binaries were found outside the ignored directories"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
