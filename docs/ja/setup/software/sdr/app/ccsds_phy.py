#!/usr/bin/env python3
# =============================================================================
# ccsds_phy.py — SDR flowgraph 共有: CCSDS TM/TC の PHY 構成部品(GNU Radio 3.10)
#
# ★重要: この flowgraph 群(ccsds_phy.py / sdr_ground.py / sdr_space.py)は
#   GNU Radio 実機で検証済み。変更時は installed GNU Radio 3.10 / gr-satellites 5.9.0 で
#   BENCH-VERIFY を実施すること。BCH/CLTU の ccsds_tc.py は単体テスト済み
#   (100k ベクタで AIT-DSN と一致)。
#
# ── 参照(署名は実ソースで確認済) ─────────────────────────────────────────────
#  gr-satellites fsk_demodulator(baudrate, samp_rate, iq, deviation=None, dump_path=None, ...)
#    ref: daniestevez/gr-satellites python/components/demodulators/fsk_demodulator.py L42
#  gr-satellites ccsds_concatenated_deframer(frame_size, precoding=None, rs_en=True,
#    rs_basis='dual', rs_interleaving=1, scrambler='CCSDS', convolutional='CCSDS',
#    syncword_threshold=None)  ← RS+畳込み+descramble+ASM(0x1ACFFC1D) を一括
#    ref: .../deframers/ccsds_concatenated_deframer.py L41 / ccsds_rs_deframer.py L20,L41-72
#  gr-satellites encode_rs.make(dual_basis, interleave)  [CCSDS モード]
#    ref: daniestevez/gr-satellites include/satellites/encode_rs.h L36
#  gr-fec encode_ccsds_27_bb.make()  [rate 1/2, K=7 CCSDS 畳込み = Phil Karn/KA9Q]
#    ref: gnuradio gr-fec/include/gnuradio/fec/encode_ccsds_27_bb.h L20,L43
#  ccsds_tc.py: 上り TC の BCH(63,56)+CLTU(この repo, テスト済)
# =============================================================================
from __future__ import annotations
import os
import collections
import threading
import time
import numpy as np
import pmt

from gnuradio import gr, blocks, digital, fec

# socket_pdu は GNU Radio 3.10 で gr-blocks → gr-network へ移動（blocks 版は deprecation 警告）。
# 検証: 実行時警告 "socket_pdu has moved to gr-network"、gr-network/.../socket_pdu.h の make(type,...)。
try:
    from gnuradio import network as _grnet
    _socket_pdu = _grnet.socket_pdu
except (ImportError, AttributeError):
    _socket_pdu = blocks.socket_pdu   # 旧 gr-blocks（警告は出るが動作）

# gr-satellites（受信イディオム。実績あり）
from satellites.components.demodulators import fsk_demodulator
from satellites.components.deframers import ccsds_concatenated_deframer

import ccsds_tc  # テスト済みの BCH/CLTU コーデック

# CCSDS TM 同期・チャネル符号化の既知定数（131.0-B / gr-satellites RX と一致させる値）
ASM_TM = bytes([0x1A, 0xCF, 0xFC, 0x1D])          # Attached Sync Marker（gr-satellites _syncword と一致）

# ── TM 転送フレーム framing（RS 情報長 × インタリーブ）───────────────────────────
# gr-satellites v5.9.0(commit f663ee4)の実ソースで確定した契約:
#   ・deframer 収集長 = frame_size + 32×interleave（ccsds_rs_deframer.py L70）
#   ・encode_rs/decode_rs は rs_kk=size/interleave をメッセージ長から算出＝shortened codeword 対応
#     （encode_rs_impl.cc L215 / decode_rs_impl.cc L130）。制約は「size%interleave==0 かつ
#      size/interleave≤223」（encode L207,L217 / decode L122,L131）。
#   ・固定長フレームのため TX/RX で frame_size・interleave が同一である必要（両ホスト env を揃える）。
# 既定 I=3 / frame_size=669(=3×223, full-codeword)。496B の CFDP Space Packet を 1 フレームに収める
# 最小の full-codeword 構成。env(TM_FRAME_SIZE / RS_INTERLEAVE)で上書き可。
def _framing_env(name, default):
    v = os.environ.get(name)
    if v is None or v.strip() == "":
        return default
    return int(v)

TM_FRAME_SIZE    = _framing_env("TM_FRAME_SIZE", 669)   # RS 情報長（parity 除く）。RX 収集長=+32×I
TM_RS_INTERLEAVE = _framing_env("RS_INTERLEAVE", 3)     # RS インタリーブ深度


def validate_tm_framing(frame_size=None, interleave=None):
    """TM framing の整合を起動時に検査（不一致は無言の復号失敗でなく即エラーにする）。
    条件（gr-satellites encode_rs/decode_rs の契約）:
      ・frame_size % interleave == 0        （インタリーブが情報長を割り切る）
      ・1 <= frame_size // interleave <= 223 （コードワード当たり情報 ≤223、shortened 可）
    ※ TX/RX で frame_size・interleave が同値であることは別途（両ホストの env を揃える）。
    戻り値: (frame_size, interleave, coded_len)  coded_len=frame_size+32×interleave（RX 収集長）。
    """
    fs = TM_FRAME_SIZE if frame_size is None else int(frame_size)
    il = TM_RS_INTERLEAVE if interleave is None else int(interleave)
    if il <= 0:
        raise SystemExit(f"TM framing invalid: interleave={il} (>0 required)")
    if fs % il != 0:
        raise SystemExit(
            f"TM framing invalid: frame_size={fs} not divisible by interleave={il} "
            f"(encode_rs requires size % interleave == 0)")
    rs_kk = fs // il
    if not (1 <= rs_kk <= 223):
        raise SystemExit(
            f"TM framing invalid: per-codeword info = frame_size/interleave = {rs_kk} "
            f"(must be 1..223 for RS(255,223))")
    return fs, il, fs + 32 * il


