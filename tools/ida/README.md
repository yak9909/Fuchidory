# tools/ida: 解析済みの IDA のデータベースを一度テキストに書き出して読む

IDA に毎回問い合わせる（idalib-mcp）と、要らない情報まで入ってトークンを使うので、自動解析の結果を一度ファイルに書き出し、
Grep / Read と下の小さな道具で読む（利用者の指示、2026-12-20）。

## 道具

| ファイル | 役割 |
|---|---|
| `ida_probe_cost.py <db.i64> [標本数]` | 書き出す前の見積もり: 開く時間、関数の数と大きさの分布、大きさごとの抜き取りの逆コンパイル時間 → 全部の時間 |
| `ida_export.py index <db> <out>` | 目次: `functions.tsv`（番地・大きさ・旗・名前・読める名前）、`calls.tsv`（直接の呼び出し）、`vtables.txt`、`strings.tsv`（文字列と使う関数） |
| `ida_export.py decompile <db> <out> <k> <n>` | 逆コンパイル（n 分割の k 番目）。2000 関数ずつ `dec_<k>_<nnn>.c`、各関数の頭に `//@ <番地> <大きさ> <名前>`、`progress_<k>.log` |
| `export_all.ps1 -Database <db> -Out <dir> [-Shards 4]` | 上の 2 つをまとめて回す（データベースを分割の数だけ写して並列に） |
| `show.py <out> <番地|/正規表現/> ...` | 関数の逆コンパイルを取り出す |
| `callers.py <out> <番地> ...` | 呼び元の一覧（`calls.tsv` から。vtable 経由の呼び出しは出ない） |

Python は IDA 9.3 の `idalib\python\idapro-*.whl` を入れた環境（`%LOCALAPPDATA%\fd2ida\venv`、`uv venv --python 3.12` ＋ `uv pip install <whl>`）。

## 書き出しの費用（2026-12-20、AE 25.6 の BEE.dll、DupliX の解析済みデータベース 482 MB）

- 開く 13 秒、関数 123,594 個。逆コンパイルは小さい関数 5〜40 ms、2〜8 KB の関数 平均 1.2 秒、8 KB 以上 平均 9.5 秒（最大 52 秒）。見積もり 1 プロセス約 1 時間。
- 実際: 4 並列で 32 分、失敗 0、86 MB（64 ファイル）。目次は数分。AEGPDriver.aex（5,919 関数）は 58 秒。
- 前に「とても時間がかかった」原因は特定していない。DupliX の `ida_dump_all.py` は 1 関数 1 ファイル（BEE なら 12 万ファイル）・逆コンパイルのキャッシュを捨てない・1 プロセスだった。
  ここではファイルを 2000 関数ずつにまとめ、チャンクごとに `clear_cached_cfuncs()`、4 並列にした。
- 書き出し先は C（`%LOCALAPPDATA%\fd2ida\BEE_export`、`AEGPDriver_export`）。リポジトリには入れない。
