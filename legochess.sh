#!/bin/sh
# LEGO Chess Linux launcher. Settings are in legochess.ini next to this file.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
host="$here/build/linux-x64/legochess_recomp"
config="${LEGOCHESS_CONFIG:-$here/legochess.ini}"

if [ ! -x "$host" ]; then
    echo "LEGO Chess host not built: $host" >&2
    exit 1
fi
if [ ! -f "$config" ]; then
    echo "LEGO Chess config not found: $config" >&2
    exit 1
fi

exec "$host" --config "$config" "$@"
