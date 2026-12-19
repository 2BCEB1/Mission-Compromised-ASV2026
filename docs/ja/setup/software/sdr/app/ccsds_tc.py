#!/usr/bin/env python3
# =============================================================================
# ccsds_tc.py — 上り TC (CCSDS 231.0-B) の BCH(63,56) + CLTU コーデック
#
# 役割分担:
#   encode : 地上(ground)が TC 転送フレーム → BCH 符号化 → CLTU を生成。
#            AIT-DSN の実装を「忠実に再現」する（下記参照）。
#   decode : 機側(space)が CLTU → デフレーム → BCH 検査 → TC 転送フレームを復元。
#            これは既存に存在しない「唯一の自作」。encode を厳密に逆算する。
#
# ── 参照（あなたの指示: 参照元をコード中に明記）────────────────────────────────
#  [BCH 生成再帰] NASA-AMMOS/AIT-DSN  ait/dsn/bch/bch.py  BCH.generateBCH()
#      (Author: Kabir Marwah / ASU)。入力7バイト(56bit)→出力8バイト
#      (56 info + 7 パリティ(補数) + フィラー1bit=0)。本ファイルの bch_encode_block()
#      はこの再帰(current[6]=(past[6]^bit)^past[5] ... current[0]=past[6]^bit,
#      および parity[i]=1^current[62-i], bit[63]=0)をそのまま再現。
#      url: https://github.com/NASA-AMMOS/AIT-DSN/blob/master/ait/dsn/bch/bch.py
#  [CLTU 開始/末尾] NASA-AMMOS/AIT-DSN  ait/dsn/plugins/create_cltu.py  (© Caltech/JPL)
#      cltu_start = b"\xEB\x90",  cltu_tail = b"\xC5\xC5\xC5\xC5\xC5\xC5\xC5\x79"
#      process(): cltu = start + (BCH済フレーム) + tail
#      url: https://github.com/NASA-AMMOS/AIT-DSN/blob/master/ait/dsn/plugins/create_cltu.py L16-20
#  [仕様] CCSDS 231.0-B（TC Synchronization and Channel Coding）。BCH コードブロックの
#      fill、検出/訂正モードの選択はここに基づく。BCH(63,56) は t=1（単一誤り訂正）または
#      検出モードで使用可。本実装の既定は「検出モード」（低 BER の同軸リンク向け・単純）。
#
# 注: TC ランダマイズは CCSDS では任意で、AIT-DSN は適用していない（randomizer モジュール無し）。
#     よって本コーデックもランダマイズしない（両端一致・仕様準拠）。
# =============================================================================
from __future__ import annotations

# --- CLTU 定数（AIT-DSN create_cltu.py L16-17 と一致）---
CLTU_START = b"\xEB\x90"
CLTU_TAIL  = b"\xC5\xC5\xC5\xC5\xC5\xC5\xC5\x79"

# BCH コードブロック: 情報 7 バイト(56bit) + 1 バイト(7 パリティ + フィラー) = 8 バイト
BCH_INFO_BYTES  = 7
BCH_BLOCK_BYTES = 8
# 不完全な最終ブロックの fill（CCSDS 231.0-B 標準 fill = 0x55。両端一致していれば可）
BCH_FILL = 0x55


def _bytes_to_bits_msb(data: bytes) -> list[int]:
    """バイト列を MSB-first のビット列へ（AIT-DSN byteArrayToBitStr: format(x,'08b')に一致）。"""
    out: list[int] = []
    for byte in data:
        for i in range(7, -1, -1):
            out.append((byte >> i) & 1)
    return out


def _bits_msb_to_bytes(bits: list[int]) -> bytes:
    """MSB-first ビット列をバイト列へ。長さは 8 の倍数前提。"""
    out = bytearray()
    for i in range(0, len(bits), 8):
        b = 0
        for j in range(8):
            b = (b << 1) | (bits[i + j] & 1)
        out.append(b)
    return bytes(out)


