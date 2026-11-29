#!/bin/sh
# Push the current source to the Pi, build it there and restart the service.
# Run from the repository folder on your computer:
#
#   deploy/deploy.sh                 # uses vis.local
#   VIS_HOST=pi@192.168.1.50 deploy/deploy.sh
#
# First time on a fresh Pi, run the installer instead (it also builds):
#   deploy/deploy.sh --install
set -eu
HOST=${VIS_HOST:-vis.local}
cd "$(dirname "$0")/.."

rsync -az --delete --exclude build --exclude data --exclude .git ./ "$HOST:pi-visualizer/"
if [ "${1:-}" = "--install" ]; then
    ssh -t "$HOST" 'cd pi-visualizer && sudo deploy/install.sh'
else
    ssh "$HOST" 'cd pi-visualizer && make pi -j"$(nproc)" && sudo install -m 0755 build/vis /usr/local/bin/vis && sudo systemctl restart vis && sleep 1 && systemctl --no-pager --lines=8 status vis'
fi