# ----------------------------------------------------------------------------
# TC コーデックを GNU Radio メッセージブロックに包む（ccsds_tc.py を呼ぶだけ）
# ----------------------------------------------------------------------------
class tc_encoder(gr.basic_block):
    """PDU(TC 転送フレーム) -> PDU(送信バイト列)。
    CCSDS 231.0-B の Acquisition Sequence（交互ビット 0x55...）を CLTU の前後に付けて
    受信機の初期シンボル同期を確実にする（無音からの単発 CLTU は同期取り逃すため）。
    ref: CCSDS 231.0-B §7.2.2（Acquisition Sequence=交互'1''0'、推奨最小16オクテット）。
    repeat 回だけ CLTU を繰り返して単発コマンドの取りこぼしを補償（PLOP の systematic
    retransmission に相当）。全体: [preamble][CLTU][idle] を repeat 回連結。
    """
    def __init__(self, dump_dir=None, preamble_octets=0, idle_octets=8, repeat=5):
        gr.basic_block.__init__(self, "tc_encoder", in_sig=[], out_sig=[])
        self._dump = dump_dir
        self._n = 0
        # ★実機知見: 長い 0x55(0101)プリアンブルは fsk のクロック復元を誤ロックさせ本体を壊す。
        #   よって既定 preamble=0。単発コマンドの信頼性は repeat（複数回送信）+ 畳込み符号で担保。
        self._pre = bytes([0x55]) * max(0, preamble_octets)   # 交互 01010101...（既定0=無し）
        self._idle = bytes([0x55]) * max(0, idle_octets)
        self._rep = max(1, repeat)
        self._scramble = tc_scramble_enabled()
        if self._scramble:
            gr.log.info("[tc_encoder] TC_SCRAMBLE=1: 転送フレームを PN で撹拌（IVゼロ列対策）")
        self.message_port_register_in(pmt.intern("in"))
        self.message_port_register_out(pmt.intern("out"))
        self.set_msg_handler(pmt.intern("in"), self._handle)

    def _handle(self, msg):
        frame = bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        if self._scramble:
            # ★先に 7B 境界まで 0x55 で詰めてから撹拌する。
            #   後で cltu_encode が足す fill は撹拌されないため、RX で一括デスクランブルすると
            #   fill だけ壊れる（フレーム本体は無傷だが不整合）。ここで詰めておけば完全対称になる。
            rem = (-len(frame)) % ccsds_tc.BCH_INFO_BYTES
            if rem:
                frame = frame + bytes([ccsds_tc.BCH_FILL]) * rem
            frame = tc_scramble(frame)             # ゼロ列を潰してビット遷移を保証（上の説明参照）
        cltu = ccsds_tc.cltu_encode(frame)         # start(EB90)+BCH ブロック列+tail(C5..79)
        # 各 CLTU の前に preamble、後に idle。それを repeat 回連結（各回で受信機が再同期できる）。
        tx = (self._pre + cltu + self._idle) * self._rep
        if self._dump:
            _dump_bytes(self._dump, f"tc_tx_{self._n:06d}_frame", frame)
            _dump_bytes(self._dump, f"tc_tx_{self._n:06d}_cltu", cltu)   # CLTU 単体（プリアンブル無し）
            self._n += 1
        out = pmt.cons(pmt.PMT_NIL, pmt.init_u8vector(len(tx), list(tx)))
        self.message_port_pub(pmt.intern("out"), out)


class tc_decoder(gr.basic_block):
    """PDU(CLTU バイト列) -> PDU(TC 転送フレーム)。ccsds_tc.cltu_decode を使用（自作の復号）。"""
    def __init__(self, correct=False, dump_dir=None):
        gr.basic_block.__init__(self, "tc_decoder", in_sig=[], out_sig=[])
        self._correct = correct
        self._dump = dump_dir
        self._n = 0
        self._scramble = tc_scramble_enabled()
        self._len_warned = False
        self.message_port_register_in(pmt.intern("in"))
        self.message_port_register_out(pmt.intern("out"))
        self.set_msg_handler(pmt.intern("in"), self._handle)

    def _handle(self, msg):
        cltu = bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        info, stats = ccsds_tc.cltu_decode(cltu, correct=self._correct)
        if self._scramble:
            info = tc_scramble(info)               # 加法なので同じ関数で復元
        # ★CLTU は 7B 境界まで 0x55 で詰められるので、復号結果は実フレームより長い（59B→63B）。
        #   TC 転送フレーム一次ヘッダ(5B)の bytes[2..3] 下位10bit が「フレーム長-1」なので、
        #   そこで切り詰めてから渡す。これをしないと CryptoLib が
        #   CRYPTO_LIB_ERR_TC_FRAME_LENGTH_MISMATCH で全フレームを拒否する（実機で確認）。
        #   ref: CCSDS 232.0-B TC Transfer Frame Primary Header, Frame Length field。
        if len(info) >= 5:
            flen = (((info[2] & 0x03) << 8) | info[3]) + 1
            if 5 <= flen <= len(info):
                info = info[:flen]
            elif not self._len_warned:
                # ★平文運用（SDLS OFF）では payload は CCSDS Space Packet であり、
                #   ここに TC 転送フレームの長さフィールドは無い。毎フレーム警告すると
                #   ログが埋まって本当の異常を隠すので、初回だけ info で知らせる。
                self._len_warned = True
                gr.log.info(f"[tc_decoder] 長さフィールドが TC 転送フレームとして不整合 "
                            f"(宣言{flen}/受信{len(info)}) → 切り詰めずに渡す。"
                            f"平文運用ならこれが正常（以降は抑止）")
        gr.log.info(f"[tc_decoder] blocks={stats['blocks']} bad={stats['bad_blocks']} "
                    f"corrected={stats['corrected']} tail={stats['tail_found']}")
        if not stats["start_found"] or stats["bad_blocks"] > 0:
            return                                  # 破損 CLTU は落とす（下位が length で剥離）
        if self._dump:
            _dump_bytes(self._dump, f"tc_rx_{self._n:06d}_frame", info)
            self._n += 1
        out = pmt.cons(pmt.PMT_NIL, pmt.init_u8vector(len(info), list(info)))
        self.message_port_pub(pmt.intern("out"), out)


