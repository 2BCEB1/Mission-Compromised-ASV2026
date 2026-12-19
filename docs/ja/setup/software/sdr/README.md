# SDR コンテナ

Yamcs と cFS の間を CCSDS over RF で接続する SDR コンテナです。1 イメージを `SDR_ROLE=ground|space` で切り替えて使います。

| Role | RX | TX |
|---|---|---|
| `ground` | 下り TM 復調・RS/畳込み復号 → Yamcs | Yamcs からの上り TC → BCH/CLTU・畳込み → Pluto |
| `space` | 上り TC 復調・CLTU/BCH 復号 → cFS | cFS からの下り TM → RS/ランダマイズ/ASM/畳込み → Pluto |

## ファイル

| ファイル | 役割 |
|---|---|
| `Dockerfile` | GNU Radio / gr-satellites / SoapyPlutoSDR をビルド |
| `app/entrypoint.sh` | env 検証、Pluto プリフライト、ロール切替 |
| `app/ccsds_phy.py` | RF/CCSDS 共通ブロック |
| `app/ccsds_tc.py` | TC の BCH(63,56) / CLTU codec |
| `app/sdr_ground.py` | ground ロールの flowgraph |
| `app/sdr_space.py` | space ロールの flowgraph |

## 依存

Dockerfile が以下を導入します。

- Ubuntu 24.04
- GNU Radio 3.10（gr-fec / gr-soapy）
- gr-satellites `v5.9.0`
- SoapyPlutoSDR（コミット `fa4b7b00742b23bab9bdd4a12fb8bd3e50dff428` に固定）
- libiio v0.x
- Python 3

各ホストのアーキテクチャに合わせてネイティブビルドしてください。

```bash
cd sdr
docker build -t sdr-host .
```

## 共通 env

| env | 既定・例 | 内容 |
|---|---|---|
| `SDR_ROLE` | 必須 | `ground` または `space` |
| `PLUTO_URI` | `ip:192.168.2.1` | Pluto の URI |
| `UP_FREQ` | `436000000` | 上り TC 周波数 |
| `DOWN_FREQ` | `435000000` | 下り TM 周波数 |
| `BAUD` | `9600` | シンボルレート |
| `SAMP_RATE` | `1000000` | サンプリングレート |
| `TX_GAIN` | `80` | Pluto TX ゲイン |
| `RX_GAIN` | `40` | Pluto RX ゲイン |
| `TM_FRAME_SIZE` | `669` | TM フレーム長 |
| `RS_INTERLEAVE` | `3` | RS インタリーブ |

`TM_FRAME_SIZE=669` / `RS_INTERLEAVE=3` は既定なので、通常は指定不要です。変更する場合は ground/space 両方に同値を指定してください。

## ground ロール（ground-host）

Yamcs と ground SDR が同居する構成です。

```bash
docker run -d --name groundsdr --ipc=host --network host \
  -e SDR_ROLE=ground \
  -e PLUTO_URI=ip:192.168.2.1 \
  -e UP_FREQ=436000000 -e DOWN_FREQ=435000000 \
  -e BAUD=9600 -e SAMP_RATE=1000000 \
  -e TX_GAIN=80 -e RX_GAIN=40 \
  -e UDP_IN_PORT=1234 \
  -e UDP_OUT_HOST=127.0.0.1 -e UDP_OUT_PORT=2234 \
  -e TC_IDLE=0 -e TC_REPEAT=24 \
  -e GR_LOG_LEVEL=info \
  sdr-host
```

## space ロール（space-host）

cFS は `192.168.50.16` です。

```bash
sudo docker run -d --name spacesdr --ipc=host --network host \
  -e SDR_ROLE=space \
  -e PLUTO_URI=ip:192.168.2.1 \
  -e UP_FREQ=436000000 -e DOWN_FREQ=435000000 \
  -e BAUD=9600 -e SAMP_RATE=1000000 \
  -e TX_GAIN=80 -e RX_GAIN=40 \
  -e UDP_IN_PORT=2234 \
  -e UDP_OUT_HOST=192.168.50.16 -e UDP_OUT_PORT=1234 \
  -e TC_MAXB=48 \
  -e TM_PREROLL=1 -e TM_PREROLL_SEC=0.3 -e TM_PREROLL_GAP=1.5 \
  -e GR_LOG_LEVEL=info \
  sdr-host
```

## 必須の実行オプション

- `--ipc=host`  
  GNU Radio の循環バッファに必要です。Docker 既定の 64MB `/dev/shm` では flowgraph が即終了する場合があります。
- `--network host`  
  `ip:` 形式の Pluto URI を使う場合に必要です。
- USB Pluto を使う場合は `--device=/dev/bus/usb` を追加してください。

## 起動確認

両ホストのログに次の行が出ることを確認します。

```text
sdr_ground TM framing: frame_size=669 interleave=3 coded_len=765 rs_kk=223
sdr_space  TM framing: frame_size=669 interleave=3 coded_len=765 rs_kk=223
```

space SDR の TC 復号ログ:

```bash
docker logs spacesdr | grep tc_decoder
```

正常時は `blocks=N bad=0 tail=True` に加え、cFS EVS または Yamcs 側でコマンド受理を確認してください。

## 運用上の注意

- ground は `TC_IDLE=0 TC_REPEAT=24`、space は `TC_MAXB=48` を維持してください。単発 TC の受理率に直結します。
- space-host では `DEBUG_DUMP_DIR` を付けないでください。SD カードへの連続書き込みで上りが不安定になります。
- `TC_SCRAMBLE` はコード既定 `1` です。両端で同値にしてください。片端だけ変更すると通信しません。
- Pluto 起動後は最大 90 秒程度待ちます。
- Yamcs の `tc-out` は ground SDR と同居する場合 `127.0.0.1:1234` に設定してください。
