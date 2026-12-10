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

1. A: GPU の入力を 8 bit に揃える（`FdGpuWorlds::inLevels`、エンジン API 4）。**済み（12/10、main にマージ）。** test9 PASS、フレーム 0 は 7400 画素・最大 230/255 → 105 画素・最大 1/255。CPU は基準とビット単位で同じ。記録は docs/09 D-69・docs/results/phase-1.md。
   - コード: `src/gpu/fd_cuda.cu` の `inLevel()`（`kExtractAlpha`・`kComposite`）、`fd_cuda.h` の `CompositeParams::inLevels`、`fd_engine_api.h`（API 4、`FdGpuWorlds::inLevels`）、`fd_engine.cpp`、`fuchidory.cpp`（`extra->input->bitdepth == 8` で 255、ログに `bpc`・`levels`、書き出しに `gpu_in_levels`）、`fd_cli.cpp`（`gpu_in_levels` を読む、`FD_CLI_INLEVELS` で上書き）。
   - 12/10 9 時台、5 時間枠 93% で止めた（リセット 12/10 12:50）。`build.ps1` は通った（約 12 分、CUDA のヘッダーの変更で fd_cuda.cu の作り直しが重い）。`dist/` は API 4 の新しいもの。
   - 12/10 の次のセッションは開始時点で 5 時間枠 98% だったため、作業せずに予約だけ立てて終えた。開始時の作業ツリーには未 commit の変更があった（`.gitignore`、`README.md`、`docs/13`、`docs/results/phase-1.md`、`src/host/fd_engine_loader.*`、`src/host/fuchidory.cpp`、`tests/ae/*`、`tools/ae/*`、`tools/aefonts/*`）。リセット後に見ると差分はなく、改行コードだけの差だった（片付け済み）。5 時間枠の止めは 90% に変えた（利用者、12/10）。
2. B: 網点の GPU の単精度の境目を直す（CPU と同じ判定に）。**調べた結果、見える差は出ていない（12/10）。** 以前の「255/255」は `fd_cli` の CPU と GPU に違う入力を渡していたため（不透明度 0 の画素の RGB、見た目は同じ）。入力を揃えると 112 画素・最大 1/255、網点が出たり消えたりする画素は 0。詳しくは docs/results/phase-1.md の D-69 の節。コードは変えていない。
   - GPU の網点のマスの計算は単精度（`fd_k_halftone.h` の `fd_k12_cell`: 標本を取る画素の `floor`、`0.003` のしきい値、半径の表の番号）。座標 1500 前後で単精度の刻みは約 1e-4 なので、理屈の上では標本の画素が CPU と変わることがある。sweep で同じ入力のまま網点が出たり消えたりする例が見つかったら、それを再現例にして倍精度に直す（`FD_SINGLE` の書き方、`fd_k_path.h` の `wD` と同じ形）。
   - test9 の GPU で、基準よりフレーム 3・4 が各 1 画素 1/255 違った（原因未確定、D-69 の丸めの影響と思われる）。`fd_cli` の GPU は同じ入力で毎回同じ。test9 を `-Dump` で回して、変わった描画を `FD_CLI_INLEVELS=0` と `255` で描き直せば確かめられる。
