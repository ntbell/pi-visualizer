#!/bin/sh
# One-time (and repeatable) setup of a Raspberry Pi OS Lite install for vis.
# Run on the Pi from the repository folder:
#
#   sudo deploy/install.sh
#
# Settings (environment variables, defaults shown):
#   VIS_WIDTH=1920 VIS_HEIGHT=1080 VIS_REFRESH=60 VIS_CONNECTOR=HDMI-A-1
#   VIS_MIC_OVERLAY=googlevoicehat-soundcard   (works for INMP441 / SPH0645 boards)
#   VIS_HOSTNAME=vis
#
# What it does (each step is safe to repeat):
#   packages, build + install /usr/local/bin/vis, 'vis' system user, hostname,
#   boot config (I2S mic, KMS, forced 1080p, quiet console), LAN-only firewall,
#   SSH key-only login (only if you already have a key installed), Avahi IPv4
#   only, systemd service.
set -eu

WIDTH=${VIS_WIDTH:-1920}
HEIGHT=${VIS_HEIGHT:-1080}
REFRESH=${VIS_REFRESH:-60}
CONNECTOR=${VIS_CONNECTOR:-HDMI-A-1}
MIC_OVERLAY=${VIS_MIC_OVERLAY:-googlevoicehat-soundcard}
HOSTNAME_NEW=${VIS_HOSTNAME:-vis}

if [ "$(id -u)" -ne 0 ]; then
    echo "run with sudo: sudo deploy/install.sh" >&2
    exit 1
fi
REPO=$(cd "$(dirname "$0")/.." && pwd)
OWNER=${SUDO_USER:-pi}
BOOT=/boot/firmware
[ -d "$BOOT" ] || BOOT=/boot
step() { printf '\n==> %s\n' "$1"; }

step "Installing packages"
apt-get update
DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential pkg-config libdrm-dev libgbm-dev libegl-dev libgles-dev libasound2-dev \
    ffmpeg nftables avahi-daemon alsa-utils curl

step "Building vis"
sudo -u "$OWNER" make -C "$REPO" pi -j"$(nproc)"
install -m 0755 "$REPO/build/vis" /usr/local/bin/vis

step "Creating the vis user"
if ! id vis >/dev/null 2>&1; then
    useradd --system --home-dir /var/lib/vis --shell /usr/sbin/nologin vis
fi
usermod -a -G video,render,audio vis
install -d -o vis -g vis -m 0755 /var/lib/vis
if [ ! -f /var/lib/vis/config.json ]; then
    printf '{"display":{"width":%s,"height":%s,"refresh_hz":%s,"connector":"%s"}}\n' \
        "$WIDTH" "$HEIGHT" "$REFRESH" "$CONNECTOR" > /var/lib/vis/config.json
    chown vis:vis /var/lib/vis/config.json
fi

step "Setting hostname to $HOSTNAME_NEW (dashboard at http://$HOSTNAME_NEW.local)"
if [ "$(hostname)" != "$HOSTNAME_NEW" ]; then
    hostnamectl set-hostname "$HOSTNAME_NEW"
    if grep -q '^127\.0\.1\.1' /etc/hosts; then
        sed -i "s/^127\.0\.1\.1.*/127.0.1.1\t$HOSTNAME_NEW/" /etc/hosts
    else
        printf '127.0.1.1\t%s\n' "$HOSTNAME_NEW" >> /etc/hosts
    fi
fi

step "Boot configuration ($BOOT/config.txt, cmdline.txt)"
CFG=$BOOT/config.txt
cp -n "$CFG" "$CFG.vis-backup" 2>/dev/null || true
# Replace our managed block each run.
sed -i '/^# >>> vis/,/^# <<< vis/d' "$CFG"
# Our block sets the KMS overlay with a bigger CMA pool; comment out any other one.
sed -i 's/^\(dtoverlay=vc4-kms-v3d.*\)$/#\1  # replaced by vis block below/' "$CFG"
cat >> "$CFG" <<EOF
# >>> vis (managed by deploy/install.sh; edits inside this block are overwritten)
[all]
dtparam=i2s=on
dtoverlay=$MIC_OVERLAY
dtoverlay=vc4-kms-v3d,cma-128
dtoverlay=disable-bt
disable_splash=1
# <<< vis
EOF
CMD=$BOOT/cmdline.txt
cp -n "$CMD" "$CMD.vis-backup" 2>/dev/null || true
line=$(head -n1 "$CMD")
for opt in video consoleblank logo.nologo quiet loglevel vt.global_cursor_default; do
    line=$(printf '%s' "$line" | tr ' ' '\n' | grep -v "^$opt\(=\|$\)" | tr '\n' ' ')
done
line="$line video=$CONNECTOR:${WIDTH}x${HEIGHT}@${REFRESH}D consoleblank=0 logo.nologo quiet loglevel=3 vt.global_cursor_default=0"
printf '%s\n' "$(printf '%s' "$line" | tr -s ' ' | sed 's/^ //')" > "$CMD"

step "LAN-only firewall (nftables)"
[ -f /etc/nftables.conf ] && cp -n /etc/nftables.conf /etc/nftables.conf.vis-backup || true
install -m 0644 "$REPO/deploy/nftables.conf" /etc/nftables.conf
nft -c -f /etc/nftables.conf
systemctl enable nftables
systemctl restart nftables

step "Avahi: publish vis.local over IPv4 only"
AV=/etc/avahi/avahi-daemon.conf
sed -i 's/^#\?use-ipv6=.*/use-ipv6=no/; s/^#\?publish-workstation=.*/publish-workstation=no/; s/^#\?publish-hinfo=.*/publish-hinfo=no/' "$AV"
systemctl enable avahi-daemon
systemctl restart avahi-daemon

step "SSH: key-only login"
KEYS=$(getent passwd "$OWNER" | cut -d: -f6)/.ssh/authorized_keys
if [ -s "$KEYS" ]; then
    install -d /etc/ssh/sshd_config.d
    printf 'PasswordAuthentication no\nKbdInteractiveAuthentication no\nPermitRootLogin no\n' \
        > /etc/ssh/sshd_config.d/10-vis.conf
    systemctl reload ssh || systemctl reload sshd || true
    echo "password login disabled (your key in $KEYS keeps working)"
else
    echo "WARNING: no SSH key in $KEYS, so password login stays ON to avoid locking you out."
    echo "         Add a key (ssh-copy-id $OWNER@$HOSTNAME_NEW.local) and run this script again."
fi

step "Services"
install -m 0644 "$REPO/deploy/vis.service" /etc/systemd/system/vis.service
systemctl disable --now hciuart bluetooth 2>/dev/null || true
systemctl disable getty@tty1 2>/dev/null || true   # keep the login prompt off the frame
systemctl daemon-reload
systemctl enable vis
systemctl restart vis || true

step "Done"
echo "Reboot once so the mic overlay and display settings take effect:  sudo reboot"
echo "Then open http://$HOSTNAME_NEW.local on a phone or laptop on the same Wi-Fi."
