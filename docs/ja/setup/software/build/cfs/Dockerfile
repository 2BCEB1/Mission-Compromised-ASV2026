# cFS + SDLS(方式A) — このフォルダだけで完結してビルドできる
#   build: cd build/cfs && docker build -t cfs-sdls:p9 .
#
# 構成:
#   CryptoLib/    NASA CryptoLib dev@cadbd68 ＋ aad リーク修正(b2ac7aa)。詳細は CryptoLib_SOURCES.md
#                 ※「v1.5.1」表記は誤りだった（v1.5.1 タグは含まれない）
#   sdls_apps/    SDLS 統合ファイル（新規4件＋既存への patch 2件）
#   rot_if/ cam_if/ cam_img/  ミッションアプリ
#   cFS 本体は Dockerfile が clone する（328MB を持ち歩かない）
#
# 必須実行オプション:
#   --cap-add CAP_SYS_RESOURCE              （無いと CFE_SB_CreatePipe Failed で起動しない／既存デモと同形）
#                                            ※ --sysctl fs.mqueue.msg_max=256 でも代替可
#   -v <keys>:/keys:ro -e CI_SDLS_TC_KEYFILE=/keys/tc.key -e CI_SDLS_TM_KEYFILE=/keys/tm.key
FROM ubuntu:24.04 AS build
ARG DEBIAN_FRONTEND=noninteractive
ARG CFS_REF=d74cc5e
# ★libgcrypt 1.10+ が必須（22.04 の 1.9 では GCRY_CIPHER_MODE_GCM_SIV 未定義でビルド不可）
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake git ca-certificates libgcrypt20-dev libcurl4-openssl-dev \
    && rm -rf /var/lib/apt/lists/*

# ---- 1) CryptoLib を /usr/local に install（ci_lab/to_lab がリンクする） ----
COPY CryptoLib /clb
RUN cd /clb && cmake . -DMC_INTERNAL=1 -DCRYPTO_LIBGCRYPT=1 -DKEY_INTERNAL=1 -DSA_INTERNAL=1 \
 && make -j"$(nproc)" crypto \
 && cp "$(find . -name 'libcryptolib.so*' -not -type l | head -1)" /usr/local/lib/ \
 && cp include/*.h /usr/local/include/ && ldconfig

# ---- 2) cFS 本体を clone ----
WORKDIR /cFS
RUN git clone https://github.com/nasa/cFS.git . && \
    git checkout ${CFS_REF} && \
    git submodule update --init --recursive

# ---- 3) ミッションアプリ注入 ----
COPY rot_if/  apps/rot_if/
COPY cam_if/  apps/cam_if/
COPY cam_img/ apps/cam_img/
RUN sed -i 's/^SET(cpu1_APPLIST \(.*\))/SET(cpu1_APPLIST \1 rot_if cam_if cam_img)/' sample_defs/targets.cmake
RUN sed -i '/CFE_APP, sample_app,/a\        "CFE_APP, rot_if,      ROT_IF_Main,        ROT_IF,       55,   32768, 0x0, 0;\\n"' sample_defs/generate_startup.cmake
RUN sed -i '/CFE_APP, rot_if,/a\        "CFE_APP, cam_if,      CAM_IF_Main,        CAM_IF,       56,   32768, 0x0, 0;\\n"' sample_defs/generate_startup.cmake
RUN sed -i '/CFE_APP, cam_if,/a\        "CFE_APP, cam_img,     CAM_IMG_Main,       CAM_IMG,      59,   32768, 0x0, 0;\\n"' sample_defs/generate_startup.cmake

# ★上の sed 群は上流のファイル書式に依存する。書式が変われば **黙って no-op** し、
#   「ミッションアプリが1つも入っていない cFS」がビルド成功してしまう（実機で初めて気づく）。
#   → 反映を検証し、駄目ならビルドを落とす。
RUN grep -q 'rot_if cam_if cam_img' sample_defs/targets.cmake \
 && grep -q 'ROT_IF_Main'  sample_defs/generate_startup.cmake \
 && grep -q 'CAM_IF_Main'  sample_defs/generate_startup.cmake \
 && grep -q 'CAM_IMG_Main' sample_defs/generate_startup.cmake \
 || (echo "FATAL: mission app injection did not apply (upstream layout changed?)" && exit 1)

# ---- 4) SDLS 統合（新規ファイル + 既存への patch） ----
COPY sdls_apps/ci_lab_sdls.c sdls_apps/ci_lab_sdls.h apps/ci_lab/fsw/src/
COPY sdls_apps/to_lab_sdls.c sdls_apps/to_lab_sdls.h apps/to_lab/fsw/src/
COPY sdls_apps/ci_lab_sdls.patch sdls_apps/to_lab_sdls.patch /tmp/
RUN cd apps/ci_lab && git apply --exclude='*_sdls.*' /tmp/ci_lab_sdls.patch && \
    cd ../to_lab && git apply --exclude='*_sdls.*' /tmp/to_lab_sdls.patch

# ---- 5) 下り予算対策(DR-001): 購読を画像+3HK に絞り、画像の BufLimit を 38 にする ----
#
# BufLimit は cFS の SB 購読キューの深さ。RF の変調・符号化・復調には一切関与しない。
# 効くのは「溢れたときの挙動」だけで、超えた分は破棄される。CFDP Class 1 は再送しないので
# **画像が壊れる**（サイズは付くが JPEG として欠ける）。
#
#   上限        50   ... to_lab_app.c:392 が TO_LAB_PLATFORM_TLM_PIPE_DEPTH と比較する。
#                        その実体は OS_QUEUE_MAX_DEPTH = 50
#                        (osal/default_config.cmake:394。cFS d74cc5e が参照する osal 31916a43)
#   🔴超えたら  検証失敗は**エントリ単位ではなくテーブル全体**。購読が 1 本も入らず
#               下りが丸ごと死ぬ。起動ログに TO_LAB_TBL_BUF_LIMIT_ERR が出る
#   38 の根拠   50 - 4x3(HK)。他 3 本が上限に張り付いても TLM パイプが溢れない最大値
#   画像の天井  36 データ PDU x 496 B = 17856 B（SVGA 実測 13994〜15284 B、余裕 14%）
#
# 下り予算は実測に基づく設定。
RUN sed -i '/CFE_SB_MSGID_WRAP_VALUE/d' sample_defs/tables/to_lab_sub.c
RUN sed -i '/{CFE_SB_MSGID_RESERVED, {0, 0}, 0}/i\        {CFE_SB_MSGID_WRAP_VALUE(0x08C2), {0, 0}, 38},' sample_defs/tables/to_lab_sub.c
RUN sed -i '/{CFE_SB_MSGID_RESERVED, {0, 0}, 0}/i\        {CFE_SB_MSGID_WRAP_VALUE(0x0898), {0, 0}, 4},'  sample_defs/tables/to_lab_sub.c
RUN sed -i '/{CFE_SB_MSGID_RESERVED, {0, 0}, 0}/i\        {CFE_SB_MSGID_WRAP_VALUE(0x0895), {0, 0}, 4},'  sample_defs/tables/to_lab_sub.c
RUN sed -i '/{CFE_SB_MSGID_RESERVED, {0, 0}, 0}/i\        {CFE_SB_MSGID_WRAP_VALUE(0x0889), {0, 0}, 4},'  sample_defs/tables/to_lab_sub.c

# ★同上。購読が入らないと「下りが1本も出ない cFS」が黙って出来上がる。
RUN test "$(grep -c 'CFE_SB_MSGID_WRAP_VALUE' sample_defs/tables/to_lab_sub.c)" = "4" \
 || (echo "FATAL: to_lab_sub curation did not apply (expected exactly 4 subscriptions)" && exit 1)

# ★BufLimit の範囲検査。**本数だけ見ても値の誤りは通ってしまう**（51 でも 64 でも素通りした）。
#   50 を超える値で焼くとテーブル全体の検証に失敗し、起動はするのに下りが 1 本も出ない。
#   起動してから気づくと切り分けに時間を溶かすので、ここで落とす。
#   個別値が 50 以下であること、および合計が TLM パイプ深さ 50 以下であることを見る。
#   ※exact-38 の検査にはしない。正当な変更まで落としてしまうため。
RUN set -e; \
    vals="$(sed -n 's/.*CFE_SB_MSGID_WRAP_VALUE(0x[0-9A-Fa-f]*), *{0, *0}, *\([0-9]*\)}.*/\1/p' \
            sample_defs/tables/to_lab_sub.c)"; \
    test -n "$vals" || (echo "FATAL: BufLimit を 1 つも読めなかった（sed のパターンが実体と合っていない）" && exit 1); \
    sum=0; \
    for v in $vals; do \
      test "$v" -le 50 || (echo "FATAL: BufLimit $v > 50 (TO_LAB_PLATFORM_TLM_PIPE_DEPTH)。テーブル検証に失敗し下りが全滅する" && exit 1); \
      sum=$((sum + v)); \
    done; \
    test "$sum" -le 50 || (echo "FATAL: BufLimit の合計 $sum > 50。TLM パイプは全 MID 共有なので溢れる" && exit 1); \
    echo "BufLimit check OK: [$vals] sum=$sum (<=50)"

