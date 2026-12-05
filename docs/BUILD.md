# ビルドと配布

[English](#english)

Visual Studio 2026 の「C++ によるデスクトップ開発」と Windows SDK、CMake 4.2 以上を用意します。公開リポジトリのルートで PowerShell を開いて実行します。ソースは `src/core` と `src/frontend`、回帰テストは `tests` にあります。

## Windows x64 アプリ

[公式 SDL 3.4.20 VC 開発パッケージ](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20) の `SDL3-devel-3.4.20-VC.zip` を展開します。`SDL3_DIR` には SDK 内の `cmake` ディレクトリを指定します。

```powershell
$sdl = 'C:/path/to/SDL3-3.4.20/cmake'
cmake --preset windows-x64-sdl "-DSDL3_DIR=$sdl"
cmake --build --preset windows-x64-sdl --config Release -- /m:1 /nr:false
ctest --preset windows-x64-sdl -C Release --output-on-failure
```

`acex1.exe`、`acex1-headless.exe`、`SDL3.dll` は `build/windows-x64-sdl/Release` に生成されます。ビルドと CTest に必要なデータはソースとテストに含まれています。アプリを使うときは [ROM と媒体を用意](USAGE.md) してください。

## SDL3 なしのヘッドレスビルド

```powershell
cmake --preset windows-x64 -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded
cmake --build --preset windows-x64 -- /m:1 /nr:false
ctest --preset windows-x64
```

この構成の実行ファイルは `build/windows-x64/Debug/acex1-headless.exe` です。

## Windows 向け配布 ZIP

SDL3 構成の Release をビルドしてから実行します。

```powershell
cpack --config build/windows-x64-sdl/CPackConfig.cmake -C Release -B out -D CPACK_PACKAGE_CHECKSUM=SHA256
```

`out/acex1-<version>-windows-x64.zip` にはアプリ、ヘッドレス版、SDL3 DLL、日英の資料、ライセンスが入ります。`<version>` は `CMakeLists.txt` の `project()` にあるバージョンです。

## GitHub Actions での公開

ブランチへの push で **Windows x64** が Release をビルドし、CTest の成功後に ZIP と SHA-256 ファイルを成果物として保存します。プルリクエストと手動実行でも同じビルドを確認できます。

1. `CMakeLists.txt` のバージョンを確定し、`.github/release-notes/vX.Y.Z.md` にリリース本文を用意します。
2. 公開するコミットをブランチに push し、その CI が成功するまで待ちます。
3. 同じコミットに `vX.Y.Z` タグを付け、GitHub に push します。

タグのワークフローは、同じコミットへのブランチ push で成功した CI の ZIP と SHA-256 ファイルを取得し、ファイル名とハッシュを照合してから公開します。成果物が期限切れの場合やタグとバージョンが一致しない場合は、リリースの作成に失敗します。タグ固有の本文ファイルがなければ `.github/release-notes/default.md` を使います。

## English

Install Visual Studio 2026 with the Desktop development with C++ workload, a Windows SDK, and CMake 4.2 or later. Run these commands in PowerShell at the root of the public repository. Source code is in `src/core` and `src/frontend`. Regression tests are in `tests`.

### Windows x64 application

Extract `SDL3-devel-3.4.20-VC.zip` from the [official SDL 3.4.20 release](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20). Set `SDL3_DIR` to the SDK's `cmake` directory.

```powershell
$sdl = 'C:/path/to/SDL3-3.4.20/cmake'
cmake --preset windows-x64-sdl "-DSDL3_DIR=$sdl"
cmake --build --preset windows-x64-sdl --config Release -- /m:1 /nr:false
ctest --preset windows-x64-sdl -C Release --output-on-failure
```

The build places `acex1.exe`, `acex1-headless.exe`, and `SDL3.dll` in `build/windows-x64-sdl/Release`. The source and tests contain the data needed for the build and CTest. To use the emulator, [supply your own ROMs and media](USAGE.md#english).

### Headless build without SDL3

```powershell
cmake --preset windows-x64 -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded
cmake --build --preset windows-x64 -- /m:1 /nr:false
ctest --preset windows-x64
```

This configuration produces `build/windows-x64/Debug/acex1-headless.exe`.

### Windows distribution ZIP

After building the SDL3 Release configuration, run the following command.

```powershell
cpack --config build/windows-x64-sdl/CPackConfig.cmake -C Release -B out -D CPACK_PACKAGE_CHECKSUM=SHA256
```

`out/acex1-<version>-windows-x64.zip` contains the application, headless tool, SDL3 DLL, Japanese and English documentation, and licenses. The version comes from `project()` in `CMakeLists.txt`.

### Publishing with GitHub Actions

On a branch push, **Windows x64** builds Release and uploads the ZIP and SHA-256 file after CTest passes. Pull requests and manual runs also exercise the build.

1. Set the version in `CMakeLists.txt` and prepare `.github/release-notes/vX.Y.Z.md`.
2. Push the release commit to a branch and wait for its CI run to pass.
3. Tag that same commit as `vX.Y.Z` and push the tag to GitHub.

The tag workflow fetches the ZIP and SHA-256 file from a successful branch-push CI run for the same commit. It checks the filenames and digest before publishing them. Expired artifacts or a tag that differs from the package version cause the release to fail. If the tag has no dedicated notes file, the workflow uses `.github/release-notes/default.md`.
