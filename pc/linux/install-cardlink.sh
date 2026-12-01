#!/bin/sh
# Adds a "CardLink" entry to the application menu that opens the CardLink web interface
# of your Cardputer Zero in its own window (Chrome, Chromium, Brave or Edge).
# Usage:  sh install-cardlink.sh [address] [token]        Remove:  sh install-cardlink.sh --uninstall
set -e
cd "$(dirname "$0")"
APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
ICONS="${XDG_DATA_HOME:-$HOME/.local/share}/icons"

if [ "$1" = "--uninstall" ]; then
    rm -f "$APPS/cardlink.desktop" "$ICONS/cardlink.svg"
    echo "CardLink removed."
    exit 0
fi

BROWSER=""
for b in google-chrome-stable google-chrome chromium chromium-browser brave-browser brave microsoft-edge-stable microsoft-edge; do
    if command -v "$b" >/dev/null 2>&1; then BROWSER="$b"; break; fi
done
[ -n "$BROWSER" ] || { echo "No Chromium-based browser found (Chrome, Chromium, Brave, Edge)."; exit 1; }

ADDR="$1"; TOKEN="$2"
[ -n "$ADDR" ] || { printf "Address of the Cardputer (e.g. 192.168.1.50): "; read -r ADDR; }
[ -n "$TOKEN" ] || { printf "Token (on the Cardputer: cat ~/.config/cardlink/token): "; read -r TOKEN; }
[ -n "$ADDR" ] || { echo "No address given."; exit 1; }

if command -v curl >/dev/null 2>&1; then
    if curl -sf -m 5 -H "X-Token: $TOKEN" "http://$ADDR:8822/api/info" >/dev/null; then
        echo "Connection OK."
    else
        echo "Warning: Cardputer not reachable or wrong token – the menu entry is created anyway."
    fi
fi

mkdir -p "$APPS" "$ICONS"
cp cardlink.svg "$ICONS/cardlink.svg"
cat > "$APPS/cardlink.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=CardLink
Comment=Cardputer Zero: screen, keyboard, files
Exec=$BROWSER "--app=http://$ADDR:8822/#t=$TOKEN" --class=CardLink
Icon=$ICONS/cardlink.svg
Terminal=false
Categories=Utility;
StartupWMClass=CardLink
DESKTOP
chmod 0600 "$APPS/cardlink.desktop"   # contains the token
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APPS" 2>/dev/null || true
echo "Done: \"CardLink\" is now in your application menu."
