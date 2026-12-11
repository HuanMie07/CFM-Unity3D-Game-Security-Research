#!/system/bin/sh
set -eu
if [ "$(id -u)" != 0 ]; then
    echo "请在 MT 管理器中使用 Root 执行此脚本" >&2
    exit 1
fi
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
MAIN="$D/HUANMIE-CFM.sh"
if [ ! -f "$MAIN" ]; then
    echo "请把本脚本与同一新版的 HUANMIE-CFM.sh 放在同一目录" >&2
    exit 2
fi
echo "只检查透明窗口和 EGL，不启动功能、不连接驱动、不操作游戏。"
echo "结果文件：/sdcard/HUANMIE-CFM-surface-diagnostic.json"
exec /system/bin/sh "$MAIN" --surface-check
