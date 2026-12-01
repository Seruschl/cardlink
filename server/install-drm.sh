#!/bin/sh
# Installs the root helper cardlink-drm. Usage: sudo sh install-drm.sh
set -e
cd "$(dirname "$0")"
install -d -o root -g root -m 0755 /usr/local/lib/cardlink
install -o root -g root -m 0644 cardlink-drm.py /usr/local/lib/cardlink/cardlink-drm.py
install -o root -g root -m 0644 cardlink-drm.service /etc/systemd/system/cardlink-drm.service
systemctl daemon-reload
systemctl enable cardlink-drm.service
systemctl restart cardlink-drm.service
sleep 1
systemctl --no-pager --lines=3 status cardlink-drm.service
ls -l /run/cardlink/drm.sock
