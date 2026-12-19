#!/usr/bin/env bash
# =============================================================================
# SDR コンテナ entrypoint — SDR_ROLE で ground/space の flowgraph を起動する。
# ground/space は符号化チェーンが非対称（CCSDS の上り TC と下り TM が別方式のため）:
#   ground : 上り TC エンコード(BCH/CLTU) TX  +  下り TM デコード(RS/畳込み) RX
#   space  : 上り TC デコード(BCH/CLTU) RX     +  下り TM エンコード(RS/畳込み) TX
# 設定は全て env で外から与える（向け直し・RF 値・Pluto URI をイメージに焼かない）。
# flowgraph 本体: sdr_ground.py / sdr_space.py / ccsds_phy.py / ccsds_tc.py。
# =============================================================================
set -euo pipefail

# ── 必須/既定の env ───────────────────────────────────────────────────────────
SDR_ROLE="${SDR_ROLE:?SDR_ROLE=ground|space を指定してください}"
PLUTO_URI="${PLUTO_URI:-ip:192.168.2.1}"      # Pluto 到達 URI（USB-Ether gadget 既定 / usb: も可）

# FDD 周波数（Hz）。上り/下りは別周波（共有バス上で自機 RX の desense を避けるため）。
UP_FREQ="${UP_FREQ:?UP_FREQ(Hz) を指定してください}"        # 上り TC 中心周波数
DOWN_FREQ="${DOWN_FREQ:?DOWN_FREQ(Hz) を指定してください}"    # 下り TM 中心周波数

# 変調/レート（既存 GMSK パイプラインの値に合わせる。ground/space で厳密一致）。
SAMP_RATE="${SAMP_RATE:-1000000}"
BAUD="${BAUD:-9600}"
SPS="${SPS:-}"                                # 未指定なら flowgraph が SAMP_RATE/BAUD から算出
DEVIATION="${DEVIATION:-}"                    # GMSK 偏移（未指定なら flowgraph 既定）

# UDP 配線（Stage 1 §4 のエンドポイント地図。ポートは 1234/2234 不変）。
#   ground: TC-in(Yamcs tc-out 受け) :1234 / TM-out(→Yamcs tm-in) host:2234
#   space : TC-out(→cFS ci_lab) host:1234 / TM-in(cFS to_lab 受け) :2234
UDP_IN_PORT="${UDP_IN_PORT:?UDP_IN_PORT を指定してください}"      # このロールが待受する UDP
UDP_OUT_HOST="${UDP_OUT_HOST:?UDP_OUT_HOST を指定してください}"   # デフレーム後の出力先
UDP_OUT_PORT="${UDP_OUT_PORT:?UDP_OUT_PORT を指定してください}"

# CCSDS 符号化パラメータ（ground/space で一致。RX の ccsds_concatenated_deframer と TX を揃える）。
RS_BASIS="${RS_BASIS:-dual}"                  # conventional|dual（CCSDS 既定=dual）
# TM framing（RS 情報長 × インタリーブ）。ground/space で厳密一致。
#   制約(gr-satellites): TM_FRAME_SIZE % RS_INTERLEAVE == 0 かつ TM_FRAME_SIZE/RS_INTERLEAVE ≤ 223。
#   既定 669/3(=3×223, full-codeword)。496B の CFDP Space Packet を 1 フレームに収める最小構成。
#   ★flowgraph 側の既定と一致させてある（片方の -e 付け忘れでも両機が同値になるように）。
RS_INTERLEAVE="${RS_INTERLEAVE:-3}"
TM_FRAME_SIZE="${TM_FRAME_SIZE:-669}"
SYNCWORD_THRESHOLD="${SYNCWORD_THRESHOLD:-4}" # ASM 相関の許容ビット誤り

