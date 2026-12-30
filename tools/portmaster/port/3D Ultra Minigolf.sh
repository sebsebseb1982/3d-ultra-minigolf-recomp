#!/bin/bash
# PORTMASTER: 3d-ultra-minigolf.zip, 3D Ultra Minigolf.sh
# Needs the files of the original game, English 1.1 or French 1.0.

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR=/$directory/ports/3d-ultra-minigolf
CONFDIR="$GAMEDIR/conf"
mkdir -p "$GAMEDIR/data" "$CONFDIR"
cd "$GAMEDIR" || exit 1
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

export XDG_DATA_HOME="$CONFDIR"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export LD_LIBRARY_PATH="$GAMEDIR/libs.${DEVICE_ARCH}:$LD_LIBRARY_PATH"

chmod +x "$GAMEDIR/minigolf.aarch64" "$GAMEDIR/minigolf-data.aarch64"
if ! "$GAMEDIR/minigolf-data.aarch64" check-data "$GAMEDIR/data"; then
  pm_message "Copy the files of 3D Ultra Minigolf (English 1.1 or French 1.0) to ports/3d-ultra-minigolf/data. See log.txt."
  sleep 8
  pm_finish
  exit 1
fi

# Only the exit hotkey of the system (M + Start on muOS): the game reads the
# controller itself. Never add -c: gptokeyb would then also type keys.
$GPTOKEYB "minigolf.aarch64" &
pm_platform_helper "$GAMEDIR/minigolf.aarch64"
./minigolf.aarch64 --play "$GAMEDIR/data" --user-directory "$CONFDIR" --fullscreen
status=$?
pm_finish
exit $status
