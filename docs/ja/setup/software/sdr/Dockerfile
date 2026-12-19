# =============================================================================
# SDR コンテナ — CCSDS TM/TC PHY (GNU Radio 3.10)
# Ground / SpaceCraft SDR を単一テンプレートで賄う。
# ロールは entrypoint が env SDR_ROLE=ground|space で切替。
#   ground : 上り TC エンコード(BCH/CLTU) TX  +  下り TM デコード(RS/畳込み) RX
#   space  : 上り TC デコード(BCH/CLTU) RX     +  下り TM エンコード(RS/畳込み) TX
# amd64(Host A)/ arm64(8GB Pi) を各ホストでネイティブビルドする(方針: 各アーキ・ネイティブ)。
#
# ── 導入方針(あなたの方針の適用) ────────────────────────────────────────────
#  * 欠けている機能は自作せず、最新にあれば更新して使う。無ければ再現/最小自作。
#  * 参照元はコメントに URL + tag/commit + file:line で明記する。
#
# ── 各コンポーネントの根拠(一次確認済) ──────────────────────────────────────
#  [GNU Radio 3.10] Ubuntu 24.04 apt。gr-fec の CCSDS 畳込みエンコーダ
#     encode_ccsds_27_bb(= Phil Karn/KA9Q 実装)と gr-soapy を含む。
#     ref: gnuradio/gnuradio gr-fec/include/gnuradio/fec/encode_ccsds_27_bb.h L20
#          ("rate 1/2, k=7 convolutional encoder for the CCSDS standard")
#          gr-fec/include/gnuradio/fec/ccsds_encoder.h L31 ("Uses Phil Karn's (KA9Q) implementation")
#  [gr-satellites v5.9.0] GNU Radio 3.10 対応。
#     下り TM の encode_rs / ccsds_concatenated_deframer を提供(TC は非対応=下り専用)。
#     ref: daniestevez/gr-satellites README ("v5.x.y ... supports GNU Radio 3.10")
#          CHANGELOG.md ("[5.9.0] - 2025-12-14")
#          lib/encode_rs_impl.h L35-49 (d_ccsds_nn=255, setup_ccsds(dual_basis))
#          python/components/deframers/ccsds_concatenated_deframer.py L18-64
#     build deps: pybind11(3.10), cmake / python deps: construct>=2.9, requests
#     ref: docs/source/installation.rst L12-45
#  [SoapyPlutoSDR] ソースビルド。deps = libiio, libad9361。
#     ref: pothosware/SoapyPlutoSDR README ("git clone → cmake → make install"; Dependencies)
#  [libiio] v0.x に固定。main は v1.0 で C API 非互換(既知 gotcha)。
#     ref: SoapyPlutoSDR README が指す libiio#586。apt(Ubuntu 24.04)は v0.x 系。
#          v1.0 が入る環境では ADI の v0.x タグをソース固定すること。
#  [上り TC] エンコードは AIT-DSN の BCH を参照（ccsds_tc.py に BCH/CLTU を実装）。
#     ref: NASA-AMMOS/AIT-DSN ait/dsn/bch/bch.py generateBCH()(CLTU 生成, encode 専用)
#          機側 BCH 復号 + CLTU デフレームは唯一の自作(CCSDS 231.0-B を参照、encode を逆に)。
# =============================================================================

FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
# gr-satellites のバージョン。変更時はこの ARG を更新する。
ARG GR_SATELLITES_REF=v5.9.0

