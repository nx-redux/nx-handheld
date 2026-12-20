#!/bin/sh

EMU_EXE=swanstation
CORES_PATH=$(dirname "$0")

###############################

EMU_TAG=$(basename "$(dirname "$0")" .pak)
ROM="$1"
HOME="$USERDATA_PATH"
cd "$HOME"
. "$SHARED_SYSTEM_PATH/bin/netplay-prelaunch.sh"

# Opt into minarch's zero-copy Vulkan DMA-BUF bridge (+ present thread) for PSX.
# Players can still pick OpenGL or Software per game via Emulator Options -> GPU Renderer.
export NX_HWR_VULKAN=1

minarch.elf "$CORES_PATH/${EMU_EXE}_libretro.so" "$ROM" &> "$LOGS_PATH/$EMU_TAG.txt"
if [ -f /tmp/netplay_session ]; then
	netplay.elf --cleanup >> "$LOGS_PATH/netplay-wizard.txt" 2>&1
fi
