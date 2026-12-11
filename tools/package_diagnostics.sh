#!/bin/sh
set -eu
SOURCE=${1:?usage: package_diagnostics.sh ARM64_BINARY OUTPUT_SH [SECONDS]}
OUTPUT=${2:?usage: package_diagnostics.sh ARM64_BINARY OUTPUT_SH [SECONDS]}
DURATION=${3:-20}
case "$DURATION" in ''|*[!0-9]*) echo "SECONDS must be 1..300" >&2; exit 2;; esac
[ "${#DURATION}" -le 3 ] && [ "$DURATION" -ge 1 ] && [ "$DURATION" -le 300 ] || { echo "SECONDS must be 1..300" >&2; exit 2; }
[ -f "$SOURCE" ] || { echo "Missing diagnostics binary" >&2; exit 2; }
mkdir -p "$(dirname -- "$OUTPUT")"
HASH=$(sha256sum "$SOURCE" | awk '{print $1}')
TEMP="$OUTPUT.tmp.$$"
trap 'rm -f "$TEMP"' EXIT HUP INT TERM
{
    cat <<'HEADER'
#!/system/bin/sh
set -eu
if [ "$(id -u)" != 0 ]; then
    echo "请在 MT 管理器中使用 Root 执行诊断脚本" >&2
    exit 1
fi
# A separate directory and executable: never replace or launch cfm_overlay.
D=/data/local/tmp/huanmie-cfm-diagnostics
B="$D/cfm_diagnostics"
T="$D/cfm_diagnostics.tmp.$$"
mkdir -p "$D"
chmod 700 "$D"
trap 'rm -f "$T"' EXIT HUP INT TERM
HEADER
    printf 'EXPECTED=%s\n' "$HASH"
    printf 'if [ "$#" -eq 0 ]; then set -- --seconds %s; fi\n' "$DURATION"
    cat <<'HEADER'
if [ ! -f "$B" ] || [ "$(sha256sum "$B" | tr -s " " | cut -d " " -f 1)" != "$EXPECTED" ]; then
    if ! sed '1,/^__CFM_DIAGNOSTICS__$/d' "$0" | base64 -d > "$T"; then
        echo "诊断文件损坏，解包失败" >&2
        exit 1
    fi
    if [ "$(sha256sum "$T" | tr -s " " | cut -d " " -f 1)" != "$EXPECTED" ]; then
        echo "诊断文件校验失败，请重新获取" >&2
        exit 1
    fi
    chmod 700 "$T"
    mv -f "$T" "$B"
fi
trap - EXIT HUP INT TERM
exec "$B" "$@"
__CFM_DIAGNOSTICS__
HEADER
    base64 < "$SOURCE"
} > "$TEMP"
mv -f "$TEMP" "$OUTPUT"
chmod 700 "$OUTPUT"
trap - EXIT HUP INT TERM
printf 'Created diagnostics %s\nELF SHA-256 %s\n' "$OUTPUT" "$HASH"
