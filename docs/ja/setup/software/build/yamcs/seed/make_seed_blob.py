#!/usr/bin/env python3
"""`writeRows` へ POST する本体そのものを 1 ファイルに焼き出す。

本番イメージのビルド時に使う。実行時イメージには python3 が無いので、
起動スクリプトは `curl --data-binary @seed_body.bin` を投げるだけで済む。

出力:
  seed_body.bin   varint32 長を前置した Row protobuf の連結（= writeRows の HTTP 本体）
  seed_meta.txt   行数と gentime の最小/最大（起動スクリプトが未来日付を検知するのに使う）

使い方:
  python3 make_seed_blob.py cmdhist_seed.jsonl out/          # ずらさない
  python3 make_seed_blob.py cmdhist_seed.jsonl out/ --weeks -1

**`cmdhist_io.py` の `cmd_import` と同じ経路で組む。** 別実装にすると乖離するため、
本体の組み立ては `cmdhist_io` から import して使う。
"""
import argparse
import base64
import datetime
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cmdhist_io as C  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("jsonl")
ap.add_argument("outdir")
ap.add_argument("--weeks", type=int, default=None,
                help="週単位でずらす（曜日と時刻の並びを保つ）")
a = ap.parse_args()

with open(a.jsonl) as f:
    lines = [l for l in f if l.strip()]
schema = json.loads(lines[0])["_schema"]

if a.weeks is not None:
    objs, by_ms = C.shift_rows(lines[1:], schema, None, a.weeks * 7 * 86400 * 1000)
    lines = [lines[0]] + [json.dumps(o) for o in objs]
    print("  %+.2f 日ずらした" % (by_ms / 86400000))

stream = bytearray()
cols = [(c["id"], c["name"], c["type"]) for c in schema]
gid = next(c["id"] for c in schema if c["name"] == "gentime")
first, rows, tmin, tmax = True, 0, None, None
for line in lines[1:]:
    obj = json.loads(line)
    cells = []
    for name, b64 in obj["cells"].items():
        cid = next(c["id"] for c in schema if c["name"] == name)
        raw = base64.b64decode(b64)
        if cid == gid:
            ms = int.from_bytes(raw, "big", signed=True)
            tmin = ms if tmin is None or ms < tmin else tmin
            tmax = ms if tmax is None or ms > tmax else tmax
        cells.append((cid, raw))
    # 列宣言は 1 行目だけ。以降は columnId で参照される（cmdhist_io と同じ）
    msg = C.encode_row(cols if first else [], cells)
    stream += C._varint(len(msg)) + msg
    first = False
    rows += 1

os.makedirs(a.outdir, exist_ok=True)
body = os.path.join(a.outdir, "seed_body.bin")
meta = os.path.join(a.outdir, "seed_meta.txt")
open(body, "wb").write(bytes(stream))

iso = lambda ms: datetime.datetime.fromtimestamp(
    (ms - C.TAI_UTC_MS) / 1000, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
with open(meta, "w") as f:
    f.write("rows=%d\nmin=%s\nmax=%s\n" % (rows, iso(tmin), iso(tmax)))

print("  %s  %d 行 / %d B" % (body, rows, len(stream)))
print("  期間 %s 〜 %s" % (iso(tmin), iso(tmax)))
