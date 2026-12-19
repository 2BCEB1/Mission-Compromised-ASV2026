#!/usr/bin/env python3
# =============================================================================
# sdr_space.py — SpaceCraft SDR ロール
#   上り TC 受信(@UP_FREQ)  : Pluto RX -> demod -> CLTU 同期 -> BCH/CLTU decode -> cFS ci_lab(UDP:1234)
#   下り TM 送信(@DOWN_FREQ): cFS to_lab(UDP:2234) -> RS+randomize+ASM+畳込み -> GMSK -> Pluto TX
#
# 実機検証済み。変更時は GNU Radio 実機で BENCH-VERIFY を実施。
# BCH/CLTU decode(ccsds_tc.py) は単体テスト済み。
# =============================================================================
import os
from gnuradio import gr, blocks, digital
from satellites.hier.ccsds_viterbi import ccsds_viterbi   # TM と同じ viterbi を TC RX にも
import ccsds_phy as phy


class SdrSpace(gr.top_block):
    def __init__(self):
        gr.top_block.__init__(self, "sdr_space")

        uri       = os.environ["PLUTO_URI"]
        up_freq   = phy.env_float("UP_FREQ",   required=True)   # 上り TC 受信
        down_freq = phy.env_float("DOWN_FREQ", required=True)   # 下り TM 送信
        samp      = phy.env_float("SAMP_RATE", 1_000_000.0)
        baud      = phy.env_float("BAUD",      9600.0)
        deviation = phy.env_float("DEVIATION", None)
        dump      = os.environ.get("DEBUG_DUMP_DIR") or None

        udp_in_port = phy.env_int("UDP_IN_PORT", required=True)     # cFS to_lab -> :2234
        out_host    = os.environ["UDP_OUT_HOST"]                    # -> cFS
        out_port    = phy.env_int("UDP_OUT_PORT", required=True)    #    ci_lab:1234

        # ★TM framing は TX/RX で同値必須。両ホストの env(TM_FRAME_SIZE / RS_INTERLEAVE)を揃えること。
        #   （以前は tm_transmitter へ interleave を渡しておらず既定 I=1 固定＝ground を上げても復号不能だった）
        rs_inter = phy.env_int("RS_INTERLEAVE", phy.TM_RS_INTERLEAVE)
        fs, il, coded = phy.validate_tm_framing(phy.TM_FRAME_SIZE, rs_inter)
        print(f"sdr_space TM framing: frame_size={fs} interleave={il} coded_len={coded} "
              f"rs_kk={fs // il}", flush=True)

        # ── 下り TM 送信: UDP(pkt) -> pad(frame_size) -> TM encode(RS+rand+ASM+conv) -> GMSK -> Pluto TX ──
        self.tm_in  = phy.make_udp_in(udp_in_port)
        self.tm_tx  = phy.tm_transmitter(samp_rate=samp, baudrate=baud, dump_dir=dump,
                                         rs_interleaving=rs_inter, frame_size=phy.TM_FRAME_SIZE)
        self.tx_pluto = phy.make_pluto_sink(uri, down_freq, samp, gain=phy.env_float("TX_GAIN", 60.0))
        self.msg_connect(self.tm_in, "pdus", self.tm_tx, "in")
        self.connect(self.tm_tx, self.tx_pluto)

        # ── 上り TC 受信: Pluto RX(@UP) -> demod -> viterbi(2位相) -> CLTU収集 -> BCH/CLTU decode -> UDP(→cFS) ──
        self.rx_pluto = phy.make_pluto_source(uri, up_freq, samp, gain=phy.env_float("RX_GAIN", 40.0))
        self.tc_demod = phy.fsk_demodulator(
            baudrate=baud, samp_rate=samp, iq=True, deviation=deviation,
            dump_path=phy.dump_subdir(dump, "tc_rx_demod"))   # float ソフト出力
        # 畳込み復号（viterbi）。TM デフレーマと同じく 2 位相（1サンプル遅延）でシンボル位相曖昧性を吸収。
        #   viterbi 入力=float ソフト直結、出力=unpacked ビット(char)→ collector に直結（binary_slicer 不要）。
        #   規約は TX の encode_ccsds_27_bb と噛む 'NASA-DSN uninverted'（TM と同一。CONV_CODE で変更可）。
        conv = os.environ.get("CONV_CODE", "NASA-DSN uninverted")
        self.tc_vit0  = ccsds_viterbi(conv)
        self.tc_delay = blocks.delay(gr.sizeof_float, 1)
        self.tc_vit1  = ccsds_viterbi(conv)
        # EB90 探索 collector を各位相に。TC_SYNC_THR=0 / TC_MAXB=256（偽検出居座り対策、検証済）。
        thr = phy.env_int("TC_SYNC_THR", 0); mx = phy.env_int("TC_MAXB", 256)
        self.tc_col0 = phy.cltu_collector(sync_thr=thr, max_bytes=mx, dump_dir=dump, dump_prefix="p0_")
        self.tc_col1 = phy.cltu_collector(sync_thr=thr, max_bytes=mx, dump_dir=dump, dump_prefix="p1_")
        self.tc_dec = phy.tc_decoder(correct=False, dump_dir=dump)   # ccsds_tc.cltu_decode（テスト済）
        self.tc_out = phy.make_udp_out(out_host, out_port)
        # 位相0: demod -> viterbi0 -> collector0 / 位相1: demod -> delay(1) -> viterbi1 -> collector1
        self.connect(self.rx_pluto, self.tc_demod, self.tc_vit0, self.tc_col0)
        self.connect(self.tc_demod, self.tc_delay, self.tc_vit1, self.tc_col1)
        # 両 collector -> tc_decoder -> UDP（誤位相側は BCH 失敗で落ちる）
        self.msg_connect(self.tc_col0, "out", self.tc_dec, "in")
        self.msg_connect(self.tc_col1, "out", self.tc_dec, "in")
        self.msg_connect(self.tc_dec, "out", self.tc_out, "pdus")


def main():
    tb = SdrSpace()
    tb.start()
    print("sdr_space running (TC-RX@UP / TM-TX@DOWN). Ctrl-C / docker stop で停止", flush=True)
    try:
        tb.wait()          # --ipc=host 前提。RX の Soapy source が居るので継続（input は使わない=デタッチでも動く）
    except KeyboardInterrupt:
        pass
    finally:
        tb.stop()
        tb.wait()


if __name__ == "__main__":
    main()
