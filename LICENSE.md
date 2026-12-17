# ライセンス / License

| 場所 | ライセンス | 理由 |
| --- | --- | --- |
| `kernel/`（パッチ・設定・モジュール） | GPL-2.0-only（[LICENSE.GPL-2.0](LICENSE.GPL-2.0)） | Linux カーネルの派生物。`x1q-npucc.c` は Samsung が公開した GPL のソースから生成 |
| `uefi/` | 各ファイルの表記（主に BSD-2-Clause-Patent） | Mu-Silicium / EDK2 / Project Mu の派生物。`FdtBlob/*.dtb` は `kernel/patches` の DTS から作ったもの（GPL-2.0-only） |
| `tools/i2c/*.c` | GPL-2.0-only（各ファイルの SPDX） | |
| それ以外（スクリプト・文書・rootfs の設定） | MIT（[LICENSE.MIT](LICENSE.MIT)） | |

このリポジトリには Samsung・Qualcomm のファームウェアやイメージを**入れていない**。ビルドした `boot.img`・`recovery.img` には
Qualcomm の UEFI ドライバー、純正の DTB、あなたの SSH 公開鍵が入るので、**再配布しないこと**。