# ----------------------------------------------------------------------------
# 上り TC-RX の CLTU 収集（唯一の自作部分）
#   0/1 ビットストリーム(binary_slicer 出力)を 1bit ずつ 16bit シフトレジスタに入れ、
#   CLTU 開始語 EB90（と反転）をハミング距離 sync_thr 以内で探索。見つかったら以降を
#   （反転検出時は反転して）8bit 毎にバイト化し、tail(C5..79)まで集めて CLTU を PDU 化。
#   ★correlate_access_code_tag_bb には依存しない（実機で当たらなかったため自作探索に変更）。
#   ★極性は EB90/~EB90 の両方を探索して自動対応（TC_INVERT 不要）。
#   このロジックは波形解析で EB90 16/16 一致を実証した MSB-first 探索そのもの。
#   後段は tc_decoder(ccsds_tc.cltu_decode, テスト済)。
# ----------------------------------------------------------------------------
class cltu_collector(gr.sync_block):
    def __init__(self, sync_thr=0, max_bytes=256, dump_dir=None, dump_prefix=""):
        gr.sync_block.__init__(self, "cltu_collector", in_sig=[np.uint8], out_sig=[])
        self.message_port_register_out(pmt.intern("out"))
        self._thr = sync_thr            # EB90 検出の許容誤りビット数（既定0=完全一致）
        #  ★重要: thr を上げる/max_bytes を大きくすると、ノイズ中の偽 EB90 検出で収集が
        #    長時間居座り、本物 EB90 を収集バッファに飲み込んで取り逃す（実機相当ノイズで検証）。
        #    EB90 は波形上 16/16 で存在するので thr=0 で確実に当たり、偽検出も激減する。
        self._max = max_bytes           # 既定256=TC コマンドの CLTU を十分カバーしつつ偽収集を即破棄
        self._dump = dump_dir
        self._pfx = dump_prefix         # 2系統(位相)で dump ファイル名を分ける
        self._n = 0
        self._sr = 0                    # 16bit シフトレジスタ（開始語探索）
        self._collecting = False
        self._invert = False
        self._bitcnt = 0
        self._cur = 0
        self._buf = bytearray()
        self._start = ccsds_tc.CLTU_START
        self._tail = ccsds_tc.CLTU_TAIL
        self._eb90 = 0xEB90
        self._c_start = 0               # 診断: 収集開始・破棄・emit の回数
        self._c_drop = 0
        self._c_emit = 0
        self._c_bchdrop = 0             # うち BCH 早期棄却の件数
        self._c_swallow = 0             # 収集中に到来した開始語の数（＝旧実装が飲んでいた本物）
        self._c_resync = 0              # うち取り直した数
        self._validated = False         # 現在の収集が BCH 検査を通ったか
        self._resync = os.environ.get("TC_RESYNC", "1") == "1" 
        # 先頭ブロックの BCH 検査で偽同期を即捨てる。既定 ON。TC_BCH_SYNC=0 で旧挙動。
        self._bch_sync = os.environ.get("TC_BCH_SYNC", "1") == "1"
        # ★診断用: 棄却した収集も保存する。BCH 早期棄却を入れると偽収集が dump されなくなり、
        #   「本物が届いているか」をオフライン解析する材料まで消える（実機で発生）。
        #   TC_DUMP_REJECTS=N で先頭 N 件だけ tc_rej_* として残す（既定 0=保存しない）。
        self._rej_max = int(os.environ.get("TC_DUMP_REJECTS", "0") or 0)
        self._rej_n = 0
        self._processed = 0

    @staticmethod
    def _ham(a, b):
        return bin((a ^ b) & 0xFFFF).count("1")

    def _dump_reject(self, why):
        if not self._dump or self._rej_n >= self._rej_max or len(self._buf) < 8:
            return
        _dump_bytes(self._dump, f"tc_rej_{self._pfx}{self._rej_n:06d}_{why}",
                    self._start + bytes(self._buf))
        self._rej_n += 1

    def _emit(self):
        full = self._start + bytes(self._buf)          # cltu_decode は先頭 EB90 を探すので付与
        self._c_emit += 1
        if self._dump:
            _dump_bytes(self._dump, f"tc_rx_{self._pfx}{self._n:06d}_cltu", full)
            self._n += 1
        self.message_port_pub(pmt.intern("out"),
                              pmt.cons(pmt.PMT_NIL, pmt.init_u8vector(len(full), list(full))))

    def work(self, input_items, output_items):
        inb = input_items[0]
        tl = len(self._tail)
        for v in inb:
            bit = int(v) & 1
            if not self._collecting:
                self._sr = ((self._sr << 1) | bit) & 0xFFFF
                d0 = self._ham(self._sr, self._eb90)
                d1 = self._ham(self._sr, (~self._eb90) & 0xFFFF)
                if d0 <= self._thr or d1 <= self._thr:
                    self._collecting = True
                    self._invert = (d1 <= self._thr and d0 > self._thr)   # 反転で当たった場合
                    self._bitcnt, self._cur, self._buf = 0, 0, bytearray()
                    self._validated = False
                    self._c_start += 1
            else:
                # ★収集中も開始語の探索を続ける（診断＋再同期）。
                #   旧実装は収集中に探索を完全停止していたため、収集中に到来した
                #   **本物の EB90 を黙ってデータとして飲み込んでいた**。まず何回飲んだかを数える。
                self._sr = ((self._sr << 1) | bit) & 0xFFFF
                if (self._ham(self._sr, self._eb90) <= self._thr
                        or self._ham(self._sr, (~self._eb90) & 0xFFFF) <= self._thr):
                    self._c_swallow += 1
                    # まだ BCH で正当性を確認できていない収集なら、そちらを捨てて
                    # この開始語から取り直す（検証済みの収集は中断しない）。
                    if self._resync and not self._validated:
                        self._invert = (self._ham(self._sr, self._eb90) > self._thr)
                        self._bitcnt, self._cur, self._buf = 0, 0, bytearray()
                        self._validated = False
                        self._c_start += 1
                        self._c_resync += 1
                        continue
                b = bit ^ (1 if self._invert else 0)
                self._cur = ((self._cur << 1) | b) & 0xFF
                self._bitcnt += 1
                if self._bitcnt == 8:                   # MSB-first でバイト化
                    self._buf.append(self._cur)
                    self._cur, self._bitcnt = 0, 0
                    # ★偽同期の早期棄却（TC_BCH_SYNC=1, 既定ON）
                    #   CCSDS 231.0-B は 8B コードブロック毎に BCH(63,56) パリティを持たせている。
                    #   これは「壊れたブロックを即棄却する」ための仕組みなので、CLTU 全体を
                    #   集め終わってから tc_decoder で見るのでは遅い。先頭 1 ブロック(8B)を
                    #   その場で検査すれば、偽スタートの 255/256 をここで捨てられる。
                    #   居座り窓: max_bytes(257B) → 8B ＝ 32 分の 1。TC_MAXB に依存しない。
                    if self._bch_sync and len(self._buf) == 8:
                        _, ok = ccsds_tc.bch_check_block(bytes(self._buf), correct=False)
                        if not ok:
                            self._dump_reject("bch")
                            self._collecting, self._sr = False, 0
                            self._c_drop += 1
                            self._c_bchdrop += 1
                            continue
                        self._validated = True
                    # ★tail は 8B 境界にしか来ない（CLTU = 開始語 + 8B×n + tail 8B）。
                    #   境界を見ないと、偽収集の途中でたまたま tail 列に一致した位置で
                    #   emit してしまい、cltu_decode 側では tail=False の壊れた PDU になる
                    #   （実機ログの blocks=16/26/31 tail=False がこれ）。
                    if (len(self._buf) >= tl and len(self._buf) % 8 == 0
                            and bytes(self._buf[-tl:]) == self._tail):
                        self._emit()
                        self._collecting, self._sr = False, 0
                    elif len(self._buf) > self._max:    # tail 見つからず → 破棄
                        self._dump_reject("nomax")
                        self._collecting, self._sr = False, 0
                        self._c_drop += 1
        # 診断: 一定ビットごとに収集開始/破棄/emit 回数を出す（無音時の切り分け用）
        self._processed += len(inb)
        if self._processed >= 2_000_000:
            self._processed = 0
            gr.log.info(f"[cltu_collector] starts={self._c_start} drops={self._c_drop} "
                        f"(bch={self._c_bchdrop}) emits={self._c_emit} "
                        f"swallowed={self._c_swallow} resync={self._c_resync} "
                        f"(thr={self._thr} max={self._max} "
                        f"bch_sync={int(self._bch_sync)} resync={int(self._resync)})")
        return len(inb)


