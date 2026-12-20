#!/usr/bin/env python3
"""Lift one 32-bit Windows module with pcrecomp.

The normal pcrecomp catalog sometimes misses an entry point that is only stored
in a function-pointer table or reached through a branch into the middle of
another function.  Those show up at runtime as unresolved ICALL/ITAIL targets.
This driver follows the pcrecomp recovery pass: after the default catalog is
built, it searches known bodies for missing entry points, adds them as seeds,
and re-runs function discovery until the set is stable.

Usage (run with a Python that has capstone and pycdlib installed):

    python tools/lift_game.py --exe "work/en/original/2.06b/Lego Chess.exe" \
        --out work/en/recomp
    python tools/lift_game.py --exe "work/en/original/2.06b/KLIB_Software_Plugin.dll" \
        --out work/en/recomp_software
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
PCRECOMP_TOOLS = REPO_ROOT / "third_party" / "pcrecomp" / "tools"
TOOLS_DIR = Path(__file__).resolve().parent
for _subdir in ("pe", "disasm", "lift"):
    _path = str(PCRECOMP_TOOLS / _subdir)
    if _path not in sys.path:
        sys.path.insert(0, _path)
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

try:
    from capstone import CS_ARCH_X86, CS_MODE_32, Cs
    from capstone.x86 import X86_OP_IMM, X86_OP_MEM
    from disasm32 import Disassembler
    from recover import recover_functions
    from translator import generate_recomp_files, load_pe
except ImportError as exc:  # pragma: no cover - dependency error path
    raise SystemExit(
        "pcrecomp's lift tools could not be imported. Run "
        "`git submodule update --init --recursive` and install capstone."
    ) from exc

from click_assist_patch import patch_generated_click_assist


def parse_seed(text: str) -> int:
    try:
        return int(text, 0)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"not an integer address: {text!r}") from exc


def discover(info, pe_data: bytes, iat_map: dict, extra_seeds: set[int]) -> dict:
    """Run pcrecomp's function discovery with explicit extra entry seeds."""
    disasm = Disassembler(pe_data, info.image_base, info.sections)
    seeds = [info.image_base + info.entry_point_rva]
    seeds += [info.image_base + item.rva for item in getattr(info, "exports", []) if item.rva]
    seeds += sorted(extra_seeds)
    return disasm.find_functions(info.code_start, info.code_end, iat_map, seeds=seeds)


def bounded_functions(functions: dict) -> list[tuple[int, int]]:
    """Return (start, end) pairs for recover_functions."""
    result: list[tuple[int, int]] = []
    for function in functions.values():
        end = function.end if function.end and function.end > function.address else (
            function.address + max(function.size, 1)
        )
        result.append((function.address, end))
    return result


def code_pointer_entries(info, functions: dict, disasm: Disassembler) -> set[int]:
    """Find function pointers that point into an existing function body.

    pcrecomp's recover_functions inspects branch targets and immediate operands.
    A common 32-bit MSVC idiom is ``lea eax, [cold_entry]``, which Capstone
    reports as an absolute memory operand rather than an immediate.  The target
    is an instruction boundary inside the enclosing function and is only reached
    through a function-pointer table, so it needs a dispatchable body.

    Also catch non-branch immediate operands that materialise an interior code
    address.  Candidates are accepted only when they are instruction boundaries
    already decoded in a function extent, or when pcrecomp's probe accepts an
    otherwise-uncovered target as code.
    """
    code_start, code_end = info.code_start, info.code_end
    code_data = disasm.read_bytes(code_start, code_end - code_start)
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True

    entries = {function.address for function in functions.values()}
    extents: list[tuple[int, int]] = []
    instruction_addresses: set[int] = set()
    targets: list[int] = []

    for function in functions.values():
        start = function.address
        end = function.end if function.end and function.end > start else (
            start + max(function.size, 1)
        )
        extents.append((start, end))
        for instruction in md.disasm(code_data[start - code_start:end - code_start], start):
            instruction_addresses.add(instruction.address)
            if (
                instruction.mnemonic == "call"
                or instruction.mnemonic.startswith("j")
                or instruction.mnemonic.startswith("loop")
            ):
                continue
            for operand in instruction.operands or ():
                target = None
                if operand.type == X86_OP_IMM:
                    target = operand.imm & 0xFFFFFFFF
                elif (
                    operand.type == X86_OP_MEM
                    and instruction.mnemonic == "lea"
                    and operand.mem.base == 0
                    and operand.mem.index == 0
                ):
                    target = operand.mem.disp & 0xFFFFFFFF
                if target is not None and code_start <= target < code_end:
                    targets.append(target)

    def covered(address: int) -> bool:
        return any(start <= address < end for start, end in extents)

    candidates: set[int] = set()
    for target in targets:
        if target in entries:
            continue
        if target in instruction_addresses:
            candidates.add(target)
        elif not covered(target) and disasm.probes_as_function_body(target):
            candidates.add(target)
    return candidates


