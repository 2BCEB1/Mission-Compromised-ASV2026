# spacecraft-net WiFi AP

space-host（8GB Pi）の内蔵 `wlan0` を AP 専用にし、cFS・CAM_ESP・ADCS_ESP を接続するコンテナです。

## ファイル

| ファイル | 役割 |
|---|---|
| `Dockerfile` | `space-ap` イメージをビルド |
| `hostapd.conf` | AP 設定（SSID、channel、WPA2） |
| `ap.conf` | dnsmasq 設定と DHCP 静的リース |
| `start-ap.sh` | wlan0 設定 → dnsmasq → hostapd 起動 |
| `host-setup/99-unmanage-wlan0.conf` | space-host ホスト側で wlan0 を NetworkManager の管理対象から外す |

## space-host ホスト側の準備

管理は有線 `eth0` を使って行います。`wlan0` は AP 専用にします。

```bash
sudo cp host-setup/99-unmanage-wlan0.conf /etc/NetworkManager/conf.d/
sudo systemctl restart NetworkManager
nmcli device status
```

`wlan0` が `unmanaged` になっていることを確認してください。

ホスト側の `hostapd.service` が `wlan0` を占有する場合は、事前に停止・無効化します。

```bash
sudo systemctl stop hostapd
sudo systemctl mask hostapd
```

## ビルド

デプロイ前に `ap.conf` の MAC アドレスプレースホルダーを自分の機器に置き換え、コメントを外してください。

```bash
cd hostapd
docker build -t space-ap .
```

## 起動

```bash
docker run -d --name ap \
  --network host \
  --cap-add NET_ADMIN --cap-add NET_RAW \
  space-ap
```

- `--network host` により、コンテナ内 hostapd がホストの `wlan0` を直接制御します。
- `eth0` の SSH 管理経路は維持されます。
- 起動しない場合は、切り分けとして一時的に `--privileged` を追加できます。

## ネットワーク設定

| 項目 | 値 |
|---|---|
| SSID | `spacecraft-net` |
| Channel | `4` |
| Country code | `JP` |
| Security | WPA2-PSK / CCMP |
| AP IP | `192.168.50.1` |
| DHCP range | `192.168.50.10〜192.168.50.20` |

DHCP 静的リースは **デプロイ前に必ず自分の機器を登録してください**。`ap.conf` には実 MAC アドレスを同梱していません。

| ノード | IP |
|---|---|
| cFS | `192.168.50.16` |
| CAM_ESP | `192.168.50.17` |
| ADCS_ESP | `192.168.50.18` |

`ap.conf` の次の行を有効化し、各機器の MAC アドレスを設定します。

```ini
dhcp-host=<CFS_MAC>,192.168.50.16
dhcp-host=<CAM_ESP_MAC>,192.168.50.17
dhcp-host=<ADCS_ESP_MAC>,192.168.50.18
```

MAC アドレスを確認する方法の例:

```bash
# flight-host
ip link show wlan0

# ESP はシリアルモニタの起動ログなどで確認
```

`wpa_passphrase=CHANGE_ME_STRONG` はプレースホルダーです。デプロイ先の `hostapd.conf` と ESP ファームの `WIFI_PASS` を一致させてください。

## 確認

```bash
docker logs ap
docker exec ap iw dev wlan0 station dump
docker exec ap cat /var/lib/misc/dnsmasq.leases
```

`station dump` に `.16` / `.17` / `.18` の 3 局が表示され、dnsmasq リースも同じ IP なら正常です。

## 運用上の注意

- デモでは AP を最初に起動します。AP が無いと cFS・ESP の WiFi リンクが成立しません。
- AP 起動後、STA が安定するまで最大約 2 分かかることがあります。
- AP を再起動すると ESP が自動復帰しない場合があります。ESP は電源再投入してください。
- dnsmasq のリース DB はコンテナ内にあり、`docker rm` で消えます。`ap.conf` に自分の機器の MAC アドレスを登録しておけば IP は決定論的です。
- ESP 側に WiFi 再接続ロジックを追加しないでください。検証済みで、逆に不安定になります。

## トラブルシュート

`Could not set channel for kernel driver` が出る場合は、space-host ホスト側で規制ドメインを設定してから再起動してください。

```bash
sudo iw reg set JP
```

それでも失敗する場合は、NetworkManager または `wpa_supplicant` が `wlan0` を保持していないか確認してください。
