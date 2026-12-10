# 引き継ぎメモ

`/clear` の後や別のセッションで再開するときは、ここの「再開の手順」から読む。区切りごとに更新して commit・push する。

## 再開の手順（最新: 2026-12-10）

### 利用者の指示（2026-12-10、離席中）

- 利用者は離席中で、選択肢を出しても答えられない。**利用者の判断が要らない作業を全部終わらせる**。判断が要るものは止まらずに「回答待ち」に書いて先へ進む。
- 5 時間枠の上限で止まったら、このメモを更新して commit・push し、利用者の指定のコマンド（`wt -w 0 new-tab ...`、会話の記録にある）で再開の予約を立てる。
- commit・push・作業ブランチの main へのマージは Claude の判断でよい（利用者の指示）。

### 決まったこと（2026-12-10、利用者）

- AE の試験は DupliX と同じ方式（docs/13）。`tests/ae/*` は自由に回してよい。利用者の AE が開いているときは回さない。
- 速さの目標: **GPU・フル画質で、Fuchidory 1 回の描画（エフェクト 1 つ分）がプラグインの中で 10 ms 以下**。テスト aep（1920×1080）で測る。
- A（D-69）: 8 bpc のプロジェクトでは、GPU でも入力を 8 bit に揃える（16・32 bpc はそのまま）。
- B: 網点の単精度の差（同じ入力で 5 画素、最大 255/255）を直す。
- 試験: **1 フレームごとにパラメータの組み合わせが切り替わるコンプ**を作り、それで計測と比較をする（極端な縁の太さ、色々な組み合わせ、トリミング、破線、t を数十フレーム動かし続ける など）。

### 進め方（この順）

1. A: GPU の入力を 8 bit に揃える（`FdGpuWorlds::inLevels`、エンジン API 4）。← いまここ
   - コードは書いた（ブランチ `feat/gpu-inlevels`、commit 済み・未検証）: `src/gpu/fd_cuda.cu` の `inLevel()`（`kExtractAlpha`・`kComposite`）、`fd_cuda.h` の `CompositeParams::inLevels`、`fd_engine_api.h`（API 4、`FdGpuWorlds::inLevels`）、`fd_engine.cpp`、`fuchidory.cpp`（`extra->input->bitdepth == 8` で 255、ログに `bpc`・`levels`、書き出しに `gpu_in_levels`）、`fd_cli.cpp`（`gpu_in_levels` を読む、`FD_CLI_INLEVELS` で上書き）。
   - 12/10 9 時台、5 時間枠 93% で止めた（リセット 12/10 12:50）。`build.ps1` は通った（約 12 分、CUDA のヘッダーの変更で fd_cuda.cu の作り直しが重い）。`dist/` は API 4 の新しいもの。
   - 12/10 の次のセッションは開始時点で 5 時間枠 98% だったため、作業せずに予約だけ立てて終えた。開始時の作業ツリーには未 commit の変更があった（`.gitignore`、`README.md`、`docs/13`、`docs/results/phase-1.md`、`src/host/fd_engine_loader.*`、`src/host/fuchidory.cpp`、`tests/ae/*`、`tools/ae/*`、`tools/aefonts/*`）。再開したら最初に `git diff` で中身を確かめ、前のセッションの作業なら commit する。
   - **次の 1 手: `pwsh tests/ae/run_test9.ps1` を回す。** GPU の描画で `bitdepth` が本当に 8 で来るか（ログの `bpc`）を test9 で確かめる。32 で来るなら AEGP の `AEGP_GetProjectBitDepth` に替える → フレーム 0 の CPU と GPU の差が消えることを確認 → `check_test9.py` の KNOWN を外す → docs/09 に D-69 → main にマージ。
2. B: 網点の GPU の単精度の境目を直す（CPU と同じ判定に）。
3. 組み合わせの試験（sweep）を作る。最適化の前の基準（CPU・GPU の出力と時間）を取る。
4. 最適化（10 ms）。各経路の出力が基準とビット単位で同じことを確かめながら。
   - 分かっていること: エンジンだけ（fd_cli の GPU 経路）で 1 回 4〜59 ms、AE の中では 9〜830 ms。AE の中でだけかかる分（初回の準備・ログ・AE の GPU 処理との取り合いなど）とエンジン自体の両方。
5. 記録（docs/results/phase-1.md、docs/09、README）。

### 回答待ち（利用者）

- なし（上の 3 つは 12/10 に回答済み）。

### 気を付けること

- 最適化の前の基準: `build/test/golden_20261210/`（test9 の CPU・GPU の 9 フレームと全描画の書き出し、git の対象外）。A・B で GPU の出力は変わる（意図どおり）。CPU の出力は変わらないこと。
- 速さを変える直しで結果を変えない（利用者の決まり）。見つけた違和感は不具合として扱う。
- テスト aep のフォント: `TsukuGo;筑紫ゴシック;RaglanPunch;ラグランパンチ`（docs/13 の 4.3）。
