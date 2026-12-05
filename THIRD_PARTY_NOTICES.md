# コードの由来と第三者ソフトウェア

[English](#english)

## 姉妹プロジェクト

ace88 と acesms に由来する ACoward のコードは acex1 の一部として、ルートの [MIT ライセンス](LICENSE) で配布します。

- **ace88** の開発版 `88ab67c` から Z80 統合コード、D88 処理、SDL3 フロントエンドやビルドの一部を移植しています。 [ace88](https://github.com/ACoward-Kakuyomu/ace88)
- **acesms** の Z80 レジスタ処理と 8 ビット ALU は ace88 を経由して取り込んでいます。 [参照コミット `f1e39b3`](https://github.com/ACoward-Kakuyomu/acesms/commit/f1e39b372aaf36dffdc7da69768137059a332795)

## 外部ライブラリ

- **floooh/chips** の Z80 T-state デコーダーに、acesms 由来のレジスタ処理と ALU を呼ぶ改変が入っています。 [上流コミット `7ef8776`](https://github.com/floooh/chips/commit/7ef8776f637a6424ac615da64de6b968b06de791) · [zlib/libpng ライセンス](third_party/chips/LICENSE)
- **ymfm** は YM2151 と PSG の実装に使用しています。 [上流コミット `81aec25`](https://github.com/aaronsgiles/ymfm/commit/81aec25ccbb98f4873a255f7551ac4dadac59b4a) · [BSD 3-Clause ライセンス](third_party/ymfm/LICENSE)
- **SDL3** は公式の 3.4.20 VC 開発パッケージを使います。Windows 向けバイナリ ZIP には zlib ライセンスを `SDL3-LICENSE.txt` として収録します。 [SDL3 3.4.20](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20)

## English

### Sister projects

ACoward's code from ace88 and acesms is distributed as part of acex1 under the root [MIT License](LICENSE).

- **ace88** development revision `88ab67c` provided the Z80 integration, D88 handling, and parts of the SDL3 frontend and build setup. [ace88](https://github.com/ACoward-Kakuyomu/ace88)
- **acesms** provided the Z80 register handling and 8-bit ALU through ace88. [Reference commit `f1e39b3`](https://github.com/ACoward-Kakuyomu/acesms/commit/f1e39b372aaf36dffdc7da69768137059a332795)

### External libraries

- **floooh/chips** provides the Z80 T-state decoder, modified to call the acesms-derived register handling and ALU. [Upstream commit `7ef8776`](https://github.com/floooh/chips/commit/7ef8776f637a6424ac615da64de6b968b06de791) · [zlib/libpng license](third_party/chips/LICENSE)
- **ymfm** provides the YM2151 and PSG implementations. [Upstream commit `81aec25`](https://github.com/aaronsgiles/ymfm/commit/81aec25ccbb98f4873a255f7551ac4dadac59b4a) · [BSD 3-Clause license](third_party/ymfm/LICENSE)
- **SDL3** comes from the official 3.4.20 VC development package. The Windows binary ZIP includes its zlib license as `SDL3-LICENSE.txt`. [SDL3 3.4.20](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20)
