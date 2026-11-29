#!/bin/sh
# Fetch Debian bookworm arm64 development headers into a local sysroot so the
# Pi-only code can be syntax-checked on a Mac (`make check-pi`). Headers only;
# nothing here is installed or executed.
#   tools/fetch-sysroot.sh build/sysroot
set -e
dest=${1:-build/sysroot}
mirror=https://deb.debian.org/debian
pkgs="libc6-dev linux-libc-dev libdrm-dev libgbm-dev libegl-dev libgles-dev libgl-dev libasound2-dev"

mkdir -p "$dest/.debs"
index="$dest/.debs/Packages"
if [ ! -s "$index" ]; then
    echo "fetching package index"
    curl -fsSL "$mirror/dists/bookworm/main/binary-arm64/Packages.xz" | xz -dc > "$index"
fi

for p in $pkgs; do
    file=$(awk -v p="$p" '$1=="Package:" {cur=$2} cur==p && $1=="Filename:" {print $2; exit}' "$index")
    if [ -z "$file" ]; then
        echo "package $p not found in index" >&2
        exit 1
    fi
    deb="$dest/.debs/$(basename "$file")"
    [ -s "$deb" ] || { echo "fetching $p"; curl -fsSL "$mirror/$file" -o "$deb"; }
    work="$dest/.debs/x-$p"
    rm -rf "$work"
    mkdir -p "$work"
    (cd "$work" && ar x "../$(basename "$deb")")
    tar -xf "$work"/data.tar.* -C "$dest" ./usr/include 2>/dev/null || tar -xf "$work"/data.tar.* -C "$dest"
    rm -rf "$work"
done
echo "sysroot ready in $dest"
