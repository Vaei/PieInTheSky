#!/usr/bin/env bash
# Builds on the Pi and (re)starts the service. Usage: deploy/deploy.sh [host]
set -euo pipefail
cd "$(dirname "$0")/.."
host="${1:-pieinthesky@pieinthesky.local}"

tar -czf - CMakeLists.txt src deploy | ssh "$host" 'rm -rf ~/pieinthesky-src && mkdir -p ~/pieinthesky-src && tar -xzf - -C ~/pieinthesky-src'

if [ -f build/video.rgb565 ]; then
  local_sum=$(md5sum build/video.rgb565 | cut -d" " -f1)
  remote_sum=$(ssh "$host" 'md5sum /opt/pieinthesky/video.rgb565 2>/dev/null | cut -d" " -f1' || true)
  if [ "$local_sum" != "$remote_sum" ]; then
    scp -q build/video.rgb565 "$host:/tmp/video.rgb565"
    ssh "$host" 'sudo mkdir -p /opt/pieinthesky && sudo mv /tmp/video.rgb565 /opt/pieinthesky/video.rgb565'
  fi
fi

ssh "$host" 'set -e
cd ~/pieinthesky-src
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j4
sudo install -m755 build/pieinthesky /opt/pieinthesky/pieinthesky
sudo install -m644 deploy/pieinthesky.service /etc/systemd/system/pieinthesky.service
sudo systemctl daemon-reload
sudo systemctl enable pieinthesky >/dev/null 2>&1
sudo systemctl restart pieinthesky'
echo deployed
