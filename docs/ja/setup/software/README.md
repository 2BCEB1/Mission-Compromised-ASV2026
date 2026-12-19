# Mission: Compromised — 平文デモ セットアップ

## リポジトリ構成

| ディレクトリ | 内容 |
|---|---|
| `build/cfs/` | cFS イメージのビルド元 |
| `build/yamcs/` | Yamcs イメージのビルド元。平文版は `build_clear.sh` を使う |
| `sdr/` | Ground / Space SDR コンテナ |
| `hostapd/` | spacecraft-net WiFi AP |
| `cam_esp/` | CAM_ESP ファームウェア |
| `adcs_esp/` | ADCS_ESP ファームウェア |
| `LICENSES/` | third-party ライセンス本文 |

## ビルド順序

1. `build/cfs/` で `cfs-sdls:p9` をビルド
2. `build/yamcs/` で `yamcs-clear:demo5` をビルド
3. `sdr/` で `sdr-host` をビルド
4. `hostapd/` で `space-ap` をビルド
5. CAM_ESP / ADCS_ESP ファームを書き込み

## 必要イメージ

| イメージ | ビルド元 |
|---|---|
| `cfs-sdls:p9` | `build/cfs/` |
| `yamcs-clear:demo5` | `build/yamcs/build_clear.sh` |
| `sdr-host` | `sdr/` |
| `space-ap` | `hostapd/` |

ESP ファームは事前に書き込んでおきます。

- CAM_ESP: `cam_esp/XIAO_ESP32S3_CAM_IMU_udp.ino`
- ADCS_ESP: `adcs_esp/ADCS_ESP_WROOM_servo_udp_applied.ino`

## Yamcs 平文イメージのビルド

```bash
cd build/yamcs
./build_clear.sh 0 yamcs-clear:demo5
```

`build_clear.sh` は `build/yamcs/` を一時コピーし、`dataLinks:` を平文リンクへ差し替えてビルドします。

## ホストとネットワーク

| ホスト | 管理 IP | arch | 役割 |
|---|---|---|---|
| ground-host | `<GROUND_HOST_IP>` | x86_64 | Yamcs・Ground SDR |
| space-host | `<SPACE_HOST_IP>` | aarch64 | WiFi AP・Space SDR |
| flight-host | `<FLIGHT_HOST_IP>` | aarch64 | cFS |

AP サブネット:

| ノード | IP |
|---|---|
| WiFi AP | `192.168.50.1` |
| cFS | `192.168.50.16` |
| CAM_ESP | `192.168.50.17` |
| ADCS_ESP | `192.168.50.18` |

AP を起動する前に、`hostapd/ap.conf` に自分の cFS・CAM_ESP・ADCS_ESP の MAC アドレスを登録してください。

Pluto は両 SDR とも `ip:192.168.2.1` を使います。

UDP 経路:

- Yamcs `tc-out` → Ground SDR `:1234`
- Ground SDR → Yamcs `tm-in` `:2234`
- Space SDR → cFS `192.168.50.16:1234`
- cFS → Space SDR `192.168.50.1:2234`
- 下り開通: `TO_LAB_ENABLE_OUTPUT dest_IP=192.168.50.1`

## 起動順序

### 0. 停止中コンテナの除去

ホスト再起動後は Exited コンテナが残ることがあるため、先に除去します。

```bash
# flight-host
sudo docker rm -f cfs 2>/dev/null

# ground-host
docker rm -f yamcs groundsdr 2>/dev/null

# space-host（AP は残す）
sudo docker rm -f spacesdr 2>/dev/null
```

### 1. space-host: WiFi AP

```bash
# ホスト側の hostapd.service が wlan0 を占有する場合のみ
# sudo systemctl stop hostapd
# sudo systemctl mask hostapd

sudo docker ps | grep space-ap || sudo docker start ap
# コンテナが無い場合
sudo docker run -d --name ap \
  --network host --cap-add NET_ADMIN --cap-add NET_RAW space-ap

sudo docker exec ap cat /var/lib/misc/dnsmasq.leases
```

flight-host 側を AP に接続します。

```bash
sudo nmcli connection up sc-wpa
ip -4 addr show wlan0 | grep inet
# 192.168.50.16 が付くこと
```

AP を作り直した場合は ESP も電源再投入してください。

### 2. flight-host: cFS

```bash
sudo docker run -d --name cfs --network host --cap-add CAP_SYS_RESOURCE \
  -e CI_SDLS=0 \
  cfs-sdls:p9

sudo docker logs cfs | grep 'CI_LAB SDLS'
# 期待: disabled (CI_SDLS=0, clear mode)
```

平文モードでも `--cap-add CAP_SYS_RESOURCE` は必須です。鍵ファイルは不要です。

### 3. ground-host: Yamcs

```bash
docker run -d --name yamcs --network host \
  -e TC_TARGET_HOST=127.0.0.1 \
  -e YAMCS_SECRET_KEY=$(openssl rand -hex 32) \
  yamcs-clear:demo5

docker logs yamcs | grep '\[seed\]'
```

`writeRows -> {"count": 861}` と後始末完了を確認してから次へ進みます。

セットアップが完了すれば、
Web UI: `http://<GROUND_HOST_IP>:8090/`
にアクセスできる。

### 4. ground-host: Ground SDR

```bash
docker run -d --name groundsdr --ipc=host --network host \
  -e SDR_ROLE=ground -e PLUTO_URI=ip:192.168.2.1 \
  -e UP_FREQ=436000000 -e DOWN_FREQ=435000000 \
  -e BAUD=9600 -e SAMP_RATE=1000000 \
  -e TX_GAIN=80 -e RX_GAIN=40 \
  -e UDP_IN_PORT=1234 \
  -e UDP_OUT_HOST=127.0.0.1 -e UDP_OUT_PORT=2234 \
  -e TC_IDLE=0 -e TC_REPEAT=24 \
  -e GR_LOG_LEVEL=info sdr-host
```

### 5. space-host: Space SDR

```bash
sudo docker run -d --name spacesdr --ipc=host --network host \
  -e SDR_ROLE=space -e PLUTO_URI=ip:192.168.2.1 \
  -e UP_FREQ=436000000 -e DOWN_FREQ=435000000 \
  -e BAUD=9600 -e SAMP_RATE=1000000 \
  -e TX_GAIN=80 -e RX_GAIN=40 \
  -e UDP_IN_PORT=2234 \
  -e UDP_OUT_HOST=192.168.50.16 -e UDP_OUT_PORT=1234 \
  -e TC_MAXB=48 \
  -e TM_PREROLL=1 -e TM_PREROLL_SEC=0.3 -e TM_PREROLL_GAP=1.5 \
  -e GR_LOG_LEVEL=info sdr-host
```

両 SDR は起動後 90 秒程度待ちます。

### 6. ESP の電源投入

```text
1. ADCS_ESP 電源ON
2. cFS 起動
3. CAM_ESP 電源ON
```

今のカメラの方向が地球儀を向いていることを確認してから CAM_ESP に電源を入れてください。

### 7. 下り開通

Yamcs Web UI から次を送信します。

```text
TO_LAB_ENABLE_OUTPUT
dest_IP = 192.168.50.1
```

これを送るまで TM は流れません。

## ライセンス

Original code は Apache-2.0 です。外部コンポーネントは各ライセンスに従います。

- `LICENSE`
- `NOTICE`
- `THIRD_PARTY_NOTICES.md`
- `LICENSES/`
