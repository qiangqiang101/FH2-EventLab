#!/bin/sh
# Build EventLab.dll and copy it to the game's mod folder (close the game first: the DLLs are locked while it runs).
#   tools/deploy.sh             EventLab only
#   tools/deploy.sh --platform  and the platform built from fh2-mod-platform (DWrite.dll), which has the FORZA HUB
#                               tile kind EventLab's hub needs. The DWrite.dll it replaces is kept, once, in
#                               fh2-mods\EventLab\platform-backup.
set -e
cd "$(dirname "$0")/.."
AZ="D:/Games/FH2/azimuth-windows"
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=fh2-mod-platform/cmake/mingw-w64-x86_64.cmake >/dev/null
cmake --build build
cp -v build/EventLab.dll "$AZ/fh2-mods/EventLab.dll"
mkdir -p "$AZ/fh2-mods/EventLab/props" && cp assets/props/*.png "$AZ/fh2-mods/EventLab/props/"   # the props' pictures (tools/prop_pictures)
mkdir -p "$AZ/fh2-mods/EventLab/worldmodels" && cp assets/worldmodels/*.json "$AZ/fh2-mods/EventLab/worldmodels/" && cp assets/worldmodels.tsv assets/model_zones.tsv assets/model_zones_549.tsv assets/library_hidden.txt assets/library_hidden_549.txt "$AZ/fh2-mods/EventLab/"   # the library's world models
mkdir -p "$AZ/fh2-mods/EventLab/island_package" && cp assets/island_package/* "$AZ/fh2-mods/EventLab/island_package/"   # Storm Island's added package (worldmodels_install_files)
mkdir -p "$AZ/fh2-mods/EventLab/island_models" && cp assets/island_models/*.modelbin "$AZ/fh2-mods/EventLab/island_models/"   # Storm Island's missing models (worldmodels_install_files)
cmp -s build/EventLab.dll "$AZ/fh2-mods/EventLab.dll" || { echo "NOT INSTALLED: the game still has the old EventLab.dll (close the game and deploy again)"; exit 1; }
if [ "$1" = "--platform" ]; then
    mkdir -p "$AZ/fh2-mods/EventLab/platform-backup"
    [ -f "$AZ/fh2-mods/EventLab/platform-backup/DWrite.dll" ] || cp -v "$AZ/DWrite.dll" "$AZ/fh2-mods/EventLab/platform-backup/DWrite.dll"
    cp -v build/fh2-mod-platform/DWrite.dll "$AZ/DWrite.dll"
    cmp -s build/fh2-mod-platform/DWrite.dll "$AZ/DWrite.dll" || { echo "NOT INSTALLED: the platform (close the game and deploy again)"; exit 1; }
fi
