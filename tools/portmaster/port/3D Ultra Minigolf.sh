#!/bin/bash
# PORTMASTER WIP: 3d-ultra-minigolf.zip, 3D Ultra Minigolf.sh
# This launcher runs an SDL2 smoke test, not gameplay.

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

echo "3D Ultra Minigolf reconstruction WIP - SDL2 smoke test only, no gameplay"
chmod +x "$GAMEDIR/minigolf.aarch64" "$GAMEDIR/minigolf-data.aarch64"
"$GAMEDIR/minigolf-data.aarch64" check-data "$GAMEDIR/data" || \
  echo "WARNING: original v1.1 data is missing or has an unexpected layout"

pm_platform_helper "$GAMEDIR/minigolf.aarch64"
./minigolf.aarch64 --smoke-test --frames 300
status=$?
pm_finish
exit $status
