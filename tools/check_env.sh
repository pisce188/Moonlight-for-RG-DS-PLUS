#!/bin/sh
# Moonlight RG DS Plus — 设备环境自检
# 用法：把本脚本拷到掌机，执行 `sh check_env.sh`，把输出贴回来。
# 只读，不修改任何东西。

say() { printf '\n===== %s =====\n' "$1"; }
has() { command -v "$1" >/dev/null 2>&1; }

say "系统"
uname -a
[ -f /etc/os-release ] && cat /etc/os-release
[ -f /etc/buildroot-version ] && cat /etc/buildroot-version
echo "内存:"; free -m 2>/dev/null || cat /proc/meminfo | head -3
echo "CPU:"; nproc 2>/dev/null; grep -m1 "model name\|Hardware" /proc/cpuinfo 2>/dev/null

say "Weston / Wayland"
ps 2>/dev/null | grep -i "[w]eston" || echo "weston 进程未发现"
echo "XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-<未设置>}"
ls -l "${XDG_RUNTIME_DIR:-/var/run}" 2>/dev/null | grep -i wayland || echo "无 wayland socket"
ls -l /dev/dri/ 2>/dev/null || echo "无 /dev/dri"

say "SDL2"
if has sdl2-config; then sdl2-config --version; sdl2-config --cflags; fi
ls -l /usr/lib/libSDL2* 2>/dev/null || ls -l /usr/lib/*/libSDL2* 2>/dev/null || echo "未找到 libSDL2"
for f in /usr/lib/libSDL2*.so* /usr/lib/*/libSDL2*.so*; do
  [ -f "$f" ] || continue
  echo "-- $f"
  echo -n "   wayland: "; strings "$f" 2>/dev/null | grep -c "wayland" 
  echo -n "   kmsdrm : "; strings "$f" 2>/dev/null | grep -c "kmsdrm"
  echo -n "   GLES   : "; strings "$f" 2>/dev/null | grep -c "libGLESv2"
done

say "FFmpeg / 解码器"
if has ffmpeg; then
  ffmpeg -hide_banner -version 2>/dev/null | head -2
  echo "-- rkmpp/v4l2m2m 解码器:"
  ffmpeg -hide_banner -decoders 2>/dev/null | grep -E "rkmpp|v4l2m2m" || echo "   无（可能需要自带 ffmpeg-rockchip）"
else
  echo "无 ffmpeg 命令，检查库:"
fi
ls -l /usr/lib/libavcodec* 2>/dev/null || echo "未找到 libavcodec"
ls -l /usr/lib/librockchip_mpp* 2>/dev/null || echo "未找到 librockchip_mpp"

say "MPP / 硬件"
ls -l /dev/mpp_service /dev/dma_heap /dev/media* 2>/dev/null || true
cat /sys/kernel/debug/mpp_service/version 2>/dev/null || true

say "音频"
if has aplay; then aplay -l 2>/dev/null; else echo "无 aplay"; fi
ls -l /dev/snd/ 2>/dev/null || echo "无 /dev/snd"

say "输入设备"
grep -E "^(N:|H:)" /proc/bus/input/devices 2>/dev/null || echo "无 /proc/bus/input/devices"

say "屏幕"
for m in /sys/class/drm/*/modes; do [ -f "$m" ] && echo "-- $m"; head -3 "$m"; done 2>/dev/null
cat /sys/class/graphics/fb0/virtual_size 2>/dev/null && echo " <- fb0 virtual_size"

say "中文字体"
if has fc-list; then fc-list 2>/dev/null | grep -iE "cjk|noto.*sc|wqy|droid" | head -5; else echo "无 fc-list"; fi
ls /usr/share/fonts 2>/dev/null | head

say "工具链"
for t in gcc g++ cmake make pkg-config curl openssl; do
  printf '%-10s ' "$t"; has "$t" && "$t" --version 2>/dev/null | head -1 || echo "缺失"
done

say "网络"
ip -4 addr 2>/dev/null | grep -E "inet " || ifconfig 2>/dev/null | grep "inet addr"
cat /proc/net/wireless 2>/dev/null | head -3
iw dev 2>/dev/null | grep -E "Interface|ssid|channel" || true

say "完成"
echo "把以上输出整段贴回即可。"
