#!/bin/sh
# Build the x86-64 Linux host from the user-supplied generated game module.
# Usage: LEGOCHESS_RECOMP_DIR=work/en/recomp tools/build_linux.sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
recomp=${LEGOCHESS_RECOMP_DIR:-work/en/recomp}
case $recomp in
    /*) ;;
    *) recomp=$root/$recomp ;;
esac
build=${LEGOCHESS_BUILD_DIR:-$root/build/linux-x64}
jobs=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}

if [ ! -d "$recomp" ]; then
    echo "generated module directory not found: $recomp" >&2
    echo "Set LEGOCHESS_RECOMP_DIR to the output of tools/lift_game.py." >&2
    exit 1
fi

if command -v ninja >/dev/null 2>&1; then
    generator=-G
    generator_args=Ninja
else
    generator=
    generator_args=
fi
# shellcheck disable=SC2086
cmake -S "$root" -B "$build" $generator $generator_args \
    -DCMAKE_BUILD_TYPE=Release -DLEGOCHESS_RECOMP_DIR="$recomp"
cmake --build "$build" -j "$jobs"
printf 'Linux host built: %s\n' "$build/legochess_recomp"