def lift(exe_path: Path, out_dir: Path, manual_seeds: set[int], *,
         recovery_rounds: int, split_size: int) -> dict:
    info, pe_data, iat_map = load_pe(str(exe_path))
    code_start, code_end = info.code_start, info.code_end

    invalid = sorted(seed for seed in manual_seeds if not (code_start <= seed < code_end))
    if invalid:
        raise SystemExit(
            "seed address is outside the code section: "
            + ", ".join(f"0x{seed:08X}" for seed in invalid)
        )

    extra_seeds = set(manual_seeds)
    functions = discover(info, pe_data, iat_map, extra_seeds)
    recovered: set[int] = set()
    rounds_used = 0

    for round_number in range(1, recovery_rounds + 1):
        entries = {function.address for function in functions.values()}
        disasm = Disassembler(pe_data, info.image_base, info.sections)
        code_data = disasm.read_bytes(code_start, code_end - code_start)
        found = recover_functions(
            code_data, code_start, code_end, bounded_functions(functions)
        )
        control_targets = {start for start, _end in found} - entries
        data_targets = code_pointer_entries(info, functions, disasm) - entries
        new_addresses = control_targets | data_targets
        if not new_addresses:
            break
        rounds_used = round_number
        recovered |= new_addresses
        extra_seeds |= new_addresses
        print(
            f"[lift] recovery round {round_number}: adding "
            f"{len(control_targets)} control-flow and {len(data_targets)} "
            "data-pointer entry point(s): "
            + ", ".join(f"0x{address:08X}" for address in sorted(new_addresses))
        )
        functions = discover(info, pe_data, iat_map, extra_seeds)
    else:
        print(
            f"[lift] warning: recovery still found new entries after "
            f"{recovery_rounds} rounds",
            file=sys.stderr,
        )

    out_dir.mkdir(parents=True, exist_ok=True)
    for pattern in ("recomp_*.c", "recomp_funcs.h", "recomp_dispatch.c"):
        for old in out_dir.glob(pattern):
            old.unlink()

    generate_recomp_files(functions, iat_map, str(out_dir), split_size=split_size)

    patched = patch_generated_click_assist(out_dir)
    if patched:
        print(
            "[lift] click assist: patched "
            + ", ".join(path.name for path in patched)
        )
    else:
        print("[lift] click assist: no board-selection call site in this module")

    manifest = {
        "source": exe_path.name,
        "source_sha256": hashlib.sha256(exe_path.read_bytes()).hexdigest(),
        "functions": len(functions),
        "manual_seeds": [f"0x{seed:08X}" for seed in sorted(manual_seeds)],
        "recovered_seeds": [f"0x{seed:08X}" for seed in sorted(recovered)],
        "recovery_rounds": rounds_used,
        "click_assist_patched": bool(patched),
    }
    (out_dir / "recomp_manifest.json").write_text(
        json.dumps(manifest, indent=2) + "\n", encoding="utf-8"
    )
    return manifest


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True, type=Path, help="32-bit PE file to lift")
    ap.add_argument("--out", required=True, type=Path, help="generated C output directory")
    ap.add_argument(
        "--seed",
        action="append",
        type=parse_seed,
        default=[],
        help="extra entry-point address (repeatable; accepts 0x notation)",
    )
    ap.add_argument(
        "--no-recovery",
        action="store_true",
        help="skip the automatic missing-entry recovery pass",
    )
    ap.add_argument(
        "--recovery-rounds",
        type=int,
        default=6,
        help="maximum recovery iterations (default: 6)",
    )
    ap.add_argument(
        "--split-size",
        type=int,
        default=1000,
        help="maximum functions per generated C file (default: 1000)",
    )
    args = ap.parse_args(argv)

    exe_path = args.exe.resolve()
    if not exe_path.is_file():
        print(f"error: executable not found: {exe_path}", file=sys.stderr)
        return 2

    manifest = lift(
        exe_path,
        args.out.resolve(),
        set(args.seed),
        recovery_rounds=0 if args.no_recovery else args.recovery_rounds,
        split_size=args.split_size,
    )
    print(
        f"[lift] wrote {manifest['functions']} functions to {args.out} "
        f"(recovered {len(manifest['recovered_seeds'])})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
