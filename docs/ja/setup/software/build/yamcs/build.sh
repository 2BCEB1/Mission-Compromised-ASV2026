#!/bin/bash
# Yamcs をビルドする。シードは $HERE/seed/ から取り込む（唯一の出所）。
#
#   ./build.sh                         デモ当日用（ずらさない）
#   ./build.sh -1                      過去へ週単位でずらす
#   ./build.sh 0 yamcs-sdls:demo5       TAG は第 2 引数で指定
#
# demo_seed/ はビルド専用の一時物。終了時に削除する。
set -e
WEEKS="${1:-0}"
TAG="${2:-yamcs-sdls:demo5}"
HERE="$(cd "$(dirname "$0")" && pwd)"
SEED="$HERE/seed"

[ -f "$SEED/cmdhist_seed.jsonl" ] || { echo "シードが無い: $SEED"; exit 1; }

trap 'rm -rf "$HERE/demo_seed"' EXIT
mkdir -p "$HERE/demo_seed"
cp "$SEED/cmdhist_seed.jsonl" "$SEED/cmdhist_io.py" "$SEED/make_seed_blob.py" "$HERE/demo_seed/"

echo "SEED_WEEKS=$WEEKS  TAG=$TAG"
docker build --build-arg SEED_WEEKS="$WEEKS" -t "$TAG" "$HERE"

# ---- 焼けたものの確認 ----------------------------------------------------
# 🔴 TAG は第 2 引数で指定する。環境変数 TAG は使われない。
#
# 🔴 「タグが在る」「作成時刻が今」では焼けた証拠にならない。
#    ・同じタグを指定すると前回のイメージが残り、在るように見える
#    ・内容が同じなら Docker は既存イメージを返すので CreatedSince は古いまま
#      （新タグで焼いて `4 hours ago` と出て混乱した。実際は再現性の証拠だった）
#    → **イメージ ID と中身**で判定する。
echo
echo "焼けたイメージ:"
docker images "$TAG" --format "  {{.Repository}}:{{.Tag}}  ID={{.ID}}  {{.CreatedSince}}  {{.Size}}"

echo "リンク定義（★フレームリンクであること。tm-in が出たら平文版を焼いている）:"
docker run --rm --entrypoint sh "$TAG" -c \
  "grep -E 'name: tm-|name: tc-|UdpTm|UdpTc' /opt/yamcs/etc/yamcs.cfs.yaml" 2>/dev/null | sed 's/^/  /'

echo "MDB の形（★15 / 0 が正しい構成）:"
# コメント内に ROT_SET_LIMIT が在るため、素の grep では数が増える。
# Yamcs が実際に読む数を見るにはコメントを除去してから数える。
docker run --rm --entrypoint sh "$TAG" -c \
  "python3 - <<'PY'
import re
x = open('/opt/yamcs/mdb/cfs.xml').read()
x = re.sub(r'<!--.*?-->', '', x, flags=re.S)      # コメントを落とす
print(' ', len(re.findall(r'<MetaCommand ', x)), '本 /',
      len(re.findall(r'MetaCommand name=\"ROT_SET', x)), '件')
PY" 2>/dev/null || echo "  （イメージに python3 が無い場合は起動後に API で確認）"
echo

cat <<'MSG'

起動後に必ず確認すること:
  docker logs yamcs | grep '\[seed\]'
      → writeRows -> {"count": 861} と「後始末完了」
  curl -s -u admin:admin $Y/api/mdb/cfs/commands?limit=100
      → 15 本 / ROT_SET_* が 0 件（16 本 1 件なら採取形を焼いている）
  curl -s -u admin:admin $Y/api/links/cfs
      → tm-frame / tm-frame.vc0 / tc-frame / tc-frame.vc1 の 4 本
        （tm-in / tc-out の 2 本なら平文版を起動している）
MSG
