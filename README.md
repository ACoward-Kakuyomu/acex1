# acex1

[English](#english)

acex1 は Windows x64 向けの SHARP X1 シリーズエミュレーターです。初代 X1、X1turbo、X1turbo Z に対応しています。

- テキスト・PCG・漢字・ビットマップ表示。X1turbo の 400 ライン表示と X1turbo Z の 4,096 色表示に対応
- 2 ドライブの D88・ヘッダーなし `.2d`、turbo 系の 2HD D88、X1 TAP の再生
- PSG と CZ-8BS1（YM2151）、キーボードと SDL3 対応ゲームパッド
- ウィンドウと全画面、End でハードリセット、F12 で全力駆動の切り替え

## はじめに

1. Windows x64 用 ZIP を展開します。ソースから作成する場合は [ビルド手順](docs/BUILD.md) を参照してください。
2. `acex1.exe` の隣に `roms` フォルダーを作り、用意した IPL と 8×8 フォントを `ipl.x1` と `fnt0808.x1` の名前で置きます。
3. `acex1.exe` を起動します。既定は X1turbo Z です。別の機種は **システム** メニューで選べます。
4. ディスクから起動するには、**ドライブ 0 → ディスクを装着...** でイメージを開き、**End** を押します。

IPL、フォント、ソフトウェアの媒体イメージは各自で用意してください。

- [使い方・ROM 配置・対応形式](docs/USAGE.md)
- [ビルド・テスト・Windows ZIP](docs/BUILD.md)
- [MIT ライセンス](LICENSE)と[コードの由来・第三者ソフトウェア](THIRD_PARTY_NOTICES.md)

## English

acex1 is a SHARP X1 series emulator for Windows x64. It supports the original X1, X1turbo, and X1turbo Z.

- Text, PCG, kanji, and bitmap graphics, including 400-line display on X1turbo and 4,096-color display on X1turbo Z
- Two drives for D88 and headerless `.2d` images, 2HD D88 on turbo models, and X1 TAP playback
- PSG and CZ-8BS1 (YM2151) audio, keyboard input, and SDL3-compatible gamepads
- Windowed and fullscreen display, End for hard reset, and F12 to toggle full speed

### Getting started

1. Extract the Windows x64 ZIP. To create it from source, see the [build instructions](docs/BUILD.md#english).
2. Create a `roms` folder next to `acex1.exe`. Put your IPL and 8×8 font there as `ipl.x1` and `fnt0808.x1`.
3. Launch `acex1.exe`. X1turbo Z is the default. Choose a different model in the **System** menu.
4. To boot from disk, choose **Drive 0 → Mount disk...**, open the image, and press **End**.

Supply your own IPL, fonts, and software media images.

- [Usage, ROM layout, and supported formats](docs/USAGE.md#english)
- [Build, test, and Windows ZIP](docs/BUILD.md#english)
- [MIT License](LICENSE) and [code origins and third-party software](THIRD_PARTY_NOTICES.md#english)
