#!/bin/sh
# 把程序 + mpv 播放器包装到掌机：sh tools/deploy.sh [root@ip]
set -e
DEV=${1:?用法: sh tools/deploy.sh root@<掌机IP>}
DEST=/mnt/mmc/Roms/APPS/MoonlightRGDS

ssh "$DEV" "mount -o remount,rw /mnt/mmc 2>/dev/null || true; mkdir -p $DEST"
scp -r package/* "$DEV:$DEST/"
ssh "$DEV" "mkdir -p /mnt/mmc/Roms/APPS/Imgs"
scp icon/moonlight-icon-512.png "$DEV:/mnt/mmc/Roms/APPS/Imgs/MoonlightRGDS.png"
ssh "$DEV" "chmod +x $DEST/moonlight-rgds $DEST/MoonlightRGDS.sh $DEST/mpv/bin/mpv 2>/dev/null || true"
echo "deployed -> $DEST"

# 触摸设备默认被 Weston 绑到 DSI-1（上屏），串流时会被 mpv 窗口吃掉；
# 用 udev 规则把它绑到下屏 DSI-2。
ssh "$DEV" "printf '%s\n' 'SUBSYSTEM==\"input\", KERNEL==\"event*\", ENV{ID_INPUT_TOUCHSCREEN}==\"1\", ENV{WL_OUTPUT}=\"DSI-2\"' > /etc/udev/rules.d/99-touch-output.rules && udevadm control --reload-rules 2>/dev/null; udevadm trigger --subsystem-match=input --action=change 2>/dev/null; true"
echo "touch rule -> DSI-2 (重启 Weston 后生效: /etc/init.d/S49weston restart)"
