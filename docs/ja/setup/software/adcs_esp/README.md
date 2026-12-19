# ADCS_ESP セットアップ

ESP32-WROOM-32 + PCA9685 + DS3115MG サーボを、cFS の `ROT_IF` アプリから WiFi/UDP で制御するファームウェアです。

## ハードウェア

| 項目 | 値 |
|---|---|
| MCU | ESP32-WROOM-32 |
| PWM driver | PCA9685（I2C `0x40`） |
| Servo | DS3115MG（180° 位置制御） |
| I2C | `G21 -> SDA`、`G22 -> SCL` |
| Logic power | `3V3 -> VCC`、GND 共通 |
| Servo power | 外部 6V / 3A を PCA9685 `V+` へ、GND 共通 |

サーボのパルスは `450 + angle_deg * 10` µs、安全範囲は `450..2250 µs` です。範囲外は多回転暴走の危険があるため厳守してください。

## Arduino 設定

- Board: `ESP32-WROOM-32`
- 必要なライブラリ:
  - Arduino ESP32 core
  - [`Adafruit_PWMServoDriver`](https://github.com/adafruit/Adafruit-PWM-Servo-Driver-Library)
- `pwm.setOscillatorFrequency(27000000)` は必須です。省略すると PWM 周波数がずれてサーボが動きません。
- `SSID` と `PASS` を AP 設定に合わせて変更してください。

```cpp
const char* SSID = "spacecraft-net";
const char* PASS = "CHANGE_ME_STRONG";
```

## ネットワーク

| ノード | IP |
|---|---|
| WiFi AP | `192.168.50.1` |
| cFS | `192.168.50.16` |
| CAM_ESP | `192.168.50.17` |
| ADCS_ESP | `192.168.50.18` |

ADCS_ESP の IP は AP 側の DHCP 静的リースで `192.168.50.18` を割り当てます。`hostapd/ap.conf` に自分の ADCS_ESP の MAC アドレスを登録してください。

| Port | Direction |
|---|---|
| UDP `8500` | ADCS_ESP が command を受信 |
| UDP `8501` | ADCS_ESP から cFS `192.168.50.16` へ telemetry を送信 |

## 書き込み

1. Arduino IDE で `ADCS_ESP_WROOM_servo_udp_applied.ino` を開きます。
2. ESP32 board package と `Adafruit_PWMServoDriver` をインストールします。
3. Board に `ESP32-WROOM-32` を選択します。
4. `SSID` / `PASS` を AP 設定に合わせて書き込みます。
5. Serial Monitor を 115200 bps で開きます。

正常時の Serial 出力例:

```text
WiFi connected. IP: 192.168.50.18
UDP listen=8500  TLM->192.168.50.16:8501
```

起動時にサーボが 0° へ戻ります。

## 動作確認

cFS を介さず、`build/cfs/rot_if/fsw/standalone/rot_checkout.c` からコマンドを送れます。

```bash
cc -std=c99 -Wall \
  -Ibuild/cfs/rot_if/fsw/shared \
  build/cfs/rot_if/fsw/standalone/rot_checkout.c \
  build/cfs/rot_if/fsw/shared/rot_device.c \
  -o /tmp/rot_checkout

/tmp/rot_checkout 900 60 192.168.50.18 8500 8501
```

`900` は 90.0°、`60` は 6.0°/秒です。 telemetry に `cur_angle` と `state` が表示されれば成功です。

## ワイヤプロトコル

すべて big-endian、CRC は CRC-16/CCITT-FALSE（init `0xFFFF`、poly `0x1021`）です。

### Command: 12 bytes

| Offset | Field | Size | Content |
|---:|---|---:|---|
| 0 | SYNC | 2 | `0xAA 0x55` |
| 2 | SEQ | 2 | u16 |
| 4 | CMD | 1 | `1` = `SET_ANGLE` |
| 5 | ANGLE | 2 | u16、0.1° 単位（0..1800） |
| 7 | RATE | 2 | u16、0.1°/秒 単位（0 は最速） |
| 9 | RSV | 1 | `0x00` |
| 10 | CRC16 | 2 | byte 0..9 に対する CRC |

### Telemetry: 10 bytes

| Offset | Field | Size | Content |
|---:|---|---:|---|
| 0 | SYNC | 2 | `0xAA 0x55` |
| 2 | LAST_SEQ | 2 | u16 |
| 4 | CUR_ANGLE | 2 | u16、0.1° 単位 |
| 6 | STATE | 1 | b0 moving / b1 arrived / b2 released / b3 powered / b4 error |
| 7 | RSV | 1 | `0x00` |
| 8 | CRC16 | 2 | byte 0..7 に対する CRC |

## 注意

- テレメータの角度は実測角ではなく、最後に指令した角度の追跡値です。
- 現行コードは PCA9685 の全 16ch を駆動します。デモ用サーボ以外は接続しないでください。
- WiFi 再接続処理は未実装です。AP を再起動した場合は ADCS_ESP を電源再投入してください。