# ----------------------------------------------------------------------------
# CCSDS TM ランダマイザ（131.0-B）。ASM は対象外。
#   RX の gr-satellites ccsds_descrambler は additive_scrambler_bb(0xA9, 0xFF, 7, bits_per_byte=1)
#   （ccsds_descrambler.py L34-36）。加法スクランブラは対称なので TX も同一系列を使う。
#   ここは GNU Radio digital::lfsr(mask=0xA9, seed=0xFF, reg_len=7)（lfsr.h L101-114）を再現。
#   検証: 生成系列 ff 48 0e c0 9a 0d 70 bc ... が CCSDS 131.0-B と一致（サンドボックス確認済）。
# ----------------------------------------------------------------------------
def _ccsds_tm_randomizer_bytes(nbytes: int) -> bytes:
    mask, seed, reg_len = 0xA9, 0xFF, 7        # gr-satellites descrambler と同一
    reg = seed
    bits = []
    for _ in range(nbytes * 8):
        output = reg & 1                       # lfsr.next_bit(): 出力=LSB
        newbit = bin(reg & mask).count("1") & 1  # __builtin_parity(reg & mask)
        reg = (reg >> 1) | (newbit << reg_len)
        bits.append(output)
    out = bytearray()                          # MSB-first でバイト化（RX の unpacked_to_packed MSB と整合）
    for i in range(0, len(bits), 8):
        b = 0
        for j in range(8):
            b = (b << 1) | bits[i + j]
        out.append(b)
    return bytes(out)


def tc_scramble(data: bytes) -> bytes:
    """TC 転送フレームを PN 系列で XOR（加法＝符号/復号 対称）。

    ★必要な理由:
      SDLS の IV は 0 から始まるカウンタなので、フレーム 7〜18 バイト目が **11 バイト連続ゼロ**
      になる。地上 TX の `fec.encode_ccsds_27_bb()` は非反転なので、ゼロ入力は
      **ゼロ出力＝ビット遷移ゼロ**（実測: 512bit 入力で遷移 0・最長同一連続 512）。
      GMSK が約 18ms の無変調キャリアを出すため、受信側 M&M クロック復元が失調する。
      実機の誤り位置分布は **98% が「先頭1ブロックの直後」= このゼロ列**で、決定的だった。
      平文 TC には IV が無いのでこの問題は起きず、SDLS 導入で初めて顕在化した。

    ★系列について:
      CCSDS 231.0-B は TC 用に別の生成多項式を規定しているが、ここでは本 repo で
      既に CCSDS 131.0-B と一致を検証済みの TM 系列（mask=0xA9/seed=0xFF/7bit）を流用する。
      加法スクランブラなので **TX/RX が同じ系列を使えば整合**し、目的（遷移の保証）は達成できる。
      規格厳密にするなら `_ccsds_tm_randomizer_bytes` を TC 用多項式に差し替えるだけでよい。
      ※ TX/RX の双方を同時に更新すること（片側だけだと全フレーム不一致になる）。
    """
    pn = _ccsds_tm_randomizer_bytes(len(data))
    return bytes(a ^ b for a, b in zip(data, pn))


def tc_scramble_enabled() -> bool:
    return os.environ.get("TC_SCRAMBLE", "1") == "1"


def _pn_next_byte(lfsr):
    """CCSDS TM ランダマイザ PN の次の1バイト（LSB出力・MSB-first 詰め, mask=0xA9/seed=0xFF/7bit）。
    tm_continuous_framer._fill_byte / tm_preroll_prepend で共有。戻り値=(byte, 更新後 lfsr)。"""
    b = 0
    for _ in range(8):
        out = lfsr & 1
        newbit = bin(lfsr & 0xA9).count("1") & 1
        lfsr = (lfsr >> 1) | (newbit << 7)
        b = (b << 1) | out
    return b & 0xFF, lfsr


class tm_randomize(gr.basic_block):
    """PDU バイト列を CCSDS TM 系列で XOR（加法=符号復号対称）。
    系列は gr-satellites ccsds_descrambler(additive_scrambler_bb 0xA9/0xFF/7)と一致（検証済）。
    """
    def __init__(self):
        gr.basic_block.__init__(self, "tm_randomize", in_sig=[], out_sig=[])
        self.message_port_register_in(pmt.intern("in"))
        self.message_port_register_out(pmt.intern("out"))
        self.set_msg_handler(pmt.intern("in"), self._handle)

    def _handle(self, msg):
        data = bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        seq = _ccsds_tm_randomizer_bytes(len(data))
        rnd = bytes(a ^ b for a, b in zip(data, seq))
        self.message_port_pub(pmt.intern("out"),
                              pmt.cons(pmt.PMT_NIL, pmt.init_u8vector(len(rnd), list(rnd))))


