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
echo "请先用同一新版启动项目，在出现闪框的对局内保持项目与游戏运行。"
echo "本脚本采样约 20 秒，只读本项目状态，不操作游戏、不读取敏感信息。"
echo "结果文件：/sdcard/HUANMIE-CFM-diagnostics.json"
exec /system/bin/sh "$MAIN" --collect-diagnostics
