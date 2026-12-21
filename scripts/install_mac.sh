#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BUNDLE="$ROOT_DIR/build/GlassFX.plugin"
NAME="GlassFX.plugin"

if [ ! -d "$BUNDLE" ]; then
    echo "Plugin not built yet. Run ./scripts/build_mac.sh first."
    exit 1
fi

shopt -s nullglob
apps=(/Applications/Adobe\ After\ Effects\ *)
shopt -u nullglob

if [ ${#apps[@]} -eq 0 ]; then
    echo "No After Effects install found in /Applications."
    exit 1
fi

installed=0
for app in "${apps[@]}"; do
    dest="$app/Plug-ins/Effects"
    if [ ! -d "$dest" ]; then
        continue
    fi
    echo "Installing $NAME to $dest ..."
    sudo rm -rf "$dest/$NAME"
    sudo cp -R "$BUNDLE" "$dest/$NAME"
    installed=1
done

if [ "$installed" -ne 1 ]; then
    echo "Found After Effects, but no Plug-ins/Effects folder."
    exit 1
fi

echo "Installed. Quit After Effects completely, then reopen it and search for 'GlassFX' (Effect > GlassFX > GlassFX)."
