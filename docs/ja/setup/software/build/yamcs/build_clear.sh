#!/usr/bin/env bash
# yamcs-clear:demo5 をビルドする。
#
# build/yamcs を一時ディレクトリへコピーし、dataLinks: だけを
# 平文パケットリンクへ差し替えて build.sh を実行する。
#
# 使い方:
#   ./build_clear.sh [SEED_WEEKS] [TAG]
#   ./build_clear.sh 0 yamcs-clear:demo5
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WEEKS="${1:-0}"
TAG="${2:-${TAG:-yamcs-clear:demo5}}"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
# build/yamcs を丸ごと持ってくる。seed/ もこの中に入るので追加コピーは不要。
cp -a "$HERE/." "$WORK/"

# dataLinks: を平文パケットリンクへ差し替える
python3 - "$WORK/src/main/yamcs/etc/yamcs.cfs.yaml" "$HERE/dataLinks_clear.yaml" <<'PY'
import sys
p, frag = sys.argv[1], sys.argv[2]
s = open(p).read()
i = s.index('dataLinks:')
j = s.index('\n', s.index("commandPostprocessorClassName: org.yamcs.tctm.GenericCommandPostprocessor"))
open(p, 'w').write(s[:i] + open(frag).read() + s[j+1:])
print("  dataLinks: を平文パケットリンクへ差し替えた")
PY

( cd "$WORK" && ./build.sh "$WEEKS" "$TAG" )

# 焼けたイメージはタグ名だけでなく、イメージ ID と中身で確認する。
echo
echo "焼けたイメージ:"
docker images "$TAG" --format "  {{.Repository}}:{{.Tag}}  ID={{.ID}}  {{.CreatedSince}}"
echo "SDLS 版と別物であること（ID が違うこと）:"
docker images yamcs-sdls:demo5 --format "  yamcs-sdls:demo5  ID={{.ID}}"
echo "リンク定義（tm-in / tc-out の 2 本であること。tm-frame が出たら差し替え失敗）:"
docker run --rm --entrypoint sh "$TAG" -c "grep -E 'name: tm-|name: tc-' /opt/yamcs/etc/yamcs.cfs.yaml" | sed "s/^/  /"

echo
echo "起動後に確認すること:"
echo "  docker logs yamcs | grep '\[seed\]'   → 後始末完了"
echo "  MDB が 15 本 / ROT_SET_* 0 件         ← SDLS 版と同一であること"
