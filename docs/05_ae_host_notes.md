# 05 AE ホスト挙動メモ（SDK の注意点・照合結果）

AE 公式 SDK ドキュメントは誤っていることがあるため、情報源ごとに信頼度を記録する。

信頼度: **実測** = 本プロジェクトの Probe で確かめた / **公式** = SDK ドキュメント・サンプル / **文献** = コミュニティ資料・OSS の記述 / **旧記録** = 旧プロジェクトの記述（品質が保証されないため未検証扱い） / **推論** = 理屈上そうなるはず

> 現時点で「実測」の項目は無い。旧記録・文献・推論の項目は、依存する機能に着手する前に Probe で実測へ格上げする。

主な情報源:
- 旧プロジェクト `../Fuchidori/docs/`（**参考のみ**。論点のヒントとして使い、結論は採用しない）
- AE SDK Community Docs: https://emlcpfx.github.io/ae-sdk-docs/
- prgpu: https://github.com/Exaecut/prgpu
- CR-LumaRamp: https://github.com/cr-market/CR-LumaRamp

---

## 1. 画素・アルファ

| 事実 | 信頼度 | 備考 |
|---|---|---|
| CPU 入力は Straight Alpha | 公式＋旧記録 | 要望とも一致。Probe で確定（P-11） |
| 8/16/32bpc の CPU 形式は ARGB32 / ARGB64 / ARGB128 | 公式 | |
| 16bpc の最大値は 32768（65535 ではない） | 公式＋文献 | |
| **GPU ワールドは Straight（CPU と同じ）** | **実測**（2026-10-12、AE 2025 25.6、CUDA） | 半透明のシェイプ（塗り 60%）とテキストで、GPU 経路をストレートとして扱うと CPU 経路との差が 6/255 を超える画素は 0。乗算済みとして扱うと縁の 5340 画素が暗くなった。コミュニティ資料の「Premultiplied」という訂正とは逆 |
| GPU のチャンネル順は BGRA（`PF_PixelFormat_GPU_BGRA128`）、行幅は rowbytes（16 の倍数でない幅では width×16 より大きい。例: 幅 450 で 7680、504 で 8192） | **実測** | 色の並びは CPU と一致したので BGRA で正しい |
| 32bpc を `saveFrameToPng` で保存すると RGB が 0.1 倍になる | 旧記録 | 真偽不明。テスト基盤を作るときに確認 |

## 2. 座標・トランスフォーム

| 事実 | 信頼度 | 備考 |
|---|---|---|
| 2D の連続ラスタライズ（シェイプ等）は、位置・スケール・回転適用後の画像が届く | 公式＋旧記録 | 要望の記述とも一致。P-10 で確認 |
| 3D レイヤーにはカメラ投影後の画像が届く | 旧記録 | F-3D の前提。P-10 で確認 |
| 通常レイヤー（フッテージ等）はトランスフォーム前（レイヤー空間）の画像が届く | 公式 | エフェクト→トランスフォームの順 |
| スライダー値はダウンサンプルで自動補正されない（ポイントは補正される） | 文献 | px 系スライダーに `downsample` 倍率を掛ける |
| ピクセルアスペクト比の補正が必要 | 文献 | |
| `AEGP_GetLayerToWorldXform` で4×4行列（親子・3D含む）を取得可能 | 文献 | **レンダースレッド（MFR）から呼んで安全か要実測** |
| レイヤーのトランスフォームはエフェクトのパラメータではないため、変化しても AE のキャッシュが無効化されない | 推論 | 追従機能を使うときは `PF_OutFlag2_I_MIX_GUID_DEPENDENCIES` で行列を GUID に混ぜる必要あり。要実測 |
| 画面外のシェイプ／テキストは、AE が画素を生成しないので取得できない | 旧記録 | P-09 で確認 |

## 3. SmartFX・バッファ

SDK サンプル（SmartyPants 等）と公式ガイドを基準に、Phase 2 で自前に設計する。検討すべき論点:
- PreRender データの確保方法と解放（`delete_pre_render_data_func`）。
- 入力リクエストを縁取りの到達半径だけ広げてチェックアウトする。
- `result_rect` / `max_result_rect` の決め方と、空矩形の扱い。
- AE がコンポ端で切った入力の端を「輪郭」と誤認しないこと（コンポ端に偽の縁取りが出ないか）。

