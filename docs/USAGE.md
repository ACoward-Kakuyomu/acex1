# acex1 の使い方

[English](#english)

## ROM とフォント

既定の探索先は実行ファイルの隣の `roms` フォルダーです。機種は既定で X1turbo Z です。システムメニューか `--x1`、`--turbo`、`--turbo-z` で選び、その機種に合う IPL を用意してください。

| 内容 | 既定のファイル名 | 指定オプション |
| --- | --- | --- |
| IPL | `ipl.x1` | `--ipl FILE` |
| 8×8 ANK（2,048 バイト） | `fnt0808.x1` または `font0808.x1` | `--font0808 FILE` |
| 8×16 ANK（4,096 バイト） | `fnt0816.x1` または `font0816.x1` | `--font16 FILE` |
| 純正漢字 ROM（各 32 KiB） | `kanji1.rom`〜`kanji4.rom` | `--kanji-dir DIR` |
| 互換 16×16 漢字フォント（306,176 バイト） | `FONT1616.x1` または `FNT1616.X1` | `--font1616 FILE` |

IPL は 4 KiB、32 KiB、または 1〜2,048 バイトの互換形式を読み込めます。短い IPL の未使用領域は `FFh` として扱います。純正漢字 ROM は 4 ファイルを同じフォルダーに置きます。互換漢字フォントと併用すると、純正 ROM が先頭の字形を供給します。

## 媒体と操作

- **ドライブ 0／1** で D88 と `.2d` を装着・排出します。連結 D88 は先頭のイメージを装着します。`.2d` は 327,680 バイトのヘッダーなしイメージに対応し、2HD D88 は X1turbo／Z で使えます。
- ディスク起動はドライブ 0 に装着して **End** または **システム → ハードリセット** を選びます。書き込みは装着中のイメージに保持されます。交換・排出・終了の前に、**D88 のコピーを保存...** で新規ファイルに保存できます。
- **テープ** メニューは 8 kHz の X1 TAP の読み取り専用再生に対応します。装着してハードリセットし、IPL のメニューからテープを選びます。
- **システム** で機種を切り替えると IPL から再起動し、装着済みの媒体とディスク書き込みを引き継ぎます。2HD を装着している場合は排出してから初代 X1 に切り替えてください。
- **表示 → 全画面表示** で全画面に切り替えます。全画面ではカーソルが隠れ、右クリックで媒体操作、機種選択、拡大設定、全画面解除を行えます。**F12** で通常速度と全力駆動を切り替えます。
- 矢印、F1〜F5、テンキー、Page Up／Down（ROLL UP／DOWN）を使えます。SDL3 が認識したゲームパッドは空いている X1 のジョイスティックポート 1、2 に割り当てられます。方向は十字キーか左スティック、ボタン 1 と 2 は下と右の正面ボタンです。

## 起動オプション

```powershell
.\acex1.exe --x1 --ipl .\roms\original.x1 --font0808 .\roms\fnt0808.x1 --drive .\media\boot.2d
.\acex1.exe --turbo-z --lang ja --drive .\media\boot.d88 --drive1 .\media\data.d88
```

`--drive` はドライブ 0、`--drive1` はドライブ 1、`--tape` はカセットに装着します。`--lang auto|ja|en` で表示言語を選べます。既定の `auto` は OS の優先言語から日本語または英語を選び、該当しない場合は英語を使います。

`acex1-headless.exe` は指定した T-state まで実行します。`--trace` でバストレース、`--frame` で PPM、`--audio` で WAV を出力できます。`--disk-image N` でドライブ 0 の連結 D88 のメンバーを 1 から指定し、`--disk-out FILE` で新規 D88 に保存できます。

```powershell
.\acex1-headless.exe 40000000 --x1 --ipl .\roms\original.x1 --font0808 .\roms\fnt0808.x1 --drive .\media\boot.2d --frame .\boot.ppm
```

## 対応範囲

ディスクの回転や映像のタイミングは近似です。セーブステート、カセット録音、TV・カセットのタイマー予約の実行、X1twin の PC エンジン機能は未対応です。ゲストの時計とタイマー割り込みは仮想時刻で進みます。

## English

### ROMs and fonts

The default search location is the `roms` folder next to the executable. X1turbo Z is the default model. Select another model in the System menu or with `--x1`, `--turbo`, or `--turbo-z`, and supply an IPL for that model.

| Contents | Default filename | Override |
| --- | --- | --- |
| IPL | `ipl.x1` | `--ipl FILE` |
| 8×8 ANK font (2,048 bytes) | `fnt0808.x1` or `font0808.x1` | `--font0808 FILE` |
| 8×16 ANK font (4,096 bytes) | `fnt0816.x1` or `font0816.x1` | `--font16 FILE` |
| Original kanji ROMs (32 KiB each) | `kanji1.rom` through `kanji4.rom` | `--kanji-dir DIR` |
| Compatible 16×16 kanji font (306,176 bytes) | `FONT1616.x1` or `FNT1616.X1` | `--font1616 FILE` |

Supported IPL sizes are 4 KiB, 32 KiB, and 1–2,048 bytes for compatible IPLs. Unused bytes in a short IPL read as `FFh`. Put all four original kanji ROMs in the same folder. If both kanji formats are present, the original ROMs provide the first set of glyphs.

### Media and controls

- Use **Drive 0 / Drive 1** to mount or eject D88 and `.2d` images. A multi-image D88 mounts its first image. The `.2d` format is a 327,680-byte headerless image. X1turbo and X1turbo Z support 2HD D88 images.
- To boot a disk, mount it in Drive 0 and press **End** or choose **System → Hard Reset**. Writes are retained in memory while the image is mounted. Use **Save D88 copy...** to keep them in a new file before swapping or ejecting the disk or closing the program.
- The **Tape** menu supports read-only playback of 8 kHz X1 TAP files. Mount the tape, hard-reset, and choose tape boot in the IPL menu.
- Changing the model in **System** restarts from IPL and carries over mounted media and disk writes. Eject any 2HD media before switching to the original X1.
- Choose **View → Fullscreen** for fullscreen mode. The pointer stays hidden during emulation. Right-click for media, model, scaling, and exit controls. Press **F12** to toggle normal and full speed.
- The keyboard supports arrow keys, F1–F5, the numeric keypad, and Page Up / Down (ROLL UP / DOWN). SDL3 gamepads occupy available X1 joystick ports 1 and 2. Use the D-pad or left stick for directions and the bottom and right face buttons for buttons 1 and 2.

### Startup options

```powershell
.\acex1.exe --x1 --ipl .\roms\original.x1 --font0808 .\roms\fnt0808.x1 --drive .\media\boot.2d
.\acex1.exe --turbo-z --lang en --drive .\media\boot.d88 --drive1 .\media\data.d88
```

`--drive` mounts Drive 0, `--drive1` mounts Drive 1, and `--tape` mounts a cassette. Choose the display language with `--lang auto|ja|en`. The default `auto` chooses Japanese or English from the operating system's preferred languages and falls back to English.

`acex1-headless.exe` runs for the given number of T-states. Use `--trace` for a bus trace, `--frame` for a PPM image, and `--audio` for WAV output. `--disk-image N` selects a member of a multi-image D88 in Drive 0, with numbering starting at 1. `--disk-out FILE` saves that member to a new D88 file.

```powershell
.\acex1-headless.exe 40000000 --x1 --ipl .\roms\original.x1 --font0808 .\roms\fnt0808.x1 --drive .\media\boot.2d --frame .\boot.ppm
```

### Compatibility

Disk rotation and video timing are approximate. Save states, cassette recording, scheduled TV and cassette actions, and the X1twin's PC Engine hardware are outside the current implementation. The guest clock and timer interrupts follow virtual time.
