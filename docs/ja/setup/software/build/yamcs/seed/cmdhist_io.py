#!/usr/bin/env python3
"""
Yamcs の表を「テキストファイルへ書き出す／別コンテナへ流し込む」ツール。

    export  : POST /api/archive/{inst}/tables/{tbl}:readRows   → JSONL
    import  : JSONL → POST /api/archive/{inst}/tables/{tbl}:writeRows
    rebuild : POST .../tables/{tbl}:rebuildHistogram   （取り込み後に必要）

なぜ SQL でなくこれなのか
-------------------------
StreamSQL には BINARY リテラルが無く（StreamSql.jj:211 は整数と文字列のみ）、
`binary` / `unprocessedBinary` / `assignments` を INSERT 文や CSV で表現できない。
readRows/writeRows は列の値を「シリアライズ済みバイト列」のまま運ぶので、
BINARY も PROTOBUF もそのまま往復する（TableApi.java rowToTuple）。

依存は Python 3 標準ライブラリのみ。protobuf ランタイムは使わず、
Row メッセージ（2 フィールド）だけを直接エンコード／デコードする。

JSONL の形
-----------
1 行目  {"_schema": [{"id":0,"name":"gentime","type":"TIMESTAMP"}, ...]}
2 行目〜 {"cells": {"gentime":"<base64>", "cmdName":"<base64>", ...},
          "_note": {"gentime":"2026-06-24T...","cmdName":"/cfs/ROT_NOOP"}}
`_note` は人間が読むための注記で、取り込み時は無視される。
"""

import argparse
import base64
import datetime
import json
import sys
import urllib.request

# Yamcs が TIMESTAMP 列に入れるのは UTC epoch ミリ秒ではなく
# **うるう秒を含む Yamcs instant**（TAI 基準）。UTC 表示との差は TAI-UTC。
# 2017-01-01 以降 37 秒で、2026-07 時点でも 37 秒。
#   実測: 生値を素朴に解釈すると 18:43:00、API 表示は 18:42:23（差 37 秒）
# 換算: instant = UTC_ms + TAI_UTC_MS
TAI_UTC_MS = 37000

# ---------------------------------------------------------------- protobuf

