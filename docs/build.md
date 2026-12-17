# ビルド

x86_64 の Linux（作者は Ubuntu / WSL2）。空き 30 GB 以上。端末には一切書き込まない。

## 1. 必要なもの

- `git curl xz-utils python3 cpio rsync make gcc flex bison bc libssl-dev libelf-dev gcc-aarch64-linux-gnu`
- UEFI 用: LLVM/clang 19.1.7、nasm 2.16、`mono-runtime`、`uuid-dev`、Python の `edk2-pytool-extensions edk2-pytool-library pefile coloredlogs`
  - 展開しただけの LLVM・nasm を使うなら `toolchain/{LLVM-19.1.7-Linux-X64,nasm,sysroot}` に置く（環境変数 `TOOLCHAIN` で変更可）
- **自分の端末の純正ファームウェア**（`SC51AOMS1DWL1` で確認）から取り出した `boot.img` と `vbmeta.img`

## 2. 自分の純正イメージから作るもの

```sh
mkdir -p artifacts/baseline
python3 tools/extract-stock-fdt.py stock/boot.img uefi/resources/x1q-stock-fdt0.dtb
python3 tools/patch-vbmeta.py stock/vbmeta.img artifacts/baseline/vbmeta-patched.img
```

確認に使ったものと同じ内容なら、1 つ目は `same as the tested one` と出る。2 つ目の SHA256 は `scripts/env.sh` の値と一致する。
どちらかが違えば別の版なので、**動作は未確認**。

## 3. ソースの取得とビルド

```sh
scripts/fetch-sources.sh all                                 # 固定したコミットの上流ソース + このリポジトリのパッチ
scripts/build-initramfs-base.sh ~/.ssh/id_ed25519.pub        # 救助用の SSH で使う自分の公開鍵
scripts/build-uefi.sh     c01-uefi-first RELEASE             # → out/c01-uefi-first/（boot.img + vbmeta.img の Odin 用 tar）
scripts/build-recovery.sh c02-rec-first  initramfs/init      # → out/c02-rec-first/（recovery.img の Odin 用 tar）
```

名前は `cNN-uefi-…`・`cNN-rec-…` の形にする。`Binaries/x1q`（Qualcomm の UEFI ドライバー）は、上流の `Binaries/r8q` の複製。

## 4. rootfs

`rootfs/overlay/` は動いている端末の設定。**まっさらな状態から rootfs を作る自動の手順はまだ無い。**
必要なパッケージとモジュールは [install.md](install.md#rootfs) を参照。

`rootfs/overlay/etc/nftables.d/x1q-site.nft` の住所は例なので、**自分のネットワークに合わせて直す**（直さないと SSH に入れない）。
