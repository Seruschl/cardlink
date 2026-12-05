#!/bin/sh
# Adds a "CardLink" entry to the application menu that opens the CardLink web interface
# of your Cardputer Zero in its own window (Chrome, Chromium, Brave or Edge).
# Usage:  sh install-cardlink.sh ["address [address2 ...]"] [token]        Remove:  sh install-cardlink.sh --uninstall
set -e
cd "$(dirname "$0")"
APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
ICONS="${XDG_DATA_HOME:-$HOME/.local/share}/icons"

if [ "$1" = "--uninstall" ]; then
    rm -f "$APPS/cardlink.desktop" "$ICONS/cardlink.svg" "$HOME/.local/bin/cardlink-open"
    rm -rf "${XDG_CONFIG_HOME:-$HOME/.config}/cardlink-pc"
    echo "CardLink removed."
    exit 0
fi

ADDR="$1"; TOKEN="$2"
[ -n "$ADDR" ] || { printf "Address of the Cardputer (e.g. 192.168.1.50; several separated by spaces): "; read -r ADDR; }
[ -n "$TOKEN" ] || { printf "Token (on the Cardputer: cat ~/.config/cardlink/token): "; read -r TOKEN; }
[ -n "$ADDR" ] || { echo "No address given."; exit 1; }

BIN="$HOME/.local/bin"
CONF_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/cardlink-pc"
mkdir -p "$APPS" "$ICONS" "$BIN" "$CONF_DIR"
install -m 0755 cardlink-open "$BIN/cardlink-open"
cp cardlink.svg "$ICONS/cardlink.svg"

# Settings: token and addresses (several possible, e.g. one per SD card / system)
umask 077
{
    echo "token=$TOKEN"
    for a in $ADDR; do echo "host=$a"; done
} > "$CONF_DIR/config"
umask 022

if command -v curl >/dev/null 2>&1; then
    for a in $ADDR; do
        case "$a" in *:*) u="http://$a/" ;; *) u="http://$a:8822/" ;; esac
        if curl -sf -m 3 -H "X-Token: $TOKEN" "${u}api/info" >/dev/null; then
            echo "$a: connection OK."
        else
            echo "$a: not reachable right now (or wrong token)."
        fi
    done
fi

cat > "$APPS/cardlink.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=CardLink
Comment=Cardputer Zero: screen, keyboard, files
Comment[de]=Cardputer Zero: Bildschirm, Tastatur, Dateien
Exec=$BIN/cardlink-open
Icon=$ICONS/cardlink.svg
Terminal=false
Categories=Utility;
StartupWMClass=CardLink
Actions=edit;

[Desktop Action edit]
Name=Change address…
Name[de]=Adresse ändern…
Exec=$BIN/cardlink-open --edit
DESKTOP
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APPS" 2>/dev/null || true
echo "Done: \"CardLink\" is now in your application menu."
echo "It opens the first address that answers. Right-click the entry -> \"Change address…\" to add or change one."
