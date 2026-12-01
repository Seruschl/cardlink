#!/bin/sh
# Installs the CardLink service on the Cardputer Zero for the current user (no root needed).
# Usage (on the Cardputer, inside this folder):  sh install.sh
# Optional afterwards, for apps that draw via KMS/DRM:  sudo sh install-drm.sh
set -e
cd "$(dirname "$0")"

for g in video input; do
    if ! id -nG | tr ' ' '\n' | grep -qx "$g"; then
        echo "Warning: user $USER is not in group '$g' (needed for screen/keyboard): sudo usermod -aG $g $USER"
    fi
done

install -d "$HOME/.local/lib/cardlink" "$HOME/.config/systemd/user"
install -m 0644 cardlink.py cardlink-web.html "$HOME/.local/lib/cardlink/"
install -m 0644 cardlink.service "$HOME/.config/systemd/user/"
systemctl --user daemon-reload
systemctl --user enable cardlink.service
systemctl --user restart cardlink.service

# Keep running without an active login (otherwise the service stops when you log out)
if [ "$(loginctl show-user "$USER" -p Linger --value 2>/dev/null)" != "yes" ]; then
    loginctl enable-linger "$USER" 2>/dev/null || echo "Hint: run 'sudo loginctl enable-linger $USER' so CardLink starts at boot."
fi

sleep 2
systemctl --user --no-pager --lines=2 status cardlink.service || true
echo
echo "Address: http://$(hostname -I 2>/dev/null | awk '{print $1}'):8822/"
echo "Token:   $(cat "$HOME/.config/cardlink/token")"