def _varint(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        out.append(b | (0x80 if n else 0))
        if not n:
            return bytes(out)


def _tag(field, wire):
    return _varint((field << 3) | wire)


def _len_delim(field, payload):
    return _tag(field, 2) + _varint(len(payload)) + payload


def _str_field(field, s):
    return _len_delim(field, s.encode("utf-8"))


def encode_row(columns, cells):
    """columns: [(id, name, type)] / cells: [(column_id, bytes)] → Row のバイト列"""
    out = bytearray()
    for cid, name, ctype in columns:
        ci = _tag(1, 0) + _varint(cid) + _str_field(2, name) + _str_field(3, ctype)
        out += _len_delim(1, ci)
    for cid, data in cells:
        cell = _tag(1, 0) + _varint(cid) + _len_delim(2, data)
        out += _len_delim(2, cell)
    return bytes(out)


# -------------------------------------------------------------------- HTTP

class Api:
    def __init__(self, base, user, password, instance):
        self.base = base.rstrip("/")
        self.instance = instance
        tok = base64.b64encode(f"{user}:{password}".encode()).decode()
        self.auth = "Basic " + tok

    def post(self, path, body, content_type, accept):
        req = urllib.request.Request(
            self.base + path, data=body, method="POST",
            headers={"Authorization": self.auth,
                     "Content-Type": content_type,
                     "Accept": accept})
        with urllib.request.urlopen(req, timeout=300) as r:
            return r.read()


def parse_concat_json(raw):
    """readRows の応答は JSON オブジェクトの連結（区切り文字なし）"""
    dec = json.JSONDecoder()
    text = raw.decode("utf-8")
    i, n = 0, len(text)
    while i < n:
        while i < n and text[i] in " \r\n\t":
            i += 1
        if i >= n:
            return
        obj, i = dec.raw_decode(text, i)
        yield obj


# ------------------------------------------------------------------ 注記用

def _note_for(name, ctype, raw):
    """人間が読むための注記。失敗しても無視する。"""
    try:
        if ctype == "TIMESTAMP":
            return _ms_to_iso(int.from_bytes(raw, "big", signed=True))
        if ctype in ("STRING", "ENUM"):
            # 文字列は先頭に varint の長さが付く（ColumnSerializer）
            i = 0
            while i < len(raw) and raw[i] & 0x80:
                i += 1
            return raw[i + 1:].decode("utf-8", "replace")
        if ctype == "INT":
            return int.from_bytes(raw, "big", signed=True)
        if ctype == "BINARY":
            return raw.hex()
    except Exception:
        pass
    return None


# ---------------------------------------------------------------- コマンド

def cmd_export(api, table, out_path, query):
    body = json.dumps({"query": query} if query else {}).encode()
    raw = api.post(f"/api/archive/{api.instance}/tables/{table}:readRows",
                   body, "application/json", "application/json")
    schema = {}          # id -> (name, type)
    rows = 0
    with open(out_path, "w") as f:
        placeholder = f.tell()
        f.write("\n")    # _schema はあとで先頭に書き直す
        for obj in parse_concat_json(raw):
            for c in obj.get("columns", []):
                schema[c["id"]] = (c["name"], c.get("type", "STRING"))
            cells, note = {}, {}
            for cell in obj.get("cells", []):
                cid = cell.get("columnId", 0)
                name, ctype = schema[cid]
                b64 = cell.get("data", "")
                cells[name] = b64
                v = _note_for(name, ctype, base64.b64decode(b64))
                if v is not None:
                    note[name] = v
            f.write(json.dumps({"cells": cells, "_note": note},
                               ensure_ascii=False) + "\n")
            rows += 1
    head = json.dumps({"_schema": [{"id": i, "name": n, "type": t}
                                   for i, (n, t) in sorted(schema.items())]})
    with open(out_path) as f:
        rest = f.read()[1:]
    with open(out_path, "w") as f:
        f.write(head + "\n" + rest)
    print(f"export: {rows} 行 / {len(schema)} 列 → {out_path}")
    return rows


# ------------------------------------------------------------ 時刻シフト

def _iso_to_ms(s):
    """UTC の ISO8601 → Yamcs instant"""
    s = s.replace("Z", "+00:00")
    return int(datetime.datetime.fromisoformat(s).timestamp() * 1000) + TAI_UTC_MS


def _ms_to_iso(ms):
    """Yamcs instant → UTC の ISO8601（Yamcs の画面表示と一致する）"""
    return datetime.datetime.fromtimestamp(
        (ms - TAI_UTC_MS) / 1000,
        datetime.timezone.utc).isoformat().replace("+00:00", "Z")


def shift_rows(lines, schema, anchor_iso=None, by_ms=None):
    """全 TIMESTAMP 列を一律にずらす。

    anchor が指定された場合、**gentime の最大値が anchor になる**ようにずらす。
    行の相対間隔は完全に保たれるので、「開発期のかたまり」等の構造は崩れない。
    """
    ts_cols = {c["name"] for c in schema if c["type"] == "TIMESTAMP"}
    gid = "gentime"
    objs = [json.loads(l) for l in lines]

    def get_ms(o, name):
        b64 = o["cells"].get(name)
        return None if b64 is None else int.from_bytes(
            base64.b64decode(b64), "big", signed=True)

    if by_ms is None:
        cur_max = max(get_ms(o, gid) for o in objs)
        by_ms = _iso_to_ms(anchor_iso) - cur_max

    for o in objs:
        for name in list(o["cells"]):
            if name not in ts_cols:
                continue
            ms = get_ms(o, name) + by_ms
            o["cells"][name] = base64.b64encode(
                ms.to_bytes(8, "big", signed=True)).decode()
            if "_note" in o and name in o["_note"]:
                o["_note"][name] = _ms_to_iso(ms)
    return objs, by_ms


def cmd_shift(in_path, out_path, anchor_iso, by_sec):
    with open(in_path) as f:
        lines = [l for l in f if l.strip()]
    schema = json.loads(lines[0])["_schema"]
    objs, by_ms = shift_rows(lines[1:], schema, anchor_iso,
                             None if by_sec is None else int(by_sec * 1000))
    with open(out_path, "w") as f:
        f.write(lines[0].rstrip("\n") + "\n")
        for o in objs:
            f.write(json.dumps(o, ensure_ascii=False) + "\n")
    gid_ms = [int.from_bytes(base64.b64decode(o["cells"]["gentime"]),
                             "big", signed=True) for o in objs]
    print(f"shift: {len(objs)} 行 / {by_ms/1000:+.0f} 秒 "
          f"({by_ms/86400000:+.2f} 日)")
    print(f"       最古 {_ms_to_iso(min(gid_ms))} → 最新 {_ms_to_iso(max(gid_ms))}")


def cmd_import(api, table, in_path, batch_note=True, anchor_iso=None,
               by_sec=None):
    with open(in_path) as f:
        lines = [l for l in f if l.strip()]
    header = json.loads(lines[0])
    schema = header["_schema"]
    by_name = {c["name"]: (c["id"], c["type"]) for c in schema}

    if anchor_iso or by_sec is not None:
        objs, by_ms = shift_rows(lines[1:], schema, anchor_iso,
                                 None if by_sec is None else int(by_sec * 1000))
        lines = [lines[0]] + [json.dumps(o) for o in objs]
        print(f"       投入前に {by_ms/86400000:+.2f} 日ずらした")

    stream = bytearray()
    first = True
    rows = 0
    for line in lines[1:]:
        obj = json.loads(line)
        cells = []
        cols = []
        for name, b64 in obj["cells"].items():
            cid, ctype = by_name[name]
            if first:
                cols.append((cid, name, ctype))
            cells.append((cid, base64.b64decode(b64)))
        # 列情報は最初の 1 行だけに載せる（以降は id で参照される）
        if first:
            # 1 行目に現れない列も含め、全列を宣言しておく
            cols = [(c["id"], c["name"], c["type"]) for c in schema]
        msg = encode_row(cols, cells)
        stream += _varint(len(msg)) + msg
        first = False
        rows += 1

    resp = api.post(f"/api/archive/{api.instance}/tables/{table}:writeRows",
                    bytes(stream), "application/protobuf", "application/json")
    if batch_note:
        print(f"import: {rows} 行送信 → 応答 {resp.decode()}")
    return resp


def cmd_rebuild(api, table, start, stop):
    body = json.dumps({"start": start, "stop": stop}).encode()
    resp = api.post(f"/api/archive/{api.instance}/tables/{table}:rebuildHistogram",
                    body, "application/json", "application/json")
    print(f"rebuild: {resp.decode() or 'OK'}")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("mode", choices=["export", "import", "rebuild", "shift"])
    p.add_argument("file", nargs="?")
    p.add_argument("out", nargs="?", help="shift の出力先")
    p.add_argument("--anchor", default=None,
                   help="gentime の最大値をこの時刻に合わせる（ISO8601）")
    p.add_argument("--by-sec", type=float, default=None,
                   help="秒数を直接指定してずらす（--anchor より優先）")
    p.add_argument("--weeks", type=int, default=None,
                   help="週単位でずらす（曜日と時刻帯を保つ。負で過去へ）")
    p.add_argument("--url", default="http://127.0.0.1:8090")
    p.add_argument("--user", default="admin")
    p.add_argument("--password", default="admin")
    p.add_argument("--instance", default="cfs")
    p.add_argument("--table", default="cmdhist")
    p.add_argument("--query", default=None)
    p.add_argument("--start", default="2026-06-01T00:00:00Z")
    p.add_argument("--stop", default="2026-08-01T00:00:00Z")
    a = p.parse_args()

    by_sec = a.by_sec
    if a.weeks is not None:
        by_sec = a.weeks * 7 * 86400

    if a.mode == "shift":
        if not a.anchor and by_sec is None:
            p.error("shift は --anchor / --by-sec / --weeks のいずれかが要る")
        return cmd_shift(a.file, a.out, a.anchor, by_sec)

    api = Api(a.url, a.user, a.password, a.instance)
    if a.mode == "export":
        cmd_export(api, a.table, a.file, a.query)
    elif a.mode == "import":
        cmd_import(api, a.table, a.file, anchor_iso=a.anchor, by_sec=by_sec)
    else:
        cmd_rebuild(api, a.table, a.start, a.stop)


if __name__ == "__main__":
    sys.exit(main())