## 4. スレッド・MFR

| 事実 | 信頼度 | 備考 |
|---|---|---|
| `PF_Iterate8Suite2::iterate_generic` で AE のワーカースレッドを使える | 公式 | 独自スレッドプールとの速度・MFR 下での挙動を Phase 1〜2 で比較して決める（D-14） |
| MFR では複数フレームが別 OS スレッドで同時に呼ばれる | 公式 | static / global の書き換え禁止 |
| モーションブラーのアキュムレータを static にすると MFR で競合 | 文献 | レンダーごとに確保 |

## 5. パラメータ・カスタム UI（グラデーションエディタ）

CR-LumaRamp とコミュニティ資料「ECW Multi-Stop Gradient Editor」を照合した結果:
- `PF_ADD_ARBITRARY2` で固定長の構造体（ストップ配列）を保存。Flatten/Copy/Compare/Interpolate を実装。
- 描画は Drawbot。グラデーション描画の命令が無いので 1px 幅の矩形を並べる。
- 色選択は `PF_AppColorPickerDialog`（AppSuite）。**ダイアログを開く前に Arbitrary のハンドルをロック解除すること**。
- 「選択中のストップ」の変更は値の変更（`CHANGED_VALUE`）にしない。Undo 履歴が汚れる。
- Compare では UI 状態（選択番号）を比較対象から外す。
- キーフレーム補間: ストップ数が同じならストップ同士を補間、違えば左を保持。
- Arbitrary の値が NULL で渡される罠がある（コミュニティ資料「Arb Param Value Is Always NULL」）。必ず NULL チェック。
- レンダーでは Arbitrary をチェックアウト→スタック上へコピー→即チェックイン（MFR 安全）。

## 6. GPU

詳細は [06](06_gpu.md)。重要な罠だけ:
- `PF_Cmd_GPU_DEVICE_SETUP` で `what_gpu` を見て、対応するフレームワークのときだけ `PF_OutFlag2_SUPPORTS_GPU_RENDER_F32` を返す。
- NVIDIA では AE が OpenCL を提示しない場合がある（文献）。CUDA が必須。
- AE 2025 では DirectX フラグも立てないと CPU にフォールバックするという報告（文献・**未確認**）。
- バッファの行幅は width ではなく stride（行パディングあり）。
- GPU バッファは `PF_NewWorld` ではなく GPU スイートで確保、`DisposeGPUWorld` で解放。
- CUDA と OpenCL のヘッダは `cuda_runtime.h` を先に include。
- 静的ランタイム（`/MT`）。CUDA にも `-Xcompiler=/MT`。
- AE の環境設定が「ソフトウェアのみ」だと CPU になる。キャッシュに残った CPU 結果に注意（パージしてから比較）。

## 7. PiPL・その他

