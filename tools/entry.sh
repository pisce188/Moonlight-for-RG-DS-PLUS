#!/bin/sh
# HELP: 双屏 Moonlight 串流客户端，连接 Sunshine 玩 Steam 大屏幕
# ICON: moonlight
# GRID: Moonlight
#
# MoonlightRGDS 启动脚本（RG DS Plus 双屏）
#
# 部署布局：
#   /mnt/mmc/Roms/APPS/MoonlightRGDS.sh    <- 本脚本（前端菜单入口）
#   /mnt/mmc/Roms/APPS/MoonlightRGDS/      <- 应用目录
set -u

SELF_DIR="$(cd "$(dirname "$0")" && pwd)"
APP_DIR="$SELF_DIR/MoonlightRGDS"
[ -d "$APP_DIR" ] || APP_DIR="$SELF_DIR"
APP_BIN="$APP_DIR/moonlight-rgds"

if [ ! -x "$APP_BIN" ]; then
  echo "MoonlightRGDS: 未找到可执行文件 $APP_BIN"
  exit 1
fi

# 前端启动器拉起应用前会 `echo 1 > tpctrl` 禁用触摸，且不恢复；不清掉的话下屏完全没反应
if [ -e /sys/class/anbernic_misc/tpctrl ]; then
  echo 0 > /sys/class/anbernic_misc/tpctrl 2>/dev/null || true
fi

export MOONLIGHT_RGDS_HOME="$APP_DIR"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/var/run}"
export WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-0}"

cd "$APP_DIR" || exit 1

LOG="$APP_DIR/ml.out"
touch "$LOG" 2>/dev/null || LOG="/tmp/ml.out"

exec "$APP_BIN" "$@" >> "$LOG" 2>&1
