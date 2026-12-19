# build/cfs/CryptoLib — 出所（provenance）

| 項目 | 値 |
|---|---|
| upstream | https://github.com/nasa/CryptoLib |
| 取得ブランチ | `dev`（shallow clone。`+refs/heads/dev:refs/remotes/origin/dev`） |
| upstream commit | `cadbd689bd8c6a1e754781c7b077ec3a8b8984ad`（"Add buffer size checking for CBC apply functions", 2026-07-23） |
| このリポジトリの HEAD | `b2ac7aa`（上記＋ aad リーク修正 1 コミット） |

## ★「v1.5.1」表記は誤りだったので訂正
以前このフォルダを「NASA CryptoLib **v1.5.1**」と記載していたが、
実体は **`dev` ブランチの上記コミット**であり、**v1.5.1 タグは含まれていない**
（`git describe --tags` → `No names found`）。リリースタグではなく開発ブランチの
特定コミットを固定している、というのが正確な記述。

## ローカル変更（1 コミット）
`b2ac7aa` — `Crypto_TC_ProcessSecurity` の **aad リーク修正**。
早期 return する拒否パスで aad バッファを解放しておらず、**鍵を持たない攻撃者**が
不正な secured TC を送り続けるだけでメモリを枯渇させられた（約 32B/frame）。

- 単体パッチ: `cryptolib_aad_leak_fix.patch`（このフォルダ内に同梱）
- **worktree の未コミット編集ではなくコミット済み**。
  以前は未コミット状態で置いていたため、`git checkout .` や `git stash` で
  **セキュリティ修正が無言で消える**状態だった（2026-07-26 に是正）。
- 上流への報告候補（`sa[15]` の SA_PLAINTEXT 既定の件と併せて）。

## 削除したもの
方式B（gateway コンテナ）時代の遺物 5 ファイルを削除した
（`ct_interop.c` `ct_shim.c` `ct_tm_interop.c` `sdls_gw.c` `sdls_tm_gw.c`）。
いずれも CryptoLib のビルド対象外（`CMakeLists.txt` の `file(GLOB)` に含まれない）。
方式B の E2E スクリプト用の原本はリポジトリ外に保持している。

## ビルド設定
`cmake . -DMC_INTERNAL=1 -DCRYPTO_LIBGCRYPT=1 -DKEY_INTERNAL=1 -DSA_INTERNAL=1`
- `-DSA_FILE=1` は使わない（クリーン環境で `Crypto_Init` が NO_CONFIG で失敗する）
- libgcrypt 1.10+ 必須（ubuntu 22.04 の 1.9 では `GCRY_CIPHER_MODE_GCM_SIV` 未定義でビルド不可）
