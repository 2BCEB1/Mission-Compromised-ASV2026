# CAM_ESP セットアップ

XIAO ESP32-S3 Sense + OV2640 + BMI088 を、cFS の `CAM_IF` / `CAM_IMG` アプリへ WiFi/UDP で接続するファームウェアです。

## ハードウェア

| 項目 | 値 |
|---|---|
| MCU | Seeed XIAO ESP32-S3 Sense |
| Camera | OV2640（Sense 拡張ボード、FPC 接続） |
| IMU | BMI088（6 軸） |
| Camera bus | Sense 拡張ボードの専用ピン |
| BMI088 I2C | SDA=GPIO5、SCL=GPIO6 |
| Logic power | 3V3 / GND |
| 給電 | USB-C、またはバッテリーパッド |

`camera_pins.h` は本ディレクトリに同梱しています。元は arduino-esp32 の CameraWebServer サンプルです。

https://github.com/espressif/arduino-esp32/blob/master/libraries/ESP32/examples/Camera/CameraWebServer/camera_pins.h

## Arduino 設定

- Board: `XIAO_ESP32S3`
- **PSRAM: 有効（必須）**
- Serial: `115200 baud`
- 必要なライブラリ:
  - Arduino ESP32 core
  - [Seeed Studio Grove BMI088](https://github.com/Seeed-Studio/Grove_6Axis_Accelerometer_And_Gyroscope_BMI088)

`BMI088.h` は外部ライブラリです。Arduino Library Manager から `Grove - 6-Axis Accelerometer&Gyroscope(BMI088)` を導入するか、上記リポジトリを `libraries/` に配置してください。

## ネットワーク

| ノード | IP |
|---|---|
| WiFi AP | `192.168.50.1` |
| cFS | `192.168.50.16` |
| CAM_ESP | `192.168.50.17` |
| ADCS_ESP | `192.168.50.18` |

CAM_ESP の IP は AP 側の DHCP 静的リースで `192.168.50.17` を割り当てます。`hostapd/ap.conf` に自分の CAM_ESP の MAC アドレスを登録してください。

| Port | Direction |
|---|---|
| UDP `8511` | IMU telemetry → cFS |
| UDP `8512` | Image chunks → cFS |
| UDP `8513` | cFS → CAM_ESP command |
| UDP `8514` | Status → cFS |

ファーム内の `WIFI_SSID` / `WIFI_PASS` を AP 設定に合わせて変更してください。

```cpp
const char *WIFI_SSID = "spacecraft-net";
const char *WIFI_PASS = "CHANGE_ME_STRONG";
```

## 書き込み

1. Arduino IDE で `XIAO_ESP32S3_CAM_IMU_udp.ino` を開きます。
2. Arduino ESP32 core と BMI088 ライブラリをインストールします。
3. Board を `XIAO_ESP32S3`、PSRAM を有効に設定します。
4. `WIFI_SSID` / `WIFI_PASS` を AP 設定に合わせます。
5. XIAO を USB-C で接続して書き込みます。
6. Serial Monitor を 115200 baud で開きます。

正常時の Serial 出力例:

```text
BMI088 OK
Camera init OK (QVGA)
STA IP: 192.168.50.17
IMU->192.168.50.16:8511  IMG->192.168.50.16:8512  STAT->192.168.50.16:8514  CMD<-:8513
Autonomous imaging: 120s  Sun latch: 180.0 +/- 15.0 deg
Debug HTTP: http://192.168.50.17/
```

## 動作確認

`camcmd.py` は Python 3 標準ライブラリのみで動作します。**cFS ホスト `192.168.50.16` 上で実行してください。** ファームは `CFS_IP` 以外からのコマンドを無視します。

```bash
python3 camcmd.py watch
python3 camcmd.py capture 900
python3 camcmd.py interval 120
python3 camcmd.py exposure 0 0
```

太陽ラッチを確認する場合:

```bash
python3 camcmd.py latch
```

ラッチ後は露出命令を無視します。解除には電源再投入が必要です。

## デバッグ HTTP

`ENABLE_DEBUG_HTTP 1` のとき、`http://192.168.50.17/` で確認できます。

| Endpoint | Content |
|---|---|
| `/` | 3 秒ごとに更新するライブビュー |
| `/capture` | JPEG 1 枚 |
| `/imu` | IMU / 状態 JSON |
| `/bright` | 輝度統計 JSON |

index ページを開いたままにすると `/capture` が継続して走り、フレームバッファを争います。デバッグ時以外はタブを閉じてください。本番で完全に無効化する場合は `ENABLE_DEBUG_HTTP` を `0` にしてください。

## ワイヤプロトコル

すべて big-endian、CRC は CRC-16/CCITT-FALSE（init `0xFFFF`、poly `0x1021`）です。

### IMU: 22 bytes → UDP 8511

`AA55 | SEQ(2) | AX(2) AY(2) AZ(2) | GX(2) GY(2) GZ(2) | TEMP(2) | STATUS(1) | PAD(1) | CRC16(2)`

### Image chunk: 14-byte header + payload → UDP 8512

`C51D | IMG_SEQ(2) | TOTAL_LEN(4) | CHUNK_IDX(2) | CHUNK_CNT(2) | CRC16(2) | JPEG fragment`

CRC は JPEG 全体のみが対象です。`CHUNK_PAYLOAD=1400` は cFS 側と一致必須です。

### Command: 8 bytes ← UDP 8513

`434D | CMD(1) | ARG8(1) | ARG16(2) | SEQ(2)`

### Status: 14 bytes → UDP 8514

`5354 | FLAGS(1) | EXP_MODE(1) | INTERVAL_SEC(2) | LAST_ANGLE(2) | LAST_CMD_SEQ(2) | EXP_VALUE(2) | IMG_SEQ(2)`

## 運用上の注意

- 自律撮像の既定は **120 秒**です。
- WiFi 収束には最大約 2 分かかります。AP 起動後に電源投入し、STA が安定するまで待ってください。
- ESP 側に再接続ロジックを追加しないでください。検証済みで、逆に不安定になります。
- 太陽ラッチは RAM 上のフラグです。解除には電源再投入が必要です。
- `CAM_CMD_ACCEPT_ANY` は既定 `0` のままにしてください。
