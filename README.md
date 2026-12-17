# sc51a-linux — Galaxy S20 5G（docomo SC-51A）を Linux サーバーにする

[English summary](README.en.md)

Samsung のブートローダーの上で UEFI（Mu-Silicium）を動かし、mainline の Linux 7.2.12 + パッチと Debian trixie を
**Android なし（ネイティブ）**で起動する。画面を使わず、USB-C で給電する小さなサーバーとして使うことだけを目的にしている。

> **警告**
> - **SC-51A（コード名 x1q、Snapdragon 865）専用。** S20 の他のモデル（Exynos の x1s、SC-51B、S20 FE の r8q など）では**使わない**。
> - ブートローダーのロック解除が必要で、**端末のデータはすべて消える**。Knox は元に戻らない。保証も失う。
> - 充電 IC と電源 IC を直接操作する。電池を損傷・発火させるおそれがある。無人で使う前に自分の端末で必ず確かめる。
> - 動作を確かめた端末は **1 台だけ**（ファームウェア `SC51AOMS1DWL1`）。**無保証。すべて自己責任。**

```text
Samsung ブートローダー → boot: Mu-Silicium UEFI → recovery: FAT32 の ESP（カーネル + initramfs + DTB）
  → super: Debian の rootfs（ext4） / userdata: /srv（ext4）
```

## 動くもの

「確認済み」は、作者の 1 台で実際に動かしたという意味。長時間の信頼性までは保証しない。
温度と負荷の試験には**外付けの冷却**を使った。手を加えていない端末では、温度が高くなり、性能の上限も下がる。

| 機能 | 状態 |
| --- | --- |
| 起動、SSH、内蔵ストレージ（UFS）、microSD | 確認済み |
| USB 3（5 Gbps）、PD 対応ハブからの給電 | 確認済み（ハブ 1 機種） |
| 有線 LAN（RTL8153）、USB の Wi-Fi（rt2800usb） | 確認済み |
| CPU の周波数制御、温度による上限 | 確認済み |
| 充電の制御（残量 35〜50 %） | 確認済み。[充電と温度](docs/operation.md#充電と温度)を必ず読む |
| 再起動 | 最後の対策の後は 32 回続けて成功。それより前に**原因不明の停止が 1 回あり、未解決**（[既知の問題](docs/known-issues.md)） |
| 給電が切れたときの電源オフ、給電が戻ったときの起動 | 確認済み |
| ハングからの自動の再起動 | 一部確認済み（[既知の問題](docs/known-issues.md)） |
| GPU（Vulkan、計算） | 実験的。純正のファームウェアが必要 |
| 動画コーデック、DSP、NPU | 実験的。カーネル側だけを公開。**誤った操作で端末が固まる**。NPU はまれに計算結果が違う（[既知の問題](docs/known-issues.md)） |
| 24 時間の連続稼働 | 待機が中心で約 63 時間まで確認（再起動なし） |
| 3 日以上の連続稼働、負荷をかけた長時間試験 | **未検証** |
| 安定版からの復元、Debian を入れた後に純正の Android へ戻すこと | **通しでは未検証**（[導入と復旧](docs/install.md)） |

## 未検証・対象外

画面とタッチ（デバッグ表示のみ）、内蔵の Wi-Fi・Bluetooth、モバイル通信、GPS、センサー、カメラ、音声、サスペンド、OpenCL、CVP、
別の機種・別のファームウェア版・別のハブ。

## 使い方

1. [ビルド](docs/build.md) — PC（x86_64 の Linux）で UEFI とカーネルを作る
2. [導入と復旧](docs/install.md) — 書き込みの前に、**純正に戻す手段を先に用意する**
3. [運用](docs/operation.md) — 電源、充電、温度、ファイアウォール
4. [既知の問題](docs/known-issues.md)

経緯は記事に書いた: [Zenn（技術的な全体像）](https://zenn.dev/yokotoku/articles/38d70b71781037)、
[note（体験記）](https://note.com/yokotoku/n/n7702d58ba373)。変更点は [CHANGELOG.md](CHANGELOG.md)。

コメントにある `journal #N` や `docs/…` の一部は、作者の非公開の作業記録の番号・場所。

## 質問と不具合の報告

個人の記録として公開しているもので、サポートは約束できない。別の機種への対応の依頼には応えられない。
報告には、型番、ファームウェアの版、使ったビルドの名前、最後に見えた表示を書いてほしい。
**IMEI、シリアル番号、`efs` などの端末固有の領域、純正のファームウェアは貼らないこと。**

## 謝辞

[Project Silicium / Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)、[r8q-arch](https://github.com/sitsirK/r8q-arch)、
Linux カーネルの Qualcomm SM8250 の開発者、Samsung が公開した GPL のカーネルソース。
コードと文書の多くは AI（Claude）と共同で作成し、実機で確認した。ライセンスは [LICENSE.md](LICENSE.md)。