# ----------------------------------------------------------------------------
# TM フレーム固定長化（pad / de-pad）
#   RX deframer は固定 packlen(=frame_size+32×I)を収集するため、TX 側は全 Space Packet を
#   frame_size ちょうどに pad してから encode_rs へ渡す（encode_rs は size%I==0 かつ size≤I×223 が必須）。
#   RX 側は deframer 出力(frame_size)から CCSDS Space Packet 長で元パケットを復元する（fill 剥離）。
#   これで「可変長 Space Packet を固定長フレームで透過」できる（Stage1 は 1 packet/frame）。
# ----------------------------------------------------------------------------
class tm_pad_frame(gr.basic_block):
    """PDU(Space Packet) -> PDU(frame_size 固定長)。< は fill で埋め、> は破棄、== は素通し。"""
    def __init__(self, frame_size, fill=0x00, dump_dir=None):
        gr.basic_block.__init__(self, "tm_pad_frame", in_sig=[], out_sig=[])
        self._fs = int(frame_size)
        self._fill = int(fill) & 0xFF
        self._dump = dump_dir
        self._n = 0
        self._c_drop = 0
        self.message_port_register_in(pmt.intern("in"))
        self.message_port_register_out(pmt.intern("out"))
        self.set_msg_handler(pmt.intern("in"), self._handle)

    def _handle(self, msg):
        data = bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        if len(data) > self._fs:
            self._c_drop += 1
            gr.log.error(f"[tm_pad_frame] packet {len(data)}B > frame_size {self._fs}B: dropped "
                         f"(1 packet/frame; drops={self._c_drop})")
            return
        if len(data) < self._fs:
            data = data + bytes([self._fill]) * (self._fs - len(data))
        if self._dump:
            _dump_bytes(self._dump, f"tm_tx_{self._n:06d}_padded", data)
            self._n += 1
        self.message_port_pub(pmt.intern("out"),
                              pmt.cons(pmt.PMT_NIL, pmt.init_u8vector(len(data), list(data))))


class tm_depad_frame(gr.basic_block):
    """PDU(frame_size = Space Packet + fill) -> PDU(元 Space Packet)。CCSDS 主ヘッダ長で fill を剥離。
    Packet Data Length = byte4-5（=データフィールド長-1）→ 総長 = value + 1 + 6(主ヘッダ)。
    ref: CCSDS 133.0-B(-2) §4.1.3.5.3。RS 通過後なのでヘッダは健全前提だが、越える場合はクランプ+警告。
    """
    def __init__(self, dump_dir=None):
        gr.basic_block.__init__(self, "tm_depad_frame", in_sig=[], out_sig=[])
        self._dump = dump_dir
        self._n = 0
        self._c_bad = 0
        self.message_port_register_in(pmt.intern("in"))
        self.message_port_register_out(pmt.intern("out"))
        self.set_msg_handler(pmt.intern("in"), self._handle)

    def _handle(self, msg):
        frame = bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        if len(frame) < 6:
            self._c_bad += 1
            gr.log.error(f"[tm_depad_frame] frame {len(frame)}B < 6B CCSDS header: dropped "
                         f"(bad={self._c_bad})")
            return
        data_len = (frame[4] << 8) | frame[5]      # CCSDS Packet Data Length（=データ長-1）
        total = data_len + 1 + 6                    # データフィールド + 主ヘッダ6B
        if total > len(frame):
            self._c_bad += 1
            gr.log.warn(f"[tm_depad_frame] parsed total {total}B > frame {len(frame)}B: "
                        f"clamped to frame (bad={self._c_bad})")
            total = len(frame)
        pkt = frame[:total]
        if self._dump:
            _dump_bytes(self._dump, f"tm_rx_{self._n:06d}_depad", pkt)
            self._n += 1
        self.message_port_pub(pmt.intern("out"),
                              pmt.cons(pmt.PMT_NIL, pmt.init_u8vector(len(pkt), list(pkt))))


# ----------------------------------------------------------------------------
# 受信(TM 下り): complex -> fsk_demod -> ccsds_concatenated_deframer -> PDU(frame)
#   gr-satellites の実績イディオム。RS+畳込み+descramble+ASM は deframer が一括で行う。
# ----------------------------------------------------------------------------
class tm_receiver(gr.hier_block2):
    def __init__(self, samp_rate, baudrate, deviation=None, rs_basis='dual',
                 rs_interleaving=None, syncword_threshold=4, convolutional='CCSDS',
                 dump_dir=None, frame_size=None, depad=True):
        gr.hier_block2.__init__(self, "tm_receiver",
                                gr.io_signature(1, 1, gr.sizeof_gr_complex),
                                gr.io_signature(0, 0, 0))
        self.message_port_register_hier_out("out")
        if rs_interleaving is None:
            rs_interleaving = TM_RS_INTERLEAVE
        if frame_size is None:
            frame_size = TM_FRAME_SIZE
        dump_path = dump_subdir(dump_dir, "tm_rx_demod")   # ディレクトリを作ってから渡す
        # 複素(IQ)入力 -> ソフトシンボル
        self.demod = fsk_demodulator(baudrate=baudrate, samp_rate=samp_rate,
                                     iq=True, deviation=deviation, dump_path=dump_path)
        # ソフトシンボル -> フレーム PDU（RS dual / scrambler CCSDS / ASM 0x1ACFFC1D）
        # convolutional は 4 規約: 'CCSDS'[79,-109] / 'NASA-DSN'[-109,79] /
        #   'CCSDS uninverted'[79,109] / 'NASA-DSN uninverted'[109,79]。
        #   ★実機確定: TX の encode_ccsds_27_bb(Phil Karn) は 'NASA-DSN uninverted'[109,79] と噛む
        #   （S1-1 TM ループバックで検証）。deframer は位相曖昧性のみ自動吸収。
        self.deframer = ccsds_concatenated_deframer(
            frame_size=frame_size, rs_basis=rs_basis,
            rs_interleaving=rs_interleaving, scrambler='CCSDS',
            convolutional=convolutional, syncword_threshold=syncword_threshold)
        self.connect(self, self.demod, self.deframer)
        # ★SDLS モード(env SDLS_MODE=1): 受信フレームは CCSDS TM 転送フレーム(SDLS 暗号化済)であり
        #   Space Packet ではない。depad は byte4-5 を Packet Data Length として解釈するため
        #   転送フレームでは誤った長さで切ってしまう（byte4-5 は Transfer Frame Data Field Status）。
        #   → SDLS モードでは depad をバイパスし、フレームをそのまま Yamcs(UdpTmFrameLink)へ渡す。
        if os.environ.get("SDLS_MODE", "0") == "1":
            depad = False
            gr.log.info("[tm_receiver] SDLS_MODE=1: depad をバイパス（転送フレームをそのまま出力）")
        # deframer 出力(frame_size 固定長 = Space Packet + fill)を CCSDS 長で復元して出す。
        if depad:
            self.depad = tm_depad_frame(dump_dir=dump_dir)
            self.msg_connect(self.deframer, "out", self.depad, "in")
            self.msg_connect(self.depad, "out", self, "out")
        else:
            self.msg_connect(self.deframer, "out", self, "out")


