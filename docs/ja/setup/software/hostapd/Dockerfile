# spacecraft-net WiFi AP コンテナ（space-host = 8GB Pi の内蔵 wlan0 を AP 専用にする）
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y hostapd dnsmasq iproute2 iw \
    && rm -rf /var/lib/apt/lists/*
COPY hostapd.conf /etc/hostapd/hostapd.conf
COPY ap.conf      /etc/dnsmasq.d/ap.conf
COPY start-ap.sh  /start-ap.sh
RUN chmod +x /start-ap.sh
CMD ["/start-ap.sh"]
