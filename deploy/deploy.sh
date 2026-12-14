#!/usr/bin/env bash
# Builds on the Pi and (re)starts the service. Usage: deploy/deploy.sh [host]
set -euo pipefail
cd "$(dirname "$0")/.."
host="${1:-pieinthesky@pieinthesky.local}"
ssh() { command ssh -o StrictHostKeyChecking=accept-new -o BatchMode=yes "$@"; }
scp() { command scp -o StrictHostKeyChecking=accept-new -o BatchMode=yes "$@"; }

tar -czf - CMakeLists.txt src deploy | ssh "$host" 'rm -rf ~/pieinthesky-src && mkdir -p ~/pieinthesky-src && tar -xzf - -C ~/pieinthesky-src'

# Copies a clip to the Pi only when its contents differ from what is already there.
sync_clip() {
  local src="$1" dst="$2"
  local local_sum remote_sum
  local_sum=$(md5sum "$src" | cut -d" " -f1)
  remote_sum=$(ssh "$host" "md5sum '$dst' 2>/dev/null | cut -d' ' -f1" || true)
  if [ "$local_sum" != "$remote_sum" ]; then
    scp -q "$src" "$host:/tmp/clip.mp4"
    ssh "$host" "sudo mkdir -p '$(dirname "$dst")' && sudo mv /tmp/clip.mp4 '$dst'"
  fi
}

if [ -f build/video.mp4 ]; then
  sync_clip build/video.mp4 /opt/pieinthesky/video.mp4
fi
for clip in build/clips/*.mp4; do
  [ -f "$clip" ] && sync_clip "$clip" "/opt/pieinthesky/clips/$(basename "$clip")"
done

ssh "$host" 'set -e
cd ~/pieinthesky-src
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j4
sudo install -m755 build/pieinthesky /opt/pieinthesky/pieinthesky
sudo install -m644 deploy/pieinthesky.service /etc/systemd/system/pieinthesky.service
sudo install -m755 deploy/update.sh /usr/local/bin/pieinthesky-update
sudo install -m644 deploy/wifi-reliable.conf /etc/NetworkManager/conf.d/wifi-reliable.conf
sudo mkdir -p /var/log/journal
sudo systemctl daemon-reload
sudo systemctl enable pieinthesky >/dev/null 2>&1
sudo systemctl restart pieinthesky'
echo deployed
