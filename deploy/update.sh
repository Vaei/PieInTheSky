#!/usr/bin/env bash
# Runs on the Pi: fetches the latest code from GitHub, builds it and restarts the display.
# Clips and /etc/pieinthesky/location.conf are left alone.
set -euo pipefail
repo=https://github.com/Vaei/PieInTheSky.git
src="$HOME/pieinthesky-src"

rm -rf "$src"
git clone -q --depth 1 "$repo" "$src"
cd "$src"
echo "building $(git log -1 --format='%h %s')"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j4
sudo install -m755 build/pieinthesky /opt/pieinthesky/pieinthesky
sudo install -m644 deploy/pieinthesky.service /etc/systemd/system/pieinthesky.service
sudo install -m755 deploy/update.sh /usr/local/bin/pieinthesky-update
sudo install -m644 deploy/wifi-reliable.conf /etc/NetworkManager/conf.d/wifi-reliable.conf
sudo mkdir -p /var/log/journal
sudo systemctl daemon-reload
sudo systemctl restart pieinthesky
echo updated