3. 組み合わせの試験（sweep）を作る。最適化の前の基準（CPU・GPU の出力と時間）を取る。**済み（12/10、main にマージ）。** 記録は docs/results/phase-1.md の「組み合わせの試験」、docs/09 D-70、docs/13。
   - 作った: `tests/ae/sweep_setup.jsx`・`run_sweep.ps1`（71 フレーム: 41 通りの組み合わせ＋動き 30 フレーム、2 枚重ねのレイヤー、毎フレーム 0.37 画素ずつ動く）、`render_pair.ps1`（test9 と共用の aerender 2 回）、`check_test9.py`（引数でフレーム数・名前・画像の場所。**TIFF の不透明度を読むようにした**: AE の TIFF は 4 つ目が「種類の指定なし」で、PIL が捨てていた。乗算済みの色と不透明度で比べる）。
   - **A ドライブの空きは約 600 MB しかない**（12/10、sweep の `-Dump` で一度いっぱいになり aerender が「ディスク容量が不足」で止まった）。sweep の画像は `%LOCALAPPDATA%\fuchidory_test\sweep`（C、空き 80 GB）に書く。`-Dump` も大きいので気を付ける。出力モジュールの形式はスクリプトからは変えられない（読み取り専用、PNG にできない）。
   - 見つけて直した: **多角形化の「動き」で aerender が止まる**（`QueryDynamicFlags` が立てる `PF_OutFlag_NON_PARAM_VARY` を GlobalSetup・PiPL で宣言していなかった。AE のエラー「effect cannot set flag bits ... not set in the PiPL」）。commit 済み（`feat/sweep`）。
   - 直した: **すき間 0 の破線の継ぎ目に筋**（D-70、`fd_k_path.h` の 'blend': 足ごとに 2 番目に近い区間の覆い具合も、道に沿って重ならなければ足す）。CPU で 1450 画素 → 継ぎ目は 1 か所（小さな穴、オフセット 13 のときだけ、原因未確定）。残りの 7 画素は破線を使わない線との以前からの差（オフセットで動かない、凹んだ角の先など）。GPU と CPU は同じ入力でビット単位で同じ。test9 PASS（CPU はフレーム 6 の 2 画素だけ変わった、継ぎ目が埋まる向き）、sweep PASS、frame 24 を目で確認。
   - 残り（急がない）: 'stack'（重なり: 順に重ねる）の破線にも同じ筋が出るはず（未対応、sweep に stack＋すき間 0 の組み合わせを足して確かめる）。小さな穴の継ぎ目 1 か所。
   - 基準: `%LOCALAPPDATA%\fuchidory_test\golden_20261210_d70`（sweep・test9 の CPU・GPU の全フレームとログ、1.3 GB）。最適化はこれとビット単位で比べる。
