#!/bin/sh
cd "$(dirname "$0")"

# Big core offline: this app runs on the little cores. MinUI.pak/launch.sh
# hands every pak over with cpu4 online and puts it back afterwards.
echo 0 > /sys/devices/system/cpu/cpu4/online 2>/dev/null

export SDL_NOMOUSE=1
export HOME=/mnt/SDCARD
mkdir -p /mnt/SDCARD/Images

./imageviewer.elf &> "$LOGS_PATH/image-viewer.txt"
