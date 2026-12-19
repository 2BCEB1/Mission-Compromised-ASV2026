# ビルド元

デモで使う cFS / Yamcs イメージのビルド元です。

| ディレクトリ | イメージ | 内容 |
|---|---|---|
| `cfs/` | `cfs-sdls:p9` | cFS + CryptoLib + SDLS 統合 + ミッションアプリ |
| `yamcs/` | `yamcs-sdls:demo5` | Yamcs + MDB + CFDP + コマンド履歴シード |

平文デモも同じ cFS イメージを使い、`CI_SDLS=0` で起動します。Yamcs の平文版は `build/yamcs/build_clear.sh` でビルドします。

## cFS

```bash
cd build/cfs
docker build -t cfs-sdls:p9 .
```

cFS 本体は `nasa/cFS @ d74cc5e` を Dockerfile が clone します。CryptoLib とミッションアプリはこのディレクトリに同梱しています。

実機では space-host（8GB Pi）でビルドし、`docker save` / `docker load` で flight-host（1GB Pi）へ移送します。

## Yamcs

```bash
cd build/yamcs
./build.sh 0 yamcs-sdls:demo5
```

`build.sh` は `seed/` から `demo_seed/` を一時生成してビルドし、終了後に削除します。素の `docker build` は使わないでください。

シードは 861 行で、起動時に Yamcs へ自動投入されます。投入物と `boot.sh` は自己削除されるため、Yamcs は `restart` せずコンテナを作り直してください。

## 平文デモ

- cFS: `cfs-sdls:p9` に `-e CI_SDLS=0` を付ける
- Yamcs: `build/yamcs/build_clear.sh 0 yamcs-clear:demo5` を実行


