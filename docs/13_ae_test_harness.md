# 13 AE の自動試験（見えない AE ＋ aerender）

After Effects 上の確認を、利用者の画面に AE を出さずに自動で行う仕組み。
**DupliX（`../DupliX`）の方式をそのまま使う**（利用者の決定、2026-12-10）。原本は DupliX の `docs/ae-test-harness.md`。
この文書は Fuchidory での部品の場所と使い方、DupliX の文書から引き継いだ注意点、Fuchidory で新しく分かったことをまとめる。
以前の方式（画面に AE を出して `-r` で動かし、クラッシュ修復の画面に Enter を送る）は使わない。

## 1. 流れ

```
build.ps1                    .aex とエンジン DLL を dist/ にビルド（AE は MediaCore の Fuchidory リンク経由で読む）
   ↓
tests/ae/run_*.ps1
 1. 前回の強制終了の印を消す        tools/ae/ae_guard.ps1  Repair-AeCrashState
 2. 見えないデスクトップで AE を起動  tools/ae/ae_bg.ps1     Start-AeHidden（フォントを絞る DLL を読ませる）
 3. jsx がプロジェクトを作る／開く・保存し、jsx.log に完了行（done）を書く
 4. 完了行を見たら AE を正常に閉じる  Stop-AeHidden
 5. aerender で描く（UI なし。時間は -mfr OFF で測る）
 6. プラグインのログ（FUCHIDORY_LOG）と出力画像を Python で判定（tools/.venv）
```

AE は利用者の画面に一度も出ず、フォーカスも奪わない。画面のスクリーンショットも撮らない（撮るのは AE のウィンドウだけ、`PrintWindow`）。
**利用者が AE を開いているときは試験を始めない**（スクリプトが利用者の AE に渡ってしまう）。各スクリプトは AfterFX・aerender が動いていたら止まる。

## 2. 部品

| ファイル | 役割 | DupliX との違い |
|---|---|---|
| `tools/ae/ae_bg.ps1` | 見えないデスクトップで AE を起動・ウィンドウ列挙・撮影・正常終了。起動中の AE へのスクリプト送信（`Send-AeScript`） | デスクトップ名 `fuchidory_bg`、環境変数 `FUCHIDORY_AE_FONTS` |
| `tools/ae/ae_guard.ps1` | 強制終了の印（レジストリ）と、自分のエフェクトのクラッシュ記録を起動前に消す | 自分のエフェクトの名前 `YK Fuchidory`・`Fuchidory` |
| `tools/aefonts/aefonts.cpp`・`build.ps1` | 試験の AE にだけフォントを絞らせる DLL（起動 約 40 秒 → 約 13 秒）。`build/aefonts/aefonts.dll` | 環境変数の名前だけ `FUCHIDORY_` に |
| `tests/ae/run_jsx.ps1` | jsx を 1 本、見えない AE で動かしてログを出す（`-Expect`・`-Check`） | キャッシュのソルトを毎回新しく、前の回の AE の終了を待つ |
| `tests/ae/close_project.jsx` | 起動中の AE のプロジェクトを保存せずに閉じる | ― |
| `tests/ae/smoke.jsx`・`check_smoke.py` | 最小の試験: 読み込み・適用・CPU と GPU の描画 | Fuchidory 用に新規 |
| `tests/ae/run_test9.ps1`・`test9_setup.jsx`・`check_test9.py` | 利用者のテスト aep の 9 フレームを aerender で CPU と GPU で描き、時間を測り、差を判定 | Fuchidory 用に新規 |
| `tests/ae/run_sweep.ps1`・`sweep_setup.jsx` | 組み合わせの試験: 1 フレームごとにパラメータが切り替わる 71 フレームのコンプを作り、同じく CPU と GPU で描いて判定 | Fuchidory 用に新規 |
| `tests/ae/render_pair.ps1` | `test_cpu.aep`・`test_gpu.aep` を aerender で続けて描く（test9 と sweep で共用） | Fuchidory 用に新規 |

### 一度だけの準備（済み）

