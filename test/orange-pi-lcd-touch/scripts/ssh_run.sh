#!/bin/bash
# ssh_run.sh — non-interactive SSH/SCP helper for Orange Pi boards.
# Avoids sshpass by using SSH_ASKPASS. Works in Git Bash on Windows where sshpass is absent.
#
# Usage:
#   ./ssh_run.sh exec <user> <ip> <password> '<remote command>'
#   ./ssh_run.sh scp  <user> <ip> <password> <local_file> <remote_path>
#   ./ssh_run.sh reboot <user> <ip> <password>          # reboot and wait for SSH to return
#
# Example:
#   ./ssh_run.sh exec shawn 192.168.0.23 shawn 'hostname; ls -l /dev/spidev*'

MODE="$1"; USER="$2"; HOST="$3"; PASS="$4"
ASKPASS="$(mktemp "$TMPDIR/ssh_askpass_XXXXXX.sh")"
printf '#!/bin/bash\necho "%s"\n' "$PASS" > "$ASKPASS"
chmod +x "$ASKPASS"
SSH_COMMON="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10"

run_ssh() {
    SSH_ASKPASS="$ASKPASS" SSH_ASKPASS_REQUIRE=force DISPLAY=:0 \
        ssh $SSH_COMMON "$USER@$HOST" "$@" </dev/null
}

case "$MODE" in
  exec)
    shift 4
    run_ssh "$@"
    ;;
  scp)
    LOCAL="$5"; REMOTE="$6"
    SSH_ASKPASS="$ASKPASS" SSH_ASKPASS_REQUIRE=force DISPLAY=:0 \
        scp $SSH_COMMON "$LOCAL" "$USER@$HOST:$REMOTE" </dev/null
    echo "uploaded $LOCAL -> $USER@$HOST:$REMOTE"
    ;;
  reboot)
    run_ssh 'echo '"$PASS"' | sudo -S reboot' || true
    echo "reboot requested; waiting for host..."
    for i in $(seq 1 30); do
        sleep 2
        if run_ssh 'true' >/dev/null 2>&1; then
            echo "host back online after ~$((i*2))s"; break
        fi
    done
    ;;
  *)
    echo "unknown mode: $MODE" >&2
    echo "usage: $0 {exec|scp|reboot} <user> <ip> <password> [args...]" >&2
    rm -f "$ASKPASS"
    exit 2
    ;;
esac
rm -f "$ASKPASS"
