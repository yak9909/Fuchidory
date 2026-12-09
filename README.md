# Fuchidory

After Effects 2025 用の縁取り（Stroke / Border）エフェクトプラグイン。
レイヤースタイル「境界線」の上位互換を目指し、**処理速度を最優先**とする。
CPU（マルチスレッド）と GPU（CUDA）で描画する。OpenCL は予定。

> 現在の状態（2026-12-10）: **AE 上で動作中**。単色・グラデーション・トリミング・破線・線端・ぼかし・ポリゴン化・ハーフトーンを
> CPU と CUDA の両方で描ける（CPU と GPU の差は最大 1/255、4K 相当で GPU 24〜80 ms）。
> 経過と測定は [docs/results/phase-1.md](docs/results/phase-1.md)。次はレイヤーへの追従（Phase 7）の下調べ（要実測 P-04 の確認待ち）。
> 設計の出発点: 調査 [docs/10_research.md](docs/10_research.md) → 方式 [docs/03_algorithms.md](docs/03_algorithms.md) → ブラウザ版プレビュー [tools/preview/](tools/preview/fuchidory_preview.html)（計算の基準）。

## ビルド

Visual Studio 2022 Build Tools・CUDA Toolkit・AE SDK（`C:/AfterEffectsSDK/ae25.6_61.64bit.AfterEffectsSDK`）が必要（詳細は [07](docs/07_build_and_layout.md)）。

```powershell
.\build.ps1            # dist\Fuchidory.aex と dist\engine\FuchidoryEngine.dll、確認用ツール build\Release\fd_cli.exe
```

## 道具

| パス | 内容 |
|---|---|
| `tools/preview/fuchidory_preview.html` | ブラウザ版プレビュー。C++ エンジンの計算の基準 |
| `tools/bench/fd_cli.cpp` | 確認用ツール。書き出したパラメータと入力から AE と同じ描画を再現し、時間を測る |
| `tools/debug/capture.ps1` | 起動中の AE に、次の描画のパラメータ・入力・結果を書き出させる |
| `tools/debug/AE_with_Fuchidory_log.bat` | デバッグログを有効にして AE を起動する |
| `tests/ae/` | AE の自動試験（`run_jsx.ps1`・`run_test9.ps1` など、[13](docs/13_ae_test_harness.md)） |

## ドキュメント一覧（迷ったらここから）

| # | ファイル | 内容 | 読む人 |
|---|---|---|---|
| 01 | [要求仕様](docs/01_requirements.md) | 機能ごとの要求、提案された変更、状態（確定／提案／要決定） | 全員・最初に |
| 02 | [全体設計](docs/02_architecture.md) | 処理の流れ（パイプライン）を図と例えで解説 | 全員 |
| 03 | [アルゴリズム選定](docs/03_algorithms.md) | 各処理の実装方式の候補・比較・推奨 | 実装者・判断時 |
| 04 | [パラメータ／UI案](docs/04_parameters.md) | エフェクトコントロールに並ぶ項目の案 | 全員 |
| 05 | [AEホスト挙動メモ](docs/05_ae_host_notes.md) | AE SDK の注意点、公式ドキュメントとの食い違い、実測が必要な項目 | 実装者 |
| 06 | [GPU設計](docs/06_gpu.md) | CUDA / OpenCL の実装方針 | 実装者 |
| 07 | [ビルドと構成](docs/07_build_and_layout.md) | ツールチェーン、フォルダ構成、`dist/` への出力 | 実装者 |
| 08 | [ロードマップ](docs/08_roadmap.md) | 開発フェーズと各フェーズの完了条件 | 全員 |
| 09 | [決定事項・未決事項](docs/09_decisions.md) | 選んでほしいこと（選択肢と推奨）と、決まったことの記録 | 全員・随時 |
| 10 | [既存実装の調査](docs/10_research.md) | 縁取り・ぼかし・グラデーション・破線・ポリゴン化などが世の中でどう作られているか | 全員 |
| 11 | [検証の手順](docs/11_verification.md) | 目視確認のルールと数値チェック | 実装者 |
| 12 | [GPU パイプライン](docs/12_gpu_pipeline.md) | CPU・CUDA 共通カーネルへの作り直しの設計と進み具合 | 実装者 |
| 13 | [AE の自動試験](docs/13_ae_test_harness.md) | 見えない AE ＋ aerender で試験する方式（DupliX と同じ）、部品、注意点 | 実装者 |
| — | [検証記録](docs/results/phase-1.md) | Phase 1 以降の確認結果・速度・不具合の記録 | 全員 |
| — | [用語集](docs/glossary.md) | 描画処理の専門用語のやさしい解説 | 困ったとき |

## 決まっている前提

- 対象: After Effects 2025 / Windows x64 / `.aex`
- ビルドした AEX は作業フォルダ直下の `dist/` に置く
- AE が CPU で渡す画像は Straight Alpha として設計する（要望による。Phase 1 の Probe で自前に実測して確定）
- 公式ドキュメントを鵜呑みにせず、コミュニティ資料・実機測定と照合する（[05](docs/05_ae_host_notes.md)）

## 関連プロジェクト

`../Fuchidori`（旧プロジェクト）は**流用しない**。設計を詰めずに実装されたものであり、
コード・スクリプト・ビルド設定・テスト・「実測結果」のいずれも引き継がない（[09 D-01](docs/09_decisions.md)）。
記述は「確かめるべき論点のヒント」としてのみ参照し、事実として使う前に本プロジェクトの Probe で検証し直す。
