#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SOURCE=${1:-"$PROJECT_DIR/build/android-arm64/cfm_overlay"}
OUTPUT=${2:?usage: package_release.sh [ARM64_BINARY] OUTPUT_SH}

if [ ! -f "$SOURCE" ]; then
    printf 'Missing ARM64 binary: %s\n' "$SOURCE" >&2
    exit 2
fi

mkdir -p "$(dirname -- "$OUTPUT")"
HASH=$(sha256sum "$SOURCE" | awk '{print $1}')
TEMP="$OUTPUT.tmp.$$"
trap 'rm -f "$TEMP"' EXIT HUP INT TERM

{
    printf '%s\n' '#!/system/bin/sh'
    printf '%s\n' 'set -eu'
    printf '%s\n' 'if [ "$(id -u)" != 0 ]; then echo "请在 MT 管理器中授予 Root 后运行此脚本" >&2; exit 1; fi'
    printf '%s\n' 'D=/data/local/tmp/huanmie-cfm'
    printf '%s\n' 'B="$D/cfm_overlay"'
    printf '%s\n' 'T="$D/cfm_overlay.tmp.$$"'
    printf '%s\n' 'mkdir -p "$D"'
    printf '%s\n' 'chmod 700 "$D"'
    printf '%s\n' 'trap '\''rm -f "$T"'\'' EXIT HUP INT TERM'
    printf 'if [ ! -f "$B" ] || [ "$(sha256sum "$B" | tr -s " " | cut -d " " -f 1)" != "%s" ]; then\n' "$HASH"
    printf '%s\n' '  if ! sed "1,/^__CFM_BINARY__$/d" "$0" | base64 -d > "$T"; then'
    printf '%s\n' '    echo "成品文件损坏，解包失败，请重新获取文件" >&2; exit 1'
    printf '%s\n' '  fi'
    printf '  if [ "$(sha256sum "$T" | tr -s " " | cut -d " " -f 1)" != "%s" ]; then\n' "$HASH"
    printf '%s\n' '    echo "成品文件损坏，完整性校验失败，请重新获取文件" >&2; exit 1'
    printf '%s\n' '  fi'
    printf '%s\n' '  chmod 700 "$T"'
    printf '%s\n' '  mv -f "$T" "$B"'
    printf '%s\n' 'fi'
    printf '%s\n' 'trap - EXIT HUP INT TERM'
    printf '%s\n' 'exec "$B" "$@"'
    printf '%s\n' '__CFM_BINARY__'
    base64 < "$SOURCE"
} > "$TEMP"

mv -f "$TEMP" "$OUTPUT"
chmod 700 "$OUTPUT"
trap - EXIT HUP INT TERM
printf 'Created %s\nSHA-256 %s\n' "$OUTPUT" "$HASH"
