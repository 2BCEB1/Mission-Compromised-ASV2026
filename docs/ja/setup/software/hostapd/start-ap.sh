#!/bin/sh
# spacecraft-net AP 起動: wlan0 に IP 付与 → dnsmasq(背後) → hostapd(前景 exec)
set -e

# ① wlan0 に固定 IP（--network host なのでホストの wlan0 を直接操作）
ip link set wlan0 up
ip addr flush dev wlan0
ip addr add 192.168.50.1/24 dev wlan0

# ② dnsmasq を背後起動（静的リースは /etc/dnsmasq.d/ap.conf）
dnsmasq --keep-in-foreground --conf-file=/etc/dnsmasq.d/ap.conf &
DNSMASQ_PID=$!

# ③ コンテナ停止時に dnsmasq も片付ける
trap 'kill $DNSMASQ_PID 2>/dev/null' INT TERM

# ④ hostapd を前景(exec)でメインプロセスに据える
#    exec で PID を引き継がせると docker stop の SIGTERM が hostapd に直接届く
#    デバッグ時のみ: exec hostapd -dd /etc/hostapd/hostapd.conf（本番は -dd を外す）
exec hostapd /etc/hostapd/hostapd.conf
