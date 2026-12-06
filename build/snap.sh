#!/bin/bash
# jalankan di container: snap.sh NAMA DEMO [SIZE] [WALL]
set -e
mkdir -p /root/Projects && cp -r /src/rootfs/root/Projects/. /root/Projects/
export SDE_FONTDIR=/work/fonts HOME=/root
mkdir -p /src/out/snap
for spec in "$@"; do
  IFS=: read -r name demo size wall <<< "$spec"
  env SDE_SNAPSHOT=/tmp/$name.ppm SDE_DEMO="$demo" SDE_SIZE="${size:-1280x800}" SDE_WALL="${wall:-0}" /work/sde/sde
  cp /tmp/$name.ppm /src/out/snap/$name.ppm
done
