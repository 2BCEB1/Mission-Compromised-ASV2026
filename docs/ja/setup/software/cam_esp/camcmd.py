#!/usr/bin/env python3
"""
CAM_ESP のコマンド／状態フレームを手で叩く検証ツール

cFS を一切変更せずに CAM_ESP の全機能を確認するためのもの。
**flight-host（192.168.50.16）上で実行すること。** ファームは CFS_IP 以外からの
コマンドを無視する（誰かが STATE(1800) を投げてセンサを焼くのを防ぐため）。

    python3 camcmd.py state 900          指向角 90.0 度を通知
    python3 camcmd.py capture 900        90.0 度として 1 枚撮らせる
    python3 camcmd.py interval 0         自律撮像を止める
    python3 camcmd.py interval 120       120 秒に戻す
    python3 camcmd.py exposure 1 800     手動露出 800
    python3 camcmd.py latch              STATE(1800) を送ってラッチさせる
    python3 camcmd.py watch              STATUS フレームを表示し続ける

  センサの個別調整（ラッチ中は拒否される）:
    python3 camcmd.py sns 1 30           agc_gain    0..30
    python3 camcmd.py sns 2 1200         aec_value   0..1200（実際はフレームで頭打ち）
    python3 camcmd.py sns 3 4            brightness  値-2 → -2..2
    python3 camcmd.py sns 4 0            contrast    値-2 → -2..2
    python3 camcmd.py sns 5 0            AEC on/off
    python3 camcmd.py sns 6 0            AGC on/off
    python3 camcmd.py sns 7 6            gainceiling 0..6 (2X..128X)
    python3 camcmd.py sns 8 4            ae_level    値-2 → -2..2
    python3 camcmd.py sns 9 0            special_effect 0..6
    python3 camcmd.py sns 10 0           aec2（DSP側AEC）。これが1だと aec_value は効かない

依存は Python 3 標準ライブラリのみ。
"""

import socket
import struct
import sys
import time

ESP_IP    = "192.168.50.17"
CMD_PORT  = 8513
STAT_PORT = 8514

MAGIC_CMD = b"\x43\x4d"   # 'C''M'
MAGIC_ST  = b"\x53\x54"   # 'S''T'

CMD_STATE, CMD_CAPTURE, CMD_SET_INTERVAL, CMD_SET_EXPOSURE, CMD_SET_SENSOR = 1, 2, 3, 4, 5

_seq = int(time.time()) & 0xFFFF


def send(cmd, arg8=0, arg16=0):
    global _seq
    _seq = (_seq + 1) & 0xFFFF
    pkt = MAGIC_CMD + struct.pack(">BBHH", cmd, arg8, arg16, _seq)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.sendto(pkt, (ESP_IP, CMD_PORT))
    s.close()
    print(f"-> cmd={cmd} arg8={arg8} arg16={arg16} seq={_seq}  ({pkt.hex()})")
    return _seq


def decode_status(b):
    if len(b) < 14 or b[:2] != MAGIC_ST:
        return None
    fl, mode, iv, ang, seq, val, img = struct.unpack(">BBHHHHH", b[2:14])
    return {
        "latched":   bool(fl & 0x01),
        "imu_ok":    bool(fl & 0x02),
        "cam_ok":    bool(fl & 0x04),
        "exp_mode":  mode,
        "exp_value": val,
        "interval":  iv,
        "angle":     ang / 10.0,
        "cmd_seq":   seq,
        "img_seq":   img,
    }


def show(st):
    print(f"<- latched={st['latched']!s:5} angle={st['angle']:6.1f}deg "
          f"interval={st['interval']:3d}s exp={st['exp_mode']}/{st['exp_value']} "
          f"img_seq={st['img_seq']} cmd_seq={st['cmd_seq']} "
          f"imu={st['imu_ok']} cam={st['cam_ok']}")


def listen(timeout=8.0, expect_seq=None):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", STAT_PORT))
    s.settimeout(timeout)
    t0 = time.time()
    try:
        while time.time() - t0 < timeout:
            try:
                data, _ = s.recvfrom(256)
            except socket.timeout:
                break
            st = decode_status(data)
            if not st:
                continue
            show(st)
            if expect_seq is None or st["cmd_seq"] == expect_seq:
                return st
    finally:
        s.close()
    print("   (STATUS を受信できなかった)")
    return None


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    op = sys.argv[1]
    arg = [int(x) for x in sys.argv[2:]]

    if op == "watch":
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(("", STAT_PORT))
        print(f"listening on :{STAT_PORT}  (Ctrl-C で終了)")
        while True:
            st = decode_status(s.recvfrom(256)[0])
            if st:
                show(st)

    table = {
        "state":    (CMD_STATE,        lambda a: (0, a[0])),
        "capture":  (CMD_CAPTURE,      lambda a: (0, a[0] if a else 0)),
        "interval": (CMD_SET_INTERVAL, lambda a: (0, a[0])),
        "exposure": (CMD_SET_EXPOSURE, lambda a: (a[0], a[1])),
        "sns":      (CMD_SET_SENSOR,   lambda a: (a[0], a[1])),
        "latch":    (CMD_STATE,        lambda a: (0, 1800)),
    }
    if op not in table:
        print(__doc__)
        return 1
    cmd, mk = table[op]
    a8, a16 = mk(arg)
    seq = send(cmd, a8, a16)
    listen(expect_seq=seq)
    return 0


if __name__ == "__main__":
    sys.exit(main())
