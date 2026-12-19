#!/usr/bin/env python3
# =============================================================================
# sdr_ground.py — Ground SDR ロール
#   上り TC 送信(@UP_FREQ)  : Yamcs tc-out(UDP:1234) -> BCH/CLTU encode -> GMSK -> Pluto TX
#   下り TM 受信(@DOWN_FREQ): Pluto RX -> demod -> CCSDS deframe(RS+畳込み) -> Yamcs tm-in(UDP:2234)
#
# 実機検証済み。変更時は GNU Radio 実機で BENCH-VERIFY を実施。
# BCH/CLTU codec は単体テスト済み。
# =============================================================================
import os
from gnuradio import gr, blocks, digital, fec
import ccsds_phy as phy


class SdrGround(gr.top_block):
    def __init__(self):
        gr.top_block.__init__(self, "sdr_ground")

        uri       = os.environ["PLUTO_URI"]
        up_freq   = phy.env_float("UP_FREQ",   required=True)   # 上り TC 送信
        down_freq = phy.env_float("DOWN_FREQ", required=True)   # 下り TM 受信
        samp      = phy.env_float("SAMP_RATE", 1_000_000.0)
        baud      = phy.env_float("BAUD",      9600.0)          # 実在最頻値（gr-satellites DB）
        deviation = phy.env_float("DEVIATION", None)
        dump      = os.environ.get("DEBUG_DUMP_DIR") or None
        rs_inter  = phy.env_int("RS_INTERLEAVE", phy.TM_RS_INTERLEAVE)
        sync_thr  = phy.env_int("SYNCWORD_THRESHOLD", 4)

        # ★TM framing は TX/RX で同値必須（sdr_space と同一検査）。両ホストの env を揃えること。
        fs, il, coded = phy.validate_tm_framing(phy.TM_FRAME_SIZE, rs_inter)
        print(f"sdr_ground TM framing: frame_size={fs} interleave={il} coded_len={coded} "
              f"rs_kk={fs // il}", flush=True)

        udp_in_port = phy.env_int("UDP_IN_PORT", required=True)     # Yamcs tc-out -> :1234
        out_host    = os.environ["UDP_OUT_HOST"]                    # -> Yamcs
        out_port    = phy.env_int("UDP_OUT_PORT", required=True)    #    tm-in:2234

        sps = max(2, int(round(samp / baud)))

        # ── 上り TC 送信: UDP(frame) -> CLTU encode -> 畳込み -> GMSK -> Pluto TX(@UP) ──
        #   ★TC にも畳込み符号(rate1/2,K7)を追加。2台の Pluto の独立クロックに起因する散発
        #     ビット誤りを viterbi で訂正するため（BCH のみでは訂正力不足=実機 bad=2）。下り TM と同方式。
        self.tc_in   = phy.make_udp_in(udp_in_port)
        self.tc_enc  = phy.tc_encoder(dump_dir=dump,
                                      preamble_octets=phy.env_int("TC_PREAMBLE", 0),
                                      idle_octets=phy.env_int("TC_IDLE", 8),
                                      repeat=phy.env_int("TC_REPEAT", 5))    # ccsds_tc.cltu_encode（テスト済）
        # CLTU は packed バイト列。型は gr.types.byte_t（pdu.h L44）。
        self.tc_pdu2ts = blocks.pdu_to_tagged_stream(gr.types.byte_t, "packet_len")
        # 畳込みエンコード（TM と同じ encode_ccsds_27_bb）。入力=packed、出力=unpacked シンボル。
        self.tc_conv = fec.encode_ccsds_27_bb()
        # 符号器出力は unpacked なので gmsk_mod は do_unpack=False。
        self.tc_gmsk = digital.gmsk_mod(samples_per_symbol=sps, bt=0.5, do_unpack=False)
        self.tx_pluto = phy.make_pluto_sink(uri, up_freq, samp, gain=phy.env_float("TX_GAIN", 60.0))
        self.msg_connect(self.tc_in, "pdus", self.tc_enc, "in")
        self.msg_connect(self.tc_enc, "out", self.tc_pdu2ts, "pdus")
        self.connect(self.tc_pdu2ts, self.tc_conv, self.tc_gmsk, self.tx_pluto)

        # ── 下り TM 受信: Pluto RX(@DOWN) -> tm_receiver(demod+deframe) -> UDP(→Yamcs) ──
        self.rx_pluto = phy.make_pluto_source(uri, down_freq, samp, gain=phy.env_float("RX_GAIN", 40.0))
        self.tm_rx = phy.tm_receiver(samp_rate=samp, baudrate=baud, deviation=deviation,
                                     rs_interleaving=rs_inter, syncword_threshold=sync_thr,
                                     convolutional=os.environ.get("CONV_CODE", "NASA-DSN uninverted"),
                                     dump_dir=dump, frame_size=phy.TM_FRAME_SIZE, depad=True)
        self.tm_out = phy.make_udp_out(out_host, out_port)
        self.connect(self.rx_pluto, self.tm_rx)
        self.msg_connect(self.tm_rx, "out", self.tm_out, "pdus")


def main():
    tb = SdrGround()
    tb.start()
    print("sdr_ground running (TC-TX@UP / TM-RX@DOWN). Ctrl-C / docker stop で停止", flush=True)
    try:
        tb.wait()          # --ipc=host 前提。RX の Soapy source が居るので継続（input は使わない=デタッチでも動く）
    except KeyboardInterrupt:
        pass
    finally:
        tb.stop()
        tb.wait()


if __name__ == "__main__":
    main()