- PiPL のフラグと `GlobalSetup` で返すフラグは一致させる（不一致だと警告）。
- `afterfx.exe -r` に空白を含むパスの JSX を渡すと実行されない（旧記録）。テスト自動化を作るときに確認。
- プラグインの配置先は MediaCore 共通フォルダ（`C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\`）か AE 本体の Plug-ins フォルダ。開発時は `dist/` へのリンクを置く。

## 8. 要実測リスト（GPU やトランスフォーム機能に着手する前に Probe で確かめる）

| # | 項目 | 関連 |
|---|---|---|
| P-01 | GPU ワールドの Straight / Premultiplied | NF-05 |
| P-02 | GPU チャンネル順、stride | NF-05 |
| P-03 | AE 2025 で CUDA / OpenCL / DirectX のどれが提示されるか、DirectX フラグの要否 | NF-05 |
| P-04 | `AEGP_GetLayerToWorldXform` をレンダー中に呼べるか、MFR 安全か → **実測済み（2026-12-10）**: SmartFX の PreRender で呼べる（57 回中 57 回成功）。aerender の MFR オン（6 スレッドが同時に読む）でも失敗なし、出力は MFR オフとビット単位で同じ。値はレイヤーの「位置 − アンカー × スケール」と一致（回転なしの 2D テキスト、30 回）。行は行ベクトル（p' = p·M、平行移動は 4 行目）。3D・回転・親子は未確認 | F-XF, F-3D, F-MB |
| P-05 | レイヤー変換変更時のキャッシュ無効化（GUID 混合） | F-XF |
| P-06 | 連続ラスタライズ層＋エフェクトでのモーションブラーの挙動、サブフレームで呼ばれるか | F-MB |
| P-07 | Compute Cache API で MFR 下のジオメトリキャッシュが機能するか | NF-01 |
| P-08 | レイヤーが連続ラスタライズかどうか（入力が変換済みか）の判定方法 | F-XF |
| P-09 | 画面外にはみ出したシェイプ／テキストの入力がどうなるか | 制約 |
| P-10 | 2D 連続ラスタライズ・3D レイヤーで、エフェクトに届く画像が変換済みか | F-XF, F-3D |
| P-11 | CPU 入力の Straight / Premultiplied、ビット深度ごとのピクセル形式 | F-ALP |

## 実測で分かったこと（2026-10-13）
- パラメータをドラッグしている間、AE は描き終わる前の古い描画に「中断してよい」（PF_ABORT が PF_Interrupt_CANCEL を返す）と合図する。描画が重いほど起きる。合図を無視して描き終えて成功として返すと、古いパラメータの結果が一瞬表示される（ユーザー報告の「キャッシュらしきもののチラつき」）。対応: 描画の段の間・島ごと・輪郭ごとに合図を確かめ、出ていれば処理をやめて PF_Interrupt_CANCEL を返し、出力には何も書かない。
- ドラッグ中の描画は 1 本のスレッドで順番に行われ、解像度は 1/1 のままだった（この環境・設定では低解像度の下書き描画は使われていなかった）。同じコンポの変化していないレイヤーのエフェクトも毎回描き直される。
- GPU 描画で AE が渡す CUDA ストリーム（`PF_GPUDeviceInfo::command_queuePV`）は非 null で、描画をまたいで同じ 1 本だった。
- 記録: `tools/debug/AE_with_Fuchidory_log.bat` で AE を起動すると、`logs/fuchidory_log.txt` に命令・事前計算・描画ごとの時刻、スレッド、パラメータの指紋、所要時間、エラー、中断の合図が残る。

## 描画の書き出し（キャプチャ、2026-10-14）
パラメータや AE が渡した画像を口頭でやり取りせずに済むよう、起動中の AE から描画 1 回分を丸ごとファイルに書き出せる（`src/host/fd_capture.h`）。
- 要求: `tools/debug/capture.ps1 [-Count N] [-Clear]` が `%LOCALAPPDATA%\Fuchidory\capture\request.txt`（中身 `count N`）を置く。AE 起動前の設定は不要。
- このファイルがある間、次の描画（どの Fuchidory でも、CPU・GPU どちらでも）を書き出す。N 回で `request_done.txt` に名前が変わり止まる。描画が起きないと書き出されないので、値を少し変える・時間を動かす・メモリを全消去するなどで描き直させる。
- 中身（`<時分秒>_<番号>`）: `.txt`（全パラメータを fd_cli の形式で＋座標変換 `aeFrame`/`W`＋`info_*`: CPU/GPU、画素形式、エフェクトの識別子、時間、解像度、入力・出力・作業領域の矩形、所要時間）、`_alpha_<w>x<h>.f32`（入力の不透明度）、`_src_….rgba`（入力、8bit）、`_ae_….rgba`（AE に返した結果、8bit、作業領域と同じ大きさ）。
- 再現: `fd_cli <id>.txt <id>_alpha_<w>x<h>.f32 <w> <h> out.rgba`（GPU 経路は `FD_CLI_ENGINE`＋`FD_CLI_GPUWORLD`）。`_ae` と画素ごとに比べられる。
- GPU 描画の画像はエンジンの `fdReadGpuWorld`（任意の関数、無ければ書き出さない）で読み出す。要求が無いときの負担はファイル属性の確認 1 回だけ。
- 以前の `FUCHIDORY_DUMP=<フォルダ>`（AE 起動前に設定）は「全描画を書き出す」として残した（ファイル名は上と同じ）。
