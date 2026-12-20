#!/usr/bin/env python3
"""Inject the LEGO Chess click-assist call into pcrecomp-generated C.

The native host supplies ``click_assist()`` in ``src/hle_extra.c``.  The board
selection call in the lifted executable is the only place that needs to call
it: after the game has mapped the pointer to a board tile, but before the
normal selection routine runs.  This post-processing step is idempotent and is
run by ``tools/lift_game.py`` on every generated module; modules without the
board-selection call site are left untouched.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

CALL_MARKER = "RECOMP_CALL(sub_004104F0); /* 0x00411052: call 0x4104f0 */"
LABEL = "L_00411050:"
PUSH = "    PUSH32(esp, 0);"
CALL = "    if (click_assist()) goto L_00410FAF;"
PROTOTYPE = "extern int click_assist(void);"


class ClickAssistPatchError(RuntimeError):
    """The generated C contains an unexpected board-selection call site."""


def patch_generated_click_assist(out_dir: Path) -> list[Path]:
    """Patch every generated C file in *out_dir* that holds the board call.

    Returns the files that were modified.  Running it again is a no-op.
    """
    patched: list[Path] = []
    for path in sorted(out_dir.glob("recomp_*.c")):
        raw = path.read_bytes()
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError as exc:
            raise ClickAssistPatchError(f"{path}: not UTF-8 generated C") from exc
        if CALL_MARKER not in text:
            continue
        newline = "\r\n" if b"\r\n" in raw[:4096] else "\n"
        changed = False

        if PROTOTYPE not in text:
            match = re.search(r"(?m)^void sub_[0-9A-Fa-f]+\(void\) \{", text)
            if not match:
                raise ClickAssistPatchError(
                    f"{path}: board call present but no function definition found"
                )
            text = (
                text[: match.start()]
                + PROTOTYPE
                + newline
                + newline
                + text[match.start() :]
            )
            changed = True

        if CALL not in text:
            needle = LABEL + newline + PUSH
            if needle not in text:
                raise ClickAssistPatchError(
                    f"{path}: board call present but L_00411050 / push sequence missing"
                )
            text = text.replace(needle, LABEL + newline + CALL + newline + PUSH, 1)
            changed = True

        if changed:
            path.write_bytes(text.encode("utf-8"))
            patched.append(path)
    return patched


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "out_dir", type=Path, help="directory containing generated recomp_*.c files"
    )
    args = parser.parse_args(argv)
    patched = patch_generated_click_assist(args.out_dir)
    if not patched:
        print(
            "[click-assist] no board-selection call site found in this module",
            file=sys.stderr,
        )
        return 1
    for path in patched:
        print(f"[click-assist] patched {path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