# ----------------------------------------------------------------------------
# 送信(TM 下り): PDU(frame) -> RS encode -> randomize -> ASM 付与 -> conv -> GMSK -> complex
#   ⚠ この鎖は PDU/ストリーム変換と各ブロック API の実機確認が要る（BENCH-VERIFY 多数）。
# ----------------------------------------------------------------------------
class tm_transmitter(gr.hier_block2):
    def __init__(self, samp_rate, baudrate, bt=0.5, rs_basis_dual=True,
                 rs_interleaving=None, dump_dir=None, frame_size=None):
        gr.hier_block2.__init__(self, "tm_transmitter",
                                gr.io_signature(0, 0, 0),
                                gr.io_signature(1, 1, gr.sizeof_gr_complex))
        self.message_port_register_hier_in("in")
        sps = max(2, int(round(samp_rate / baudrate)))
        if rs_interleaving is None:
            rs_interleaving = TM_RS_INTERLEAVE
        if frame_size is None:
            frame_size = TM_FRAME_SIZE

        # (0) Space Packet を frame_size 固定長へ pad（encode_rs は size%I==0 & size≤I×223 が必須。
        #     RX deframer の固定 packlen と一致させるため必ず frame_size ちょうどにする）。
        self.pad = tm_pad_frame(frame_size=frame_size, dump_dir=dump_dir)

        # (1) RS(255,223) エンコード（gr-satellites, CCSDS dual basis）
        #     satellites.encode_rs(dual_basis, interleave)。メッセージ経路(PDU in/out)、
        #     入力=frame_size バイト → 出力=frame_size + 32×interleave（encode_rs_impl.cc L227）。
        import satellites
        self.rs = satellites.encode_rs(rs_basis_dual, rs_interleaving)

        # (2) ランダマイズ（対称 XOR。ASM は後段で付与＝非ランダマイズ）
        self.rand = tm_randomize()

        # (3) ASM(0x1ACFFC1D) 付与。
        #     ⚠ BENCH-VERIFY: ASM 前置の実装（PDU 連結）。
        self.asm_prepend = _AsmPrepend(ASM_TM, dump_dir=dump_dir)

        # (4) 畳込みエンコード（gr-fec, CCSDS rate1/2 K=7）
        #     検証: encode_ccsds_27_bb.h L27-31 — 入力=MSB packed バイト、出力=unpacked シンボル(0/1/byte)。
        #     ⚠ BENCH-VERIFY: RX viterbi(polys=[79,-109]) とのビット規約一致（[109,79] との入替/反転）。
        self.conv = fec.encode_ccsds_27_bb()

        # (5) GMSK 変調。encode_ccsds_27_bb の出力は unpacked シンボルなので do_unpack=False
        #     （既定 True は packed バイト前提で不整合。gmsk.py L53/L118-119）。
        self.gmsk = digital.gmsk_mod(samples_per_symbol=sps, bt=bt, do_unpack=False)

        # (3b) PDU->ストリーム変換。
        #   既定(TM_CONTINUOUS!=1): 従来の pdu_to_tagged_stream。フレームの合間は無音＝バースト送信。
        #   TM_CONTINUOUS=1: 連続フレーマに差し替え。フレームの合間を CCSDS PN で埋めて搬送波を絶やさず、
        #     受信ロックを維持＝コールド同期による先頭PDU(=CFDP Metadata)欠落を防ぐ（Stage B）。
        #   ★有効化前に必須の BENCH-VERIFY（in-container 実 gnuradio + RF ループバック）:
        #     (a) 空 in_sig の source ブロックが GR3.10 で動く (b) 連続 conv 状態でも byte-exact 復号
        #     (c) バースト先頭フレームの復号率が上がる (d) 単一 Pluto 連続TX下で TC-RX が生存。
        #   既定 OFF なので現行デモは無改変・env で可逆。
        self._tm_continuous = (os.environ.get("TM_CONTINUOUS", "0") == "1")
        self._tm_preroll = (os.environ.get("TM_PREROLL", "0") == "1")

        # 接続（PDU 経路 → ストリーム経路 → 変調）
        self.msg_connect(self, "in", self.pad, "in")         # hier in -> pad(frame_size 固定長)
        self.msg_connect(self.pad, "out", self.rs, "in")     # pad -> encode_rs（入力=frame_size）
        self.msg_connect(self.rs, "out", self.rand, "in")    # RS -> randomize
        self.msg_connect(self.rand, "out", self.asm_prepend, "in")
        if self._tm_preroll:
            # FIX-1（連続方式の代替）: 低dutyプリロール。各コールドバースト直前に短いPNプリアンブル
            #   (acquisition sequence)を前置して RX を頭出しし、合間は無送信(バースト経路)に戻す。
            #   → 連続フレーマの下り遅延蓄積(135s)・Pi CPU 100%duty・単一Pluto TX->RX 自己干渉を回避しつつ
            #     先頭PDU(Metadata)欠落だけを防ぐ。n_preroll: 1B=8info bit→conv1/2→16sym なので sec×baud/16。
            preroll_sec = float(os.environ.get("TM_PREROLL_SEC", "0.3"))
            preroll_gap = float(os.environ.get("TM_PREROLL_GAP", "1.5"))
            n_preroll = int(round(preroll_sec * baudrate / 16.0))
            self.preroll = tm_preroll_prepend(n_preroll=n_preroll, gap_s=preroll_gap)
            self.pdu2ts = blocks.pdu_to_tagged_stream(gr.types.byte_t, "packet_len")
            self.msg_connect(self.asm_prepend, "out", self.preroll, "in")
            self.msg_connect(self.preroll, "out", self.pdu2ts, "pdus")
            self.connect(self.pdu2ts, self.conv, self.gmsk, self)
            gr.log.info(f"[tm_transmitter] TM_PREROLL=1: {n_preroll}B PN preroll on cold bursts "
                        f"(sec={preroll_sec}, gap={preroll_gap}s) 有効")
        elif self._tm_continuous:
            self.framer = tm_continuous_framer()             # 連続フレーマ（合間は PN idle-fill）
            self.msg_connect(self.asm_prepend, "out", self.framer, "in")
            self.connect(self.framer, self.conv, self.gmsk, self)
            gr.log.info("[tm_transmitter] TM_CONTINUOUS=1: gapless carrier (PN idle-fill) 有効")
        else:
            # 型は gr::types::vector_type（pdu.h L44）。blocks.byte_t ではなく gr.types.byte_t。
            self.pdu2ts = blocks.pdu_to_tagged_stream(gr.types.byte_t, "packet_len")
            self.msg_connect(self.asm_prepend, "out", self.pdu2ts, "pdus")
            self.connect(self.pdu2ts, self.conv, self.gmsk, self)


