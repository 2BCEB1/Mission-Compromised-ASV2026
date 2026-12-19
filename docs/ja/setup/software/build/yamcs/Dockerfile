# Yamcs + SDLS(方式A) — このフォルダだけで完結してビルドできる
#   build: cd build/yamcs && ./build.sh 0 yamcs-sdls:demo5
#
# 方針（cfs/ sdr/ と同じ）: 事前ビルド済みのローカル像に依存しない。
#   ベースは公開像のみ（maven / eclipse-temurin）、Yamcs 本体は **Maven Central から取得**。
#   ＝ クリーンな環境で `docker build` 一発で通る。
#
# 構成:
#   pom.xml                    … org.yamcs:yamcs-core / yamcs-web を Maven Central から取得
#                                 yamcs-maven-plugin の bundle ゴールで tar.gz 化
#   src/main/yamcs/etc/        … SDLS リンク設定・認証・processor・streams（bundle に同梱される）
#   src/main/yamcs/mdb/        … 実 MDB
#   cam_latest.opi             … displays バケット（yamcs.yaml の buckets.displays.path と対）
#
# 必須実行オプション:
#   -v <keys>:/keys:ro         （etc/yamcs.cfs.yaml が /keys/tc.key /keys/tm.key を参照）
# 実機で指定する env（既定値は「Yamcs と Ground SDR が同居」前提）:
#   -e TC_TARGET_HOST=<Ground SDR の IP>   （既定 127.0.0.1）
#   -e TC_TARGET_PORT=<上りポート>          （既定 1234）
#   -e TM_LISTEN_PORT=<下りポート>          （既定 2234）
#   -e YAMCS_SECRET_KEY=<ランダム文字列>     （JWT 署名鍵。既定 changeme のままにしない）

# ==== build stage: Yamcs 本体(core/web)は Maven Central から取得 ====
FROM maven:3.9.9-eclipse-temurin-17 AS build
WORKDIR /src
# pom だけ先に入れて依存を解決 → src 変更時に再ダウンロードが走らない
COPY pom.xml .
RUN mvn -B dependency:go-offline || true
COPY src ./src
RUN mvn -B package

# ==== seed stage: writeRows の HTTP 本体を焼き出す ====
# 実行時イメージに python3 を入れないための段。生成物は 225 KB の不透明な .bin。
# SEED_WEEKS を渡すと週単位でずらす（曜日と時刻の並びは保たれる）。
# マスタは 2026-07-06〜08-05。デモ日(8/6-10)なら 0 のままでよい。
FROM python:3.12-slim AS seed
ARG SEED_WEEKS=0
WORKDIR /s
COPY demo_seed/ ./
RUN if [ "$SEED_WEEKS" = "0" ]; then \
      python3 make_seed_blob.py cmdhist_seed.jsonl /out; \
    else \
      python3 make_seed_blob.py cmdhist_seed.jsonl /out --weeks "$SEED_WEEKS"; \
    fi

# ==== runtime stage ====
FROM eclipse-temurin:17-jre
WORKDIR /opt/yamcs
COPY --from=build /src/target/*.tar.gz /tmp/y.tar.gz
RUN tar xzf /tmp/y.tar.gz --strip-components=1 -C /opt/yamcs && rm /tmp/y.tar.gz

# displays(filesystem bucket) へ .opi を焼き込む
# yamcs.yaml の buckets: displays.path=/opt/yamcs/displays と対。
COPY cam_latest.opi /opt/yamcs/displays/cam_latest.opi

# 起動時に自動投入するシード。boot.sh が流し込んだ直後に自分ごと消す。
COPY --from=seed /out/ /opt/yamcs/.seed/
COPY docker/boot.sh /opt/yamcs/boot.sh
RUN chmod +x /opt/yamcs/boot.sh

EXPOSE 8090
EXPOSE 2234/udp
ENTRYPOINT ["/opt/yamcs/boot.sh"]