4. 最適化（10 ms）。各経路の出力が基準とビット単位で同じことを確かめながら。← いまここ
   - 12/10 に測ったこと: (1) コードを変えずに test9・sweep を回し直すと、CPU・GPU とも全フレームが基準とビット単位で同じ（AE の中でも決まった結果）→「基準とビット単位で同じ」を合格の条件にできる。(2) 基準のログで、GPU の 1 回は test9 の中央値で全体 33.6 ms = エンジン 24.5 ms ＋ それ以外 6.9 ms。sweep は 68.2 = 47.1 ＋ 8.6。(3) test9 のダンプ（`build/test/test9/dump_gpu`、今のコード）を fd_cli（エンジン DLL・GPU の世界・5 回の最小）で描くと 3.6〜56.5 ms（大きい文字 1350×238 で約 30 ms）。AE の中の時間とほぼ同じで、違うのはプロセスで最初の描画（AE 55 ms / fd_cli 12 ms）と、重ねた 2 つ目の網点（AE 192 ms / fd_cli 29 ms、原因未確定）。(4) 段階ごと（`FD_PROFILE=1 FD_CLI_CUDA=1`、同期あり）、大きい文字: 輪郭 4〜5 ms、縁の形（`offset`、29 回）合計 19〜20 ms、画素 25〜27 ms（島 13 個を 1 つずつ: `path.device` 12〜14、`path.raster` 5〜6、`path.upload` 2〜3）。
   - (5) Nsight Systems（`C:\Program Files\NVIDIA Corporation\Nsight Systems 2026.1.3\target-windows-x64\nsys.exe profile -t cuda`、fd_cli のエンジン・GPU の世界の経路、大きい文字 11 回）: **GPU のカーネルの合計は 1 回 3.2 ms だけ**（kK2 ラスタ 2.3 ms、kPath67 0.3、kPathBand 0.3、kK1 0.17 ...）。描画は約 28 ms なので GPU は 9 割待っている。1 回あたり同期の `cudaMemcpy` 約 194 回 × 46 µs ≒ 9 ms、カーネルの起動 70 回 × 40 µs ≒ 2.8 ms、`cudaMallocAsync` 47 回（Accel を描画ごとに作り直すため）。残りは CPU の計算（輪郭のつなぎ、縁の形＝clipper、表・ラスタの部品）。
   - 手を付けた（12/10、未検証・ブランチ `feat/gpu-async-upload`）: 転送をスレッドごとのピン留めの中継バッファ＋`cudaMemcpyAsync` に（`fd_cuda.cu` の `upload()`）。送るバイトと順番は同じ。確かめ方: `bash <scratchpad>/runall.sh <dir>` 相当（test9 の GPU のダンプ 19 個を fd_cli で描く、5 回の最小）を変更前（合計 391 ms）と比べ、出力がビット単位で同じこと、そのあと test9・sweep を回して基準 `golden_20261210_d70` とビット単位で同じこと。
   - 次の候補: Accel を描画ごとに作らずスレッドごとに残す（`cudaMallocAsync` と最初の確保）、kK2 の 1 行 1 スレッド（並べ方を変えると足し算の順が変わるので、行の中の順は保つ）、CPU 側の縁の形（clipper、`offset`）と輪郭のつなぎ。
   - （以前の案）sweep と test9 の GPU の描画のうち遅いもの（プラグインのログの `gpu end ... total`、最大 566 ms）を並べ、`-Dump`（C に書くように `FUCHIDORY_DUMP` を C の場所へ）で取り出し、`fd_cli`（`FD_CLI_ENGINE` + `FD_CLI_GPUWORLD`、`FD_CLI_REPS`）で段階ごとの時間（`fd::Prof`）を測る。AE の中でだけかかる分（初回・ログ・待ち）とエンジン自体を分けて、大きい順に手を付ける。
   - 分かっていること: エンジンだけ（fd_cli の GPU 経路）で 1 回 4〜59 ms、AE の中では 9〜830 ms。AE の中でだけかかる分（初回の準備・ログ・AE の GPU 処理との取り合いなど）とエンジン自体の両方。
5. 記録（docs/results/phase-1.md、docs/09、README）。

### 回答待ち（利用者）

- 網点を CPU と GPU でビット単位まで揃えるか（12/10）。いまは見える差がない（最大 1/255）。揃えるには、網点のマスの計算を GPU でも倍精度にする必要がある。マスは数千個なので遅くなるのは少しの見込みだが、10 ms の目標とは逆向き。**おすすめ: 今は揃えず、sweep で網点の出る・出ないの食い違いが見つかったときだけ直す。** 回答が来るまではこのおすすめで進める。
- 段階（Step）の補間の色の切れ目で、CPU と GPU が 1 画素食い違う（sweep の frame 15、133/255、12/10）。グラデの位置（線からの距離）が GPU では単精度のため、切れ目ちょうどの画素の色が変わる。揃えるには、その位置を出す計算全体（K4・K6）を GPU でも倍精度にする必要があり、重く大きな変更。**おすすめ: 今は揃えず、判定では既知の差として数だけ出す**（`check_test9.py` の KNOWN）。網点と同じ種類の「単精度の境目」なので、まとめて方針を決めるのがよい。

### 気を付けること

- 最適化の前の基準: `%LOCALAPPDATA%\fuchidory_test\golden_20261210_d70`（D-69・D-70 の後）。古い `build/test/golden_20261210/`（D-69 の前、ダンプ付き）も残してある。
- A ドライブの空きは約 600 MB。大きな書き出しは C へ（docs/13 の 4.5）。
- 速さを変える直しで結果を変えない（利用者の決まり）。見つけた違和感は不具合として扱う。
- テスト aep のフォント: `TsukuGo;筑紫ゴシック;RaglanPunch;ラグランパンチ`（docs/13 の 4.3）。