- プラグインの置き場所: `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\Fuchidory` → `dist\`（シンボリックリンク）。
- AE の環境設定「スクリプトによるファイルへの書き込みとネットワークへのアクセスを許可」: オン（DupliX と同じ AE）。
- Python: `uv venv tools\.venv --python 3.12` と `uv pip install --python tools\.venv\Scripts\python.exe numpy pillow`。
- フォントを絞る DLL: `pwsh tools/aefonts/build.ps1`。

## 3. 使い方

```powershell
pwsh tests/ae/run_jsx.ps1 -Jsx tests/ae/smoke.jsx -Name smoke -Check tests/ae/check_smoke.py   # SMOKE PASS
pwsh tests/ae/run_test9.ps1                                                                   # TEST9 PASS と時間
pwsh tests/ae/run_sweep.ps1                                                                   # SWEEP PASS と時間（画像は %LOCALAPPDATA%\fuchidory_test\sweep）
```

出力は `build/test/<名前>/`（git の対象外）。jsx は出力先を `$.getenv("FUCHIDORY_TEST_DIR")` で受け取り、`jsx.log` の最後に `done`（失敗は `EXCEPTION ...`）を書く。

## 4. 気を付けること

### 4.1 DupliX から引き継いだ注意（詳しくは DupliX の `docs/ae-test-harness.md` 4 節）

- `AfterFX.exe -r` のパスは引用符で囲めない（囲むと何も実行されない）。空白のない `%TEMP%` に jsx をコピーして渡す。
- `-noui` では `-r` が動かない。UI ありの AE を見えないデスクトップで動かす。
- `app.quit()` は当てにしない。jsx は完了行を書くだけにし、閉じるのは実行側（`Stop-AeHidden`）。
- 試験のプロジェクトは**保存せずに閉じる**。変更が残っていると、閉じるときに「別名で保存」が出て止まる。
- AE を強制終了すると、次の起動で「クラッシュ修復」の画面が出て止まる。`Repair-AeCrashState` が起動前にレジストリの印（`AppStates\<GUID>\AppState`）を正常終了に直す。生きている AE の印には触らない。
- 起動中の AE に続けて jsx を送ると「2 つめのスクリプトは実行されませんでした」で断られることがある。`Send-AeScript` が閉じて送り直す。ほかの警告は失敗として止める。
- 日本語版には PNG の出力テンプレートがない。「TIFF シーケンス (アルファ付き)」を使う。テンプレート名は最初に 1 回だけ取る（途中から文字化けする）。
- aerender はホストの AE が落ちても終了コード 0 を返すことがある。ログの「Unable to receive」を見る。止まったまま戻らないことがあるので上限時間を設ける。
- 速さは aerender の `-mfr OFF` で描き、ログの「合計経過時間」÷フレーム数（起動を除く）。ログは CP932、`FileShare.ReadWrite` で開く。`saveFrameToPng` の時間は使わない（書き出しを待たずに戻る）。
- `saveFrameToPng` は 32 bpc で 1.0 を暗く書く。新しいプロジェクトは前の色深度を引き継ぐので、jsx で 8 bpc を指定する。
- 「内部確認に失敗しました {no current context}」で AE が止まることがある（DupliX で記録、AE 自身の警告）。記録して回し直す。
- **利用者のファイルは必ずコピーを開く**。AE は試験の後片付けで閉じるとき、変更のあるプロジェクトを確認なしで保存する（DupliX で利用者の aep を上書きした事故がある）。

### 4.2 AE のディスクキャッシュ（Fuchidory で対策を入れた、2026-12-10）

- AE と aerender のディスクキャッシュはプロセスをまたいで残る。パラメータと入力が同じなら、プラグインを作り直しても前の絵を返し、描画が一度も呼ばれない。
- Fuchidory は `PF_OutFlag2_I_MIX_GUID_DEPENDENCIES` を立て（PiPL の OutFlags_2 も 0x0A201409）、PreRender の最初で、.aex のファイルの更新時刻と大きさ・**エンジン DLL の更新時刻と大きさ**（ホットリロードでは .aex を変えずにエンジンだけ変わる）・環境変数 `FUCHIDORY_CACHE_SALT` を `GuidMixInPtr` で混ぜる。PreRender のすべての分岐で呼ぶ（呼ばない分岐があると AE の内部確認で描画が止まる）。
- 試験のスクリプトは毎回新しいソルトを渡し、**プラグインのログに描画の行（`cpu end`・`gpu end`）が期待の数だけあるかを必ず確かめる**。0 回ならキャッシュの絵を見ている。

### 4.3 フォント（Fuchidory で分かったこと、2026-12-10）

- 試験の AE はフォントを絞って起動する（既定は AE 自身の MS Gothic・Arial だけ）。テキストレイヤーの試験では、そのフォントを `FUCHIDORY_AE_FONTS` で読ませる。
- **指定する語は、フォントのファイル名と GDI の表示名（`lfFaceName`）の両方に効く必要がある**。DLL はフォルダーの検索をファイル名で、GDI の一覧を表示名で絞る。PostScript 名（`TsukuGoPro-U`）は表示名（例:「FOT-TsukuGo Pro U」、日本語名「FOT-筑紫ゴシック Pro U」）に含まれず、隠されたままになる。
- `test9_setup.jsx` は `app.fonts.missingOrSubstitutedFonts` を見て、足りないフォントがあれば止まる（足りないまま保存すると別の字形で描かれる）。
- テスト aep（`fuchidory_test.aep`）の文字は `TsukuGoPro-U`（FOT-筑紫ゴシック Pro U）と `RaglanPunchStd-UB`（FOT-ラグランパンチ Std UB）。`run_test9.ps1` の既定の指定は `TsukuGo;筑紫ゴシック;RaglanPunch;ラグランパンチ`（PostScript 名で指定したときは 2 つとも足りないと出た。`all` では足りた）。

### 4.4 GPU

- 見えないデスクトップの AE でも、aerender でも、プロジェクトの GPU 設定を CUDA にすると Fuchidory の GPU 経路（`PF_Cmd_SMART_RENDER_GPU`）が使われた（smoke・test9、2026-12-10）。aerender はプロジェクトに保存された GPU 設定に従うので、`test9_setup.jsx` は CPU 用と GPU 用の 2 つの aep を保存する。
- **エフェクトを重ねたとき、2 つ目の入力は CPU では 8 bit（8 bpc のプロジェクト）、GPU では浮動小数で渡る**。しきい値の境目で輪郭が変わるので、CPU と GPU の結果が大きく違うことがあった（test9 のフレーム 0）。D-69 で GPU も 8 bpc では入力を 8 bit に丸めるようにし、フレーム 0 も通常どおり判定する。

### 4.5 その他（2026-12-10）

- 準備の AE を閉じたあと、AfterFX が 30 秒以上残ったことがある。`run_test9.ps1` は aerender の前に最大 90 秒待ち、残っていたらプロセスの起動時刻と引数を出して止まる。
- aerender の `-mfr ON` では、ログの進み具合の書式が変わり、フレーム数の数え方が合わない（出力は揃っている）。時間は `-mfr OFF` だけで測る。
- `-Dump` で、aerender の各描画のパラメータ・入力・結果を `dump_cpu`・`dump_gpu` に書き出す（`FUCHIDORY_DUMP`）。`build/Release/fd_cli.exe <txt> <f32> <w> <h> <out.rgba>` で同じ描画を再現できる。
- **A ドライブ（作業フォルダー）の空きが少ない**（12/10 に約 600 MB）。1080p の TIFF は 1 枚 8 MB、`-Dump` は 1 回で数百 MB。sweep で一度いっぱいになり、aerender が「ディスク容量が不足しています」で止まった。sweep の画像は C の `%LOCALAPPDATA%\fuchidory_test\sweep` に書く（`run_sweep.ps1 -Frames`）。出力モジュールの形式とチャンネルはスクリプトからは読み取り専用で、PNG には変えられない。
- **AE の TIFF の 4 つ目のチャンネル（不透明度）は「種類の指定なし」（ExtraSamples 0）**。PIL は RGB として読み、不透明度を捨てる。`check_test9.py` は生のまま読む。中身は乗算済み（黒でマット）なので、目で見るときは灰色の上に乗算済みとして重ねる。
- 判定に既知の差を書ける（`check_test9.py` の `KNOWN`、名前ごと）。sweep の frame 15（段階の補間の切れ目の 1 画素）が既知（回答待ち）。
- `FUCHIDORY_TIME_WAIT=1`（`FUCHIDORY_LOG` と一緒に）: GPU の描画の前に、AE が入力に積んだ処理を待つ時間をログに出す（`gpu wait for AE's input`）。描画の結果は変わらない。12/10 の test9 では 3 ms 以下。
- AE の中の時間はばらつきが大きい（同じ版で test9 の GPU の中央値が 53 ms と 30 ms）。速さは何回か回して比べるか、fd_cli（慣らし後の最小）で比べる。

## 5. 結果の記録

試験の結果は `docs/results/phase-1.md` の「AE の自動試験を DupliX の方式に」以降。