# ── デバッグ（各符号化段の中間ダンプを見られるようにする） ──
# GR_LOG_LEVEL: gnuradio のログ閾値。DEBUG_DUMP_DIR があれば各段のバイト列をファイル出力。
export GR_LOG_LEVEL="${GR_LOG_LEVEL:-info}"
DEBUG_DUMP_DIR="${DEBUG_DUMP_DIR:-}"          # 例: /app/debug（RS後/randomize後/ASM後/conv後 を dump）
if [ -n "${DEBUG_DUMP_DIR}" ]; then mkdir -p "${DEBUG_DUMP_DIR}"; fi

echo "==================== SDR entrypoint ===================="
echo " role=${SDR_ROLE}  pluto=${PLUTO_URI}"
echo " UP_FREQ=${UP_FREQ}  DOWN_FREQ=${DOWN_FREQ}  samp=${SAMP_RATE} baud=${BAUD}"
echo " udp_in=:${UDP_IN_PORT}  udp_out=${UDP_OUT_HOST}:${UDP_OUT_PORT}"
echo " rs_basis=${RS_BASIS} interleave=${RS_INTERLEAVE} frame_size=${TM_FRAME_SIZE} sync_thr=${SYNCWORD_THRESHOLD}"
echo " gr_log=${GR_LOG_LEVEL}  debug_dump=${DEBUG_DUMP_DIR:-<off>}"
echo "======================================================="

export UP_FREQ DOWN_FREQ SAMP_RATE BAUD SPS DEVIATION PLUTO_URI \
       UDP_IN_PORT UDP_OUT_HOST UDP_OUT_PORT \
       RS_BASIS RS_INTERLEAVE TM_FRAME_SIZE SYNCWORD_THRESHOLD DEBUG_DUMP_DIR

# ── Pluto 到達プリフライト（flowgraph 起動前に確認） ──
# 到達できなければ普通は --network host / --device の付け忘れか、Pluto の電源/URI 誤り。
# PLUTO_PREFLIGHT_STRICT=1 で到達不可時に起動を中止する（既定は警告のみで続行）。
echo "==== Pluto pre-flight (uri=${PLUTO_URI}) ===="
pluto_ok=0
if command -v SoapySDRUtil >/dev/null 2>&1; then
  if SoapySDRUtil --probe="driver=plutosdr,uri=${PLUTO_URI}" >/dev/null 2>&1; then
    echo "  SoapySDRUtil: plutosdr(${PLUTO_URI}) 到達 OK"; pluto_ok=1
  else
    echo "  ⚠ SoapySDRUtil: plutosdr(${PLUTO_URI}) に到達できない"
  fi
fi
# iio_info があれば併用（libiio-utils。無くても可）
if command -v iio_info >/dev/null 2>&1; then
  iio_info -u "${PLUTO_URI}" >/dev/null 2>&1 && echo "  iio_info: 到達 OK" || echo "  ⚠ iio_info: 到達不可"
fi
if [ "${pluto_ok}" -ne 1 ]; then
  echo "  → 確認: (a) docker run --network host（ip:URI 用）か --device=/dev/bus/usb（usb: 用）,"
  echo "          (b) Pluto の電源/接続, (c) PLUTO_URI（ip:192.168.2.1 / usb: 等）"
  if [ "${PLUTO_PREFLIGHT_STRICT:-0}" = "1" ]; then
    echo "  PLUTO_PREFLIGHT_STRICT=1 のため起動中止。" >&2; exit 3
  fi
  echo "  （続行します。RF が出ない場合はまずここを疑う）"
fi
echo "============================================="

# ── ロール振り分け（flowgraph は os.environ を読む） ──
case "${SDR_ROLE}" in
  ground)
    # TX=上り TC(BCH/CLTU @ UP_FREQ) / RX=下り TM(RS+畳込み @ DOWN_FREQ)
    exec python3 /app/sdr_ground.py
    ;;
  space)
    # RX=上り TC(BCH/CLTU @ UP_FREQ) / TX=下り TM(RS+畳込み @ DOWN_FREQ)
    exec python3 /app/sdr_space.py
    ;;
  *)
    echo "ERROR: SDR_ROLE は ground か space。指定=${SDR_ROLE}" >&2
    exit 2
    ;;
esac
