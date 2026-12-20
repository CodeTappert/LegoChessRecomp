#!/bin/sh
# LEGO Chess Linux launcher. Settings are in legochess.ini next to this file.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
config="${LEGOCHESS_CONFIG:-$here/legochess.ini}"
if [ ! -f "$config" ]; then
    echo "LEGO Chess config not found: $config" >&2
    exit 1
fi

host_sel=$(sed -n 's/^[[:space:]]*host_linux[[:space:]]*=[[:space:]]*//p' "$config" | tail -n 1)
host_sel=$(printf '%s' "$host_sel" | tr -d '\r')
case $host_sel in
    \"*\") host_sel=${host_sel#\"}; host_sel=${host_sel%\"} ;;
    \'*\') host_sel=${host_sel#\'}; host_sel=${host_sel%\'} ;;
esac
host="$here/build/linux-x64/legochess_recomp"
if [ -n "$host_sel" ]; then
    case $host_sel in
        /*) host=$host_sel ;;
        *) host="$here/$host_sel" ;;
    esac
fi

if [ ! -x "$host" ]; then
    echo "LEGO Chess host not built: $host" >&2
    exit 1
fi

if [ "${LEGOCHESS_NO_LAUNCHER:-0}" = "1" ] || [ "$#" -gt 0 ]; then
    exec "$host" --config "$config" "$@"
fi
exec "$host" --config "$config" --launcher
