# 導入と復旧

**この手順を 2 台目の端末で通して試したことはない。** 作者の端末は段階的に作ったもので、下は必要な部分をまとめたもの。

## 書き込む前に

1. 型番が **SC-51A** であることを設定画面とダウンロードモードの両方で確かめる。
2. **同じ版の純正ファームウェア**を入手し、Odin で純正に戻せる状態にする。
3. 端末固有の領域（IMEI、無線の調整値など: `efs`、`sec_efs`、`persist` ほか）のバックアップを取る。失うと作り直せない。中身は公開しない。
4. ダウンロードモードに入るには**音量ボタン**（動いている端末を落とすには電源ボタンも）が要る。**ボタンが壊れた端末では試さない**（起動しなくなったときに直せない）。

## パーティション

| パーティション | 入れるもの | 元に戻す方法 |
| --- | --- | --- |
| `boot` | UEFI（`boot.img`） | 純正の AP |
| `vbmeta` | 検証を無効にしたもの | 純正の AP |
| `recovery` | カーネル（`recovery.img`） | 純正の AP |
| `super` | Debian の rootfs（ext4、ラベル `sc51a-root`） | 純正の AP |
| `userdata` | `/srv`（ext4、ラベル `sc51a-data`） | 初期化 |

- **この構成から純正の Android へ戻す通しの試験はしていない。** Debian を入れる前の段階では、Odin で純正の `boot`・`vbmeta`・`dtbo`・
  `recovery` を書いて Android が起動することを確認した。`super` と `userdata` を書き換えた後は、純正ファームウェア一式と初期化が
  必要になる見込み。
- **Android に戻すと `recovery` も純正に戻る。** Linux をもう一度試すときは `boot`・`vbmeta`・`recovery` をまとめて書く。
- `boot` と `recovery` は、動いている Linux から `tools/x1q-flash` でも書ける（ハッシュの照合、自動のバックアップ、読み戻し）。
- `tools/x1q-boot-guard` を使うと、新しいカーネルで期限内に `confirm` しなかったとき前の版に戻る。systemd まで起動しない場合は効かない。

## rootfs

- 使わない予定の unit は有効にしない。`rootfs/overlay/` を置いただけでは有効にならないので、必要なものを `systemctl enable` する
  （最低限: `x1q-charge`、`x1q-thermal-guard`、`x1q-usbc-early`、`x1q-usbc-power`、`x1q-usbloss`、`x1q-lowbat`）。
- 土台: Debian trixie arm64 + `nftables python3 sudo openssh-server systemd-timesyncd unattended-upgrades e2fsprogs iproute2`
- `rootfs/overlay/` を重ねる。`tools/i2c/*.c` を静的リンクでビルドし、`tools/{charge-ctl,thermal-guard,therm-lib}.sh` と一緒に `/usr/local/lib/x1q/` へ置く。
- カーネルモジュールは `/lib/modules/7.2.12` に**必要なものだけ**入れる（有線 LAN: `r8152 usbnet mii`）。
  **`modules_install` で全部入れない。** 自動で読み込まれた未検証のドライバーで端末が固まることがある。
- 管理用のユーザーを作り、SSH の公開鍵を入れる。root のログインとパスワード認証は無効になっている。
- `/srv` が無いと充電の制御は動かない（充電しない）。最初の起動の後に `sudo x1q-setup-srv`。**userdata の中身は消える。**
