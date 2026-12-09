# 07 ビルドとフォルダ構成

## ツールチェーン（この PC で確認済み）

| 項目 | 内容 |
|---|---|
| コンパイラ | Visual Studio 2022（Build Tools 17.14）, x64 |
| CMake | VS 同梱版 |
| AE SDK | `C:\AfterEffectsSDK\ae25.6_61.64bit.AfterEffectsSDK`（存在を確認済み。Adobe 配布物） |
| CUDA | 12.2 / 13.3 インストール済み（どちらを使うかは [06](06_gpu.md)） |
| GPU | NVIDIA GeForce RTX 3060 |
| After Effects | 2023 / 2024 / 2025 がインストール済み。対象は 2025 (25.6) |

## フォルダ構成（案）

```
Fuchidory/
├─ README.md
├─ CMakeLists.txt
├─ cmake/                 PiPL リソース生成ルールなど
├─ docs/                  設計書・仕様書（本ドキュメント群）
├─ src/
│  ├─ host/               AE との接続部（コマンド処理、パラメータ、SmartFX、GPU 受付）
│  ├─ ui/                 グラデーションエディタ（カスタム UI）
│  ├─ geometry/           ①〜④ 輪郭検出・加工・中心線・弧長（AE に依存しない C++）
│  ├─ kernels/            ⑤〜⑧ 共通カーネル（CPU / CUDA / OpenCL 共用ヘッダ）
│  ├─ cpu/                CPU 実行（iterate_generic で並列化）
│  ├─ cuda/               CUDA 起動部
│  └─ opencl/             OpenCL 起動部
├─ third_party/
│  └─ clipper2/           Clipper2（Boost Software License）
├─ tests/                 単体テスト（AE 不要）
├─ tools/
│  ├─ bench/              ベンチマーク（画像を読み、各段の時間を計測）
│  └─ ae/                 AE 実機テスト用 JSX と PowerShell
├─ build/                 ビルド中間物（git 管理外）
└─ dist/                  完成した Fuchidory.aex（git 管理外）
```

設計上の約束:
- `geometry/` と `kernels/` は AE SDK のヘッダを include しない（単体テスト・ベンチ・GPU と共有するため）。
- AE 固有の処理（スイート取得、ハンドル、ワールド、チェックアウト）は `host/` だけに置く。

## ビルド手順（予定）

```powershell
$sdk = 'C:\AfterEffectsSDK\ae25.6_61.64bit.AfterEffectsSDK'
cmake -S . -B build -G 'Visual Studio 17 2022' -A x64 -DAESDK_ROOT="$sdk"
cmake --build build --config Release
# → dist/Fuchidory.aex
```

- 静的ランタイム `/MT`（CUDA も `-Xcompiler=/MT`）。
- PiPL（`.r`）は SDK サンプルの vcxproj のカスタムビルド手順（cl で前処理 → PiPLtool → .rc）を CMake で再現する。
- 開発時は AE のプラグインフォルダに `dist/Fuchidory.aex` へのシンボリックリンクを置く。

## 実際の構成とビルド（2026-10-12、上の「案」より優先）

| 場所 | 中身 |
|---|---|
| `src/core/` | 描画エンジン本体（AE に依存しない C++。輪郭・オフセット・パス表・色・ラスタライズ） |
| `src/gpu/` | CUDA カーネル（`fd_cuda.cu`、nvcc で直接コンパイル） |
| `src/engine/` | エンジンの C インターフェース（`fd_engine_api.h`、実装 `fd_engine.cpp`、`fd::Params`→`FdParamsC` 変換 `fd_engine_params.h`） |
| `src/host/` | AE との接続部（`fuchidory.cpp`、PiPL、エンジン読み込み `fd_engine_loader`） |
| `tools/bench/fd_cli.cpp` | 比較・計測用 CLI（`FD_CLI_CUDA=1` で CUDA 補助、`FD_CLI_ENGINE=<dll>` でエンジン DLL 経由、`FD_CLI_K1OLD=1` で輪郭を D-68 以前の方式と比較）。AE からの書き出し（`src/host/fd_capture.h`）をそのまま読める（`aeFrame`・`aeSource`） |
| `tools/debug/capture.ps1` | 起動中の AE に、次の N 回の描画の書き出しを頼む（docs/05 末尾） |
| `dist/Fuchidory.aex` | AE が読むプラグイン |
| `dist/engine/FuchidoryEngine.dll` | 開発時のエンジン（ホットリロード対象） |

ビルド: `.\build.ps1`（全部）／`.\build.ps1 -Target FuchidoryEngine`（エンジンだけ）／`-Target fd_cli`。

### ホットリロード（D-63）

- CMake オプション `FD_HOT_RELOAD`（既定 ON）。ON のとき描画は `dist/engine/FuchidoryEngine.dll` にあり、.aex は描画のたびに DLL の更新日時を確認し、新しければ `%TEMP%\FuchidoryEngine\engine_<日時>_<pid>.dll` に複製して読み込む（元の DLL はロックされないので、AE 起動中でも上書きビルドできる）。
- AE 起動中にできること: `.\build.ps1 -Target FuchidoryEngine` → AE でパラメータを少し動かす（またはキャッシュを消す）と新しいエンジンで描き直される。
- AE の再起動が必要な変更: パラメータの追加・変更、PiPL、`src/host/` の変更、`fd_engine_api.h` の関数・構造体の変更（`FD_ENGINE_API_VERSION` を上げる。食い違うと読み込みを拒否してエラー表示）。
- 配布用: `cmake -DFD_HOT_RELOAD=OFF` でエンジンを .aex に静的リンク（DLL 不要）。

## 名前

| 項目 | 案 |
|---|---|
| 表示名 | Fuchidory |
| match name | 要決定（D-13）。旧プロジェクトの `YK Fuchidori` とは別名にする |
| カテゴリ | 要決定（D-13） |

## バージョン管理

現在フォルダは git 管理されていない。設計書の変更履歴を残すため、`git init` を推奨（実行は指示があってから）。