def bch_encode_block(info7: bytes) -> bytes:
    """
    7 バイト(56bit)の情報 → 8 バイトの BCH コードブロック。
    AIT-DSN bch.py generateBCH() の再帰を忠実に再現（参照はファイル冒頭）。
    """
    if len(info7) != BCH_INFO_BYTES:
        raise ValueError(f"BCH info must be {BCH_INFO_BYTES} bytes, got {len(info7)}")

    info_bits = _bytes_to_bits_msb(info7)         # 56 bits, MSB-first
    output_bits = [0] * 64

    past = [0] * 7
    current = [0] * 7
    for index, bit in enumerate(info_bits):       # 56 回
        past = current[:]                         # copy current -> past
        current[6] = (past[6] ^ bit) ^ past[5]
        current[5] = past[4]
        current[4] = past[3]
        current[3] = past[2]
        current[2] = (past[6] ^ bit) ^ past[1]
        current[1] = past[0]
        current[0] = past[6] ^ bit
        output_bits[index] = bit

    # パリティ（補数・逆順）: output[i] = 1 ^ current[62 - i], i=56..62
    for i in range(56, 63):
        output_bits[i] = 1 ^ current[62 - i]
    output_bits[63] = 0                           # フィラー

    return _bits_msb_to_bytes(output_bits)


def bch_check_block(block8: bytes, correct: bool = False) -> tuple[bytes, bool]:
    """
    8 バイトの BCH コードブロック → (情報7バイト, ok)。
    既定は検出モード: 先頭 56bit を情報とみなし再エンコードして 8 バイト全体を突合。
    correct=True の単一誤り訂正は将来拡張（低 BER の同軸では検出で十分）。
    """
    if len(block8) != BCH_BLOCK_BYTES:
        raise ValueError(f"BCH block must be {BCH_BLOCK_BYTES} bytes, got {len(block8)}")

    info7 = block8[:BCH_INFO_BYTES]
    recomputed = bch_encode_block(info7)
    ok = (recomputed == block8)

    if not ok and correct:
        # 単一ビット反転を総当りで探索（BCH(63,56), t=1 の素朴な訂正）。
        bits = _bytes_to_bits_msb(block8)
        for flip in range(63):                    # フィラー(63)は対象外
            trial = bits[:]
            trial[flip] ^= 1
            trial_bytes = _bits_msb_to_bytes(trial)
            if bch_encode_block(trial_bytes[:BCH_INFO_BYTES]) == trial_bytes:
                return trial_bytes[:BCH_INFO_BYTES], True
    return info7, ok


def cltu_encode(frame: bytes, fill: int = BCH_FILL) -> bytes:
    """
    TC 転送フレーム → CLTU（start + BCH コードブロック列 + tail）。
    フレームを 7 バイト境界へ fill パディングし、各ブロックを BCH 符号化。
    参照: AIT-DSN generateBCH()（ブロック化 & BCH）+ create_cltu.py（start/tail 付与）。
    """
    body = bytearray(frame)
    pad = (-len(body)) % BCH_INFO_BYTES
    if pad:
        body.extend(bytes([fill]) * pad)

    codeblocks = bytearray()
    for off in range(0, len(body), BCH_INFO_BYTES):
        codeblocks.extend(bch_encode_block(bytes(body[off:off + BCH_INFO_BYTES])))

    return CLTU_START + bytes(codeblocks) + CLTU_TAIL


def cltu_decode(cltu: bytes, correct: bool = False) -> tuple[bytes, dict]:
    """
    CLTU → (情報バイト列, 統計)。start を見つけ、tail まで 8 バイト毎に BCH 検査。
    返す情報バイト列には fill が含まれ得る（実フレーム長での剥離は上位=SDLP/フレーム層の責務）。
    encode の厳密な逆算（唯一の自作。参照: CCSDS 231.0-B）。
    """
    stats = {"blocks": 0, "bad_blocks": 0, "corrected": 0,
             "start_found": False, "tail_found": False}

    s = cltu.find(CLTU_START)
    if s < 0:
        return b"", stats
    stats["start_found"] = True
    p = s + len(CLTU_START)

    info = bytearray()
    while p + BCH_BLOCK_BYTES <= len(cltu):
        # 末尾シーケンスに到達したら終了
        if cltu[p:p + len(CLTU_TAIL)] == CLTU_TAIL:
            stats["tail_found"] = True
            break
        block = cltu[p:p + BCH_BLOCK_BYTES]
        p += BCH_BLOCK_BYTES
        before_bad = (bch_encode_block(block[:BCH_INFO_BYTES]) != block)
        info7, ok = bch_check_block(block, correct=correct)
        stats["blocks"] += 1
        if not ok:
            stats["bad_blocks"] += 1
        elif before_bad and correct:
            stats["corrected"] += 1
        info.extend(info7)

    return bytes(info), stats