class _AsmPrepend(gr.basic_block):
    """PDU 先頭に ASM を連結（ASM はランダマイズ対象外＝ランダマイズ後に付与）。"""
    def __init__(self, asm: bytes, dump_dir=None):
        gr.basic_block.__init__(self, "asm_prepend", in_sig=[], out_sig=[])
        self._asm = bytes(asm)
        self._dump = dump_dir
        self._n = 0
        self.message_port_register_in(pmt.intern("in"))
        self.message_port_register_out(pmt.intern("out"))
        self.set_msg_handler(pmt.intern("in"), self._handle)

    def _handle(self, msg):
        data = self._asm + bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        if self._dump:
            _dump_bytes(self._dump, f"tm_tx_{self._n:06d}_asm_frame", data)
            self._n += 1
        self.message_port_pub(pmt.intern("out"),
                              pmt.cons(pmt.PMT_NIL, pmt.init_u8vector(len(data), list(data))))


class tm_preroll_prepend(gr.basic_block):
    """各コールドバースト直前に短いPNプリアンブル(CCSDS acquisition sequence相当)を前置する PDU->PDU。
    連続キャリア(100%duty)の代わりに「コールド時だけ頭出し用PNを前置してバースト送信」する低duty方式。
    → RX の M&M クロック復元 / AGC / Viterbi がフレーム(ASM)到達前にロックでき、先頭PDU(=CFDP Metadata)
      欠落を防ぐ。埋め草を常時流さないので (i)下り遅延の蓄積(連続フレーマの135s) (ii)Pi CPU 100%duty
      (iii)単一Pluto の TX->RX 自己干渉 をいずれも回避（DR-002 の連続方式に対する代替）。
    ゲート: 直前送出からの経過 > gap 秒 のバーストにのみ n_preroll バイトの PN を前置（画像トレイン内の
      2フレーム目以降=暖まったキャリアには前置しない → duty を抑制）。PN は 0xA9/0xFF/7（0x55 禁止）。
    RX 無改修: PN は ASM 相関に当たらず、擬似ASM は RS 復号失敗で破棄。TX 経路は実績ある pdu_to_tagged_stream。
    ★BENCH-VERIFY: プリロール長がコールド同期に十分か（Metadata 到達率）、gap 閾値で画像トレインが
      暖状態を保つか、を実機 A/B（RESULTS_downlink_latency_ab の手順）で確認。
    """
    def __init__(self, n_preroll, gap_s):
        gr.basic_block.__init__(self, "tm_preroll_prepend", in_sig=[], out_sig=[])
        self._n = max(0, int(n_preroll))
        self._gap = float(gap_s)
        self._last = None          # 直前送出の monotonic 時刻（None=初回は必ず前置）
        self._lfsr = 0xFF          # PN LFSR 状態（seed=0xFF, mask=0xA9, reg_len=7）
        self._n_pre = 0            # 前置回数（可視化）
        self.message_port_register_in(pmt.intern("in"))
        self.message_port_register_out(pmt.intern("out"))
        self.set_msg_handler(pmt.intern("in"), self._handle)

    def _handle(self, msg):
        frame = bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        now = time.monotonic()
        cold = (self._last is None) or ((now - self._last) > self._gap)
        if cold and self._n > 0:
            pre = bytearray(self._n)
            for k in range(self._n):
                pre[k], self._lfsr = _pn_next_byte(self._lfsr)
            out = bytes(pre) + frame
            self._n_pre += 1
            if self._n_pre == 1 or self._n_pre % 50 == 0:
                gr.log.info(f"[tm_preroll_prepend] cold burst: +{self._n}B PN preroll "
                            f"(gap>{self._gap}s, count={self._n_pre})")
        else:
            out = frame
        self._last = now
        self.message_port_pub(pmt.intern("out"),
                              pmt.cons(pmt.PMT_NIL, pmt.init_u8vector(len(out), list(out))))