# ── OS/ビルド依存 + GNU Radio 3.10(gr-fec / gr-soapy 込み)+ SoapySDR + libiio/ad9361 ──
# libsoapysdr-dev/soapysdr-tools は SoapyPlutoSDR/gr-soapy 用。
# libiio-dev/libad9361-dev は apt の v0.x（下記 RUN で版を表示して確認）。
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake git pkg-config ca-certificates \
        python3 python3-dev python3-pip pybind11-dev \
        gnuradio gnuradio-dev \
        libsoapysdr-dev soapysdr-tools \
        libiio-dev libad9361-dev \
        libboost-all-dev libgmp-dev \
    && rm -rf /var/lib/apt/lists/*

# libiio が v0.x であることを確認（v1.x が出たら ADI の v0.x タグをソースビルドに切替）。
# 根拠: libiio main=v1.0 は C API 非互換（libiio#586）。pyadi-iio/SoapyPluto は v0.x 前提。
RUN echo "libiio version:" && pkg-config --modversion libiio && \
    case "$(pkg-config --modversion libiio)" in \
      1.*) echo "WARNING: libiio v1.x detected — C API 非互換。v0.x をソース固定すること。" ;; \
      *)   echo "OK: libiio v0.x" ;; \
    esac

# gr-satellites の Python 依存（installation.rst L35-45）。
# Ubuntu 24.04 は PEP 668 のため --break-system-packages が要る。
RUN pip3 install --no-cache-dir --break-system-packages \
        "construct>=2.9" requests

# ── SoapyPlutoSDR（ソースビルド） ──
# ref: pothosware/SoapyPlutoSDR README（git clone → mkdir build → cmake .. → make → make install）
# ★再現性: 既定ブランチ追従だと日によって別物が入る（gr-satellites/cFS は pin 済なのにここだけ未 pin だった）。
#   下記は **現在検証に使われている HEAD そのもの** を固定したもの＝挙動は不変。bump は ARG を上げる。
ARG SOAPY_PLUTO_REF=fa4b7b00742b23bab9bdd4a12fb8bd3e50dff428
RUN git clone https://github.com/pothosware/SoapyPlutoSDR.git /tmp/SoapyPlutoSDR && \
    git -C /tmp/SoapyPlutoSDR checkout --detach "${SOAPY_PLUTO_REF}" && \
    cmake -S /tmp/SoapyPlutoSDR -B /tmp/SoapyPlutoSDR/build && \
    cmake --build /tmp/SoapyPlutoSDR/build -j"$(nproc)" && \
    cmake --install /tmp/SoapyPlutoSDR/build && ldconfig && \
    rm -rf /tmp/SoapyPlutoSDR

# ── gr-satellites v5.9.0（ソースビルド。C++ OOT なので GNU Radio 3.10 に対してコンパイル） ──
# ref: daniestevez/gr-satellites installation.rst（OOT ビルド: cmake / make install, pybind11 for 3.10）
RUN git clone --branch "${GR_SATELLITES_REF}" --depth 1 \
        https://github.com/daniestevez/gr-satellites.git /tmp/gr-satellites && \
    cmake -S /tmp/gr-satellites -B /tmp/gr-satellites/build -DCMAKE_BUILD_TYPE=Release && \
    cmake --build /tmp/gr-satellites/build -j"$(nproc)" && \
    cmake --install /tmp/gr-satellites/build && ldconfig && \
    rm -rf /tmp/gr-satellites

# ── gr-satellites の eager-import 依存（__init__.py が起動時に読む）─────────────
#   satellites/__init__.py は telemetry submitter 等を一括 import するため、その
#   module-level 外部依存が無いと `import satellites` が失敗する（ビルドのサニティも
#   実行時 flowgraph も動かない）。全 eager-import モジュールを機械走査した結果、
#   外部依存は websocket(→websocket-client) と zmq(→pyzmq) の2つのみ。
#   ref: daniestevez/gr-satellites python/__init__.py L58-59(bme_ws_submitter=websocket),
#        L73-74(csp_zmq_pub/sub=zmq)
#   置き場所メモ: C++ ビルド後・サニティ前に置くと、上のビルド層のキャッシュを保てる
#   （この行だけ変えても gr-satellites の再コンパイルが走らない）。
RUN pip3 install --no-cache-dir --break-system-packages websocket-client pyzmq

# ── ビルド時サニティ（必須ブロックが import できること） ──
#   fec: encode_ccsds_27_bb（TM 畳込みエンコード） / soapy: Pluto 入出力
#   satellites: encode_rs / ccsds_concatenated_deframer（TM RS）
RUN python3 - <<'PY'
from gnuradio import gr, fec, soapy          # gr-fec / gr-soapy
import satellites                            # gr-satellites (v5.9.0)
from satellites.components.deframers import ccsds_concatenated_deframer  # 下り TM RX
print("GNU Radio:", gr.version())
print("import OK: fec / soapy / satellites (ccsds_concatenated_deframer)")
PY

# ── アプリ（entrypoint + flowgraph + CCSDS TC codec）を配置 ──
# app/ の中身:
#   entrypoint.sh      : SDR_ROLE で ground/space の flowgraph を起動
#   sdr_ground.py      : 上り TC エンコード(BCH/CLTU) TX + 下り TM デコード RX
#   sdr_space.py       : 上り TC デコード(BCH/CLTU) RX + 下り TM エンコード TX
#   ccsds_tc.py        : BCH(63,56)/CLTU の encode(AIT-DSN 参照)・decode(自作) ← 参照コメント必須
COPY app/ /app/
RUN chmod +x /app/entrypoint.sh

# 実行時 env（entrypoint が読む。全て向け直し・RF 値・Pluto URI を外から与える）:
#   SDR_ROLE=ground|space   PLUTO_URI=ip:192.168.2.1 | usb:...
#   UP_FREQ / DOWN_FREQ（Hz, FDD）  BAUD  SAMP_RATE  SPS  DEVIATION
#   UDP_IN_PORT / UDP_OUT_HOST / UDP_OUT_PORT（Yamcs/cFS への配線）
#   DEBUG_DUMP_DIR（各段のバイト列 dump）  PLUTO_PREFLIGHT_STRICT=1（到達不可で中止）
#
# ── ★実行フラグ（Dockerfile に焼けない = run 時に必須）─────────────────────────
#   Pluto へ到達させるため、次のいずれかが必要:
#     ip:URI / network URI → --network host
#     usb: バックエンド     → --device=/dev/bus/usb
#   さらに GNU Radio 実行には --ipc=host（or --shm-size=256m）が必須級:
#     Docker 既定 /dev/shm(64MB) だと vmcircbuf が破綻しフローグラフが即 done する。
#   TX_GAIN は Soapy[0..89]、30dB パッド越しでは 80 程度（低いと復調できない）。
#   例（Ground。Yamcs と同居なら UDP_OUT_HOST=127.0.0.1）:
#     docker run --rm --ipc=host --network host \
#       -e SDR_ROLE=ground -e PLUTO_URI=ip:192.168.2.1 -e TX_GAIN=80 \
#       -e UP_FREQ=436000000 -e DOWN_FREQ=435000000 -e BAUD=9600 -e SAMP_RATE=1000000 \
#       -e UDP_IN_PORT=1234 -e UDP_OUT_HOST=127.0.0.1 -e UDP_OUT_PORT=2234 \
#       sdr-host
#   例（Space。cFS 1GB Pi の IP を UDP_OUT_HOST に）:
#     docker run --rm --ipc=host --network host \
#       -e SDR_ROLE=space -e PLUTO_URI=ip:192.168.2.1 -e TX_GAIN=80 \
#       -e UP_FREQ=436000000 -e DOWN_FREQ=435000000 -e BAUD=9600 -e SAMP_RATE=1000000 \
#       -e UDP_IN_PORT=2234 -e UDP_OUT_HOST=192.168.50.16 -e UDP_OUT_PORT=1234 \
#       sdr-host
ENTRYPOINT ["/app/entrypoint.sh"]