# ---- 6) HK 0.1Hz ----
RUN for f in apps/rot_if/fsw/inc/*_internal_cfg.h apps/cam_if/fsw/inc/*_internal_cfg.h apps/cam_img/fsw/inc/*_internal_cfg.h; do \
      [ -f "$f" ] && sed -i 's/define *HK_PERIOD_CYCLES *10$/define HK_PERIOD_CYCLES 100/' "$f" || true; \
    done

# ★同上（この sed は `|| true` で必ず成功するため特に危険）。HK が 1Hz のままだと下り予算が破綻する。
#   なお現状 3 アプリとも同梱ソースに 100 が焼込み済みで上の sed は no-op。
#   このガードは「ビルド結果として HK=0.1Hz であること」を保証する（空白数に依存しない照合）。
RUN for d in cam_if cam_img; do \
      grep -rEq 'HK_PERIOD_CYCLES +100' apps/$d/fsw/inc \
      || { echo "FATAL: HK 0.1Hz rewrite did not apply to $d"; exit 1; }; \
    done \
#   ROT_IF の HK 周期を 20 -> 40 に変更。20 のままだと ROT_HK だけで
#   0.63 pkt/s を生成し、撮像と合わせて容量 0.78 の下りが 128% になって恒久的に滞留する
#   （実機で占有率 94% を再実測）。
#   40 なら 0.315 pkt/s。撮像 120 秒と合わせて約 66%。
 && grep -rEq 'ROT_IF_HK_PERIOD_CYCLES +40' apps/rot_if/fsw/inc \
      || { echo "FATAL: rot_if HK must be 40 (0.25Hz) -- downlink budget"; exit 1; }

RUN make native_std.prep && make native_std.install

# ==== runtime ====
FROM ubuntu:24.04
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends libgcrypt20 \
    && rm -rf /var/lib/apt/lists/*
COPY --from=build /usr/local/lib/libcryptolib.so /usr/local/lib/
RUN ldconfig
WORKDIR /cfs
COPY --from=build /cFS/build-native_std/exe/cpu1/ /cfs/
CMD ["./core-cpu1"]
