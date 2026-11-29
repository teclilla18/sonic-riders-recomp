#!/usr/bin/env bash
# Installs (or updates) the relay on a Linux server. Run ON the server, from the folder holding this script, the
# riders-relay binary built for that server (GOOS=linux GOARCH=arm64 or amd64) and riders-relay.service:
#     sudo bash install.sh
# It copies the binary, installs the service, opens UDP 7790 in the server's own firewall (iptables / firewalld /
# ufw, whichever exists) and starts the relay. The cloud's own firewall (Oracle: the VCN security list) must allow
# UDP 7790 too; see README.md. Nothing here needs or stores a password, key or token.
set -euo pipefail
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[ -x "$HERE/riders-relay" ] || { echo "riders-relay (the Linux binary) not found next to this script"; exit 1; }
PORT=7790

install -d -m 755 /opt/riders-relay
install -m 755 "$HERE/riders-relay" /opt/riders-relay/riders-relay.new
mv -f /opt/riders-relay/riders-relay.new /opt/riders-relay/riders-relay
install -m 644 "$HERE/riders-relay.service" /etc/systemd/system/riders-relay.service

if command -v ufw >/dev/null && ufw status | grep -q active; then
    ufw allow "$PORT/udp"
elif command -v firewall-cmd >/dev/null && firewall-cmd --state >/dev/null 2>&1; then
    firewall-cmd --permanent --add-port="$PORT/udp" && firewall-cmd --reload
elif command -v iptables >/dev/null; then
    # Oracle's Ubuntu images reject everything not listed: put the rule before that REJECT.
    iptables -C INPUT -p udp --dport "$PORT" -j ACCEPT 2>/dev/null || iptables -I INPUT 1 -p udp --dport "$PORT" -j ACCEPT
    if command -v netfilter-persistent >/dev/null; then netfilter-persistent save; fi
fi

systemctl daemon-reload
systemctl enable --now riders-relay
systemctl restart riders-relay
sleep 1
systemctl --no-pager --lines=3 status riders-relay || true
echo
echo "Health: $(curl -s http://127.0.0.1:8090/healthz || echo 'no answer')"
echo "Counts: $(curl -s http://127.0.0.1:8090/status || echo 'no answer')"
