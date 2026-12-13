#!/bin/bash
# setup_autostart.sh — deploy home_monitor LVGL UI as a systemd service on Orange Pi Zero 3W.
# Usage: ./setup_autostart.sh <user> <ip> <password>
# Example: ./setup_autostart.sh erin 192.168.0.30 erin
set -u

U="$1"; H="$2"; P="$3"
APP="/home/$U/lvgl_app"
UNIT="/etc/systemd/system/home-monitor.service"

SERVICE=$(cat <<EOF
[Unit]
Description=Home Monitor LVGL UI (ST7796U touch + audio buttons)
After=local-fs.target
Wants=local-fs.target

[Service]
Type=simple
User=root
WorkingDirectory=$APP
Environment=PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
ExecStart=$APP/home_monitor
Restart=always
RestartSec=5
StandardOutput=journal
StandardError=journal

[Install]
WantedBy=multi-user.target
EOF
)

ASKPASS=$(mktemp "${TMPDIR:-/tmp}/hm_askpass_XXXXXX.sh")
printf '#!/bin/bash\necho "%s"\n' "$P" > "$ASKPASS"
chmod +x "$ASKPASS"
SSH_COMMON="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10"

ssh_exec() {
    SSH_ASKPASS="$ASKPASS" SSH_ASKPASS_REQUIRE=force DISPLAY=:0 \
        ssh $SSH_COMMON "$U@$H" "$@" </dev/null
}

TMPUNIT=$(mktemp "${TMPDIR:-/tmp}/home-monitor.service.XXXXXX")
printf '%s\n' "$SERVICE" > "$TMPUNIT"

echo "==> deploying systemd service to $U@$H ($APP)"
SSH_ASKPASS="$ASKPASS" SSH_ASKPASS_REQUIRE=force DISPLAY=:0 \
    scp $SSH_COMMON "$TMPUNIT" "$U@$H:/tmp/home-monitor.service" </dev/null

ssh_exec "echo '$P' | sudo -S cp /tmp/home-monitor.service $UNIT && \
echo '$P' | sudo -S systemctl daemon-reload && \
echo '$P' | sudo -S systemctl enable --now home-monitor.service"

echo "==> status on $H:"
ssh_exec "systemctl is-enabled home-monitor.service; systemctl is-active home-monitor.service; pgrep -a home_monitor; echo '--- unit ---'; sed -n '1,20p' $UNIT"

rm -f "$TMPUNIT" "$ASKPASS"