class tm_continuous_framer(gr.sync_block):
    """連続フレーマ（Stage B, TM_CONTINUOUS=1 時に pdu_to_tagged_stream を置換）。

    実フレーム(ASM + RS + randomize 済みの packed バイト列)を message で受け取り、GMSK 変調器を
    絶対に飢えさせない**連続バイトソース**として振る舞う。実フレームが無い間は CCSDS TM ランダマイザ
    PN（0xA9/0xFF/7 の rolling LFSR。0x55 の周期2 とは別で M&M 誤ロックしない）で埋め、搬送波を連続変調。
    → 受信の M&M クロック復元 / AGC / Viterbi / ASM 相関がコールドスタートせず、バースト先頭
      (=CFDP Metadata) の欠落を防ぐ（孤立バースト 3/10 → 連続 20/20 の領域へ）。
    PN 埋めはパケットを1つも運ばない＝パケット予算 0（空き airtime を使うだけ）。実画像負荷は不変。
    RX 無改修: PN 埋めは ASM に当たらず、稀な擬似ASM(≪1e-5)も RS 復号に失敗して破棄される。

    ★BENCH-VERIFY 必須（tm_transmitter §3b 参照）: 空 in_sig の source が GR3.10 で動くか、
      連続 conv 状態でも byte-exact 復号か、先頭フレーム復号率が上がるか、単一Pluto連続TX下で TC-RX 生存か。
    """
    def __init__(self, fill_chunk=64, max_queue=None):
        gr.sync_block.__init__(self, "tm_continuous_framer",
                               in_sig=[], out_sig=[np.uint8])   # 入力なし=ソース、出力=packed バイト
        self._q = collections.deque()
        self._lock = threading.Lock()
        self._cur = None          # 送出中の実フレーム bytes（None=idle）
        self._pos = 0
        self._lfsr = 0xFF         # rolling LFSR 状態（seed=0xFF, mask=0xA9, reg_len=7）
        self._fc = int(fill_chunk)
        # ★遅延の有界化: キューは無制限だと入力が一瞬でも容量(≈0.78 fps)を超えた分の遅延が永久に残る
        #   （捨てず遅らせるため）。上限を超えたら最古フレームを捨て、下り遅延を有界化する。
        #   既定 24 フレーム ≈ 31s@0.78fps（画像1周期＋余裕）。env TM_MAX_QUEUE で調整、0=無制限(旧挙動)。
        if max_queue is None:
            max_queue = int(os.environ.get("TM_MAX_QUEUE", "12"))   # ≈15s 上限（安全弁。本丸は入力の跳ね抑制）
        self._maxq = int(max_queue)
        self._dropped = 0
        self.message_port_register_in(pmt.intern("in"))
        self.set_msg_handler(pmt.intern("in"), self._handle)

    def _handle(self, msg):
        data = bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        with self._lock:
            self._q.append(data)
            # 上限超過なら最古を捨てて遅延の蓄積を防ぐ（少量ロス⇔有界遅延のトレード）。
            if self._maxq > 0:
                while len(self._q) > self._maxq:
                    self._q.popleft()
                    self._dropped += 1
                    if self._dropped == 1 or self._dropped % 50 == 0:
                        gr.log.warn(f"[tm_continuous_framer] queue>{self._maxq}: dropped oldest "
                                    f"(total={self._dropped}). 入力>容量が続くなら HK/画像を更に削減")

    def _fill_byte(self):
        # _pn_next_byte と同一生成（LSB 出力・MSB-first 詰め）を連続ロール
        b, self._lfsr = _pn_next_byte(self._lfsr)
        return b

    def work(self, input_items, output_items):
        out = output_items[0]
        n = len(out)
        i = 0
        while i < n:
            if self._cur is None:
                with self._lock:
                    self._cur = self._q.popleft() if self._q else None
                self._pos = 0
                if self._cur is None:
                    # idle: PN 埋めを少量だけ出して return（次 work() でキュー再確認＝先頭遅延を抑制）
                    take = min(self._fc, n - i)
                    for j in range(take):
                        out[i + j] = self._fill_byte()
                    i += take
                    break
            frame = self._cur
            take = min(len(frame) - self._pos, n - i)
            out[i:i + take] = np.frombuffer(frame, dtype=np.uint8, count=take, offset=self._pos)
            self._pos += take
            i += take
            if self._pos >= len(frame):
                self._cur = None
        return i


# ----------------------------------------------------------------------------
# Pluto 入出力（Soapy）。⚠ BENCH-VERIFY: 単一 Pluto で TX+RX(全二重 FDD) を同居させる際の
#   デバイス引数・チャネル設定。source/sink が同一デバイスを共有する構成を確認。
# ----------------------------------------------------------------------------
def make_pluto_source(uri, freq, samp_rate, gain=40.0, bandwidth=None):
    from gnuradio import soapy
    dev = f"driver=plutosdr,uri={uri}"
    src = soapy.source(dev, "fc32", 1, "", "", [""], [""])
    src.set_sample_rate(0, samp_rate)
    src.set_frequency(0, freq)
    src.set_gain(0, gain)
    if bandwidth:
        src.set_bandwidth(0, bandwidth)
    return src


def make_pluto_sink(uri, freq, samp_rate, gain=60.0, bandwidth=None):
    # gain は Soapy の Pluto TX ゲイン [0..89]（大きいほど高出力。0=最小＝erratic/弱い）。
    # 30dB パッド込みの同軸では 0 だと届かない。既定 60、HackRF で見えるよう TX_GAIN で調整可。
    from gnuradio import soapy
    dev = f"driver=plutosdr,uri={uri}"
    snk = soapy.sink(dev, "fc32", 1, "", "", [""], [""])
    snk.set_sample_rate(0, samp_rate)
    snk.set_frequency(0, freq)
    snk.set_gain(0, gain)
    if bandwidth:
        snk.set_bandwidth(0, bandwidth)
    return snk


# ----------------------------------------------------------------------------
# UDP(PDU) 入出力。frame バイト列を 1 データグラム=1 PDU で送受（cFS/Yamcs との配線）。
# ----------------------------------------------------------------------------
def make_udp_in(port, mtu=1500):
    # UDP_SERVER: :port で待受、受信データグラムを PDU として出す。
    return _socket_pdu("UDP_SERVER", "0.0.0.0", str(port), mtu)


def make_udp_out(host, port, mtu=1500):
    # UDP_CLIENT: PDU を host:port へ 1 データグラムで送出。
    return _socket_pdu("UDP_CLIENT", host, str(port), mtu)


# ----------------------------------------------------------------------------
def _dump_bytes(dump_dir, name, data: bytes):
    try:
        with open(os.path.join(dump_dir, name + ".bin"), "wb") as f:
            f.write(data)
    except OSError:
        pass


def dump_subdir(dump_dir, name):
    """fsk_demodulator の dump_path はディレクトリ扱い（中に waveform.f32 等を書く）。
    渡す前に必ず mkdir する。dump_dir が無ければ None（dump 無効）。"""
    if not dump_dir:
        return None
    p = os.path.join(dump_dir, name)
    os.makedirs(p, exist_ok=True)
    return p


# env ヘルパ
# 注: entrypoint は未指定の任意 env（DEVIATION/SPS 等）を空文字 "" として export する。
#     空文字は「未設定」と同じ扱いにして default を返す（float("")/int("") の ValueError を防ぐ）。
def env_int(name, default=None, required=False):
    v = os.environ.get(name)
    if v is None or v.strip() == "":
        if required:
            raise SystemExit(f"env {name} is required")
        return default
    return int(v)


def env_float(name, default=None, required=False):
    v = os.environ.get(name)
    if v is None or v.strip() == "":
        if required:
            raise SystemExit(f"env {name} is required")
        return default
    return float(v)
