# 10 既存実装の調査（縁取り・ボーダー・アウトライン）

2026-10-11 再調査。映像エフェクトに限らず、画像編集・ベクター描画・Web・ゲーム・漫画制作の
「縁取り」に関する実装を調べ、**一般的にどう作られ、どう振る舞うか**をまとめた。
ここで分かったことを設計（[02](02_architecture.md)・[03](03_algorithms.md)・[04](04_parameters.md)）の根拠にする。

> 方針: 世にある標準的な挙動・用語に合わせる。標準が無い部分だけ設計し、その理由を書く。

---

## 1. 調べた実装の一覧

| 分野 | 実装 | 何を調べたか |
|---|---|---|
| 映像（AviUtl） | 標準フィルタ「縁取り」、テキストの「縁取り文字」 | 角張る/丸まる、ぼかし |
| 映像（AviUtl） | **縁取りT**（ティム氏） | 円形の縁取り、境界ボカシ、グラデーション（外側色/内側色）、距離グラデ、モード（外/両側/内） |
| 映像（AviUtl） | **縁取りσ / アウトラインσ / 角丸めσ**（sigma-axis氏、ソース公開） | ぼかしの具体的な計算方法 |
| 映像（AviUtl） | **角縁取り / 角縁取り2 / 角縁取り3（テキスト専用）**（微熱氏） | 尖った縁取り、精度・鋭度、OpenCV、v3 はフォントの輪郭（FreeType/HarfBuzz）を直接使用 |
| 映像（AviUtl） | **雑縁取り** | 8個前後のアンカーで作る粗い多角形の縁。手作業で形を変えパラパラ漫画のように動かす |
| 映像（AviUtl） | なめらか縁取り、四角縁取り（Basic_S） | 多重縁取り、角の形 |
| 映像（AE） | レイヤースタイル「境界線」「光彩（外側）」、オートトレース、エフェクト「線」、シェイプの線・破線・パスのトリミング・パスのウィグル・ジグザグ、ラフエッジ、タービュレントディスプレイス | 標準の機能と用語 |
| 映像（AE） | Trapcode 3D Stroke | パスに沿った色（Over Path / Follows Offset）、開始・終了・オフセット・ループ |
| 映像（AE 互換） | **libpag**（Tencent、AE レイヤースタイルの再実装、ソース公開） | 境界線・光彩（外側）の実装 |
| 映像（Web） | Remotion の roughen-edges / halftone | パラメータ構成 |
| 画像編集 | Photoshop レイヤースタイル（境界線・光彩） | 位置、グラデーションの種類（シェイプバースト等）、テクニック（さらにソフトに／精細） |
| 画像編集 | **Krita**（Photoshop 互換レイヤースタイル、ソース公開） | 境界線・光彩の具体的な計算 |
| 漫画制作 | CLIP STUDIO PAINT 境界効果（フチ／水彩境界）、レイヤーのトーン | 縁の付き方、網点の設定 |
| ベクター | Illustrator（線の位置、グラデーションの適用方法、破線の整列、単純化）、SVG（stroke-dasharray / dashoffset / pathLength）、W3C「破線の調整」提案 | 破線とグラデーションの標準 |
| ゲーム | TextMeshPro（SDF の Outline / Softness / Dilate / Underlay）、Godot・Unity のスプライト輪郭シェーダ、Ben Golus「The Quest for Very Wide Outlines」 | リアルタイム実装の作り方 |
| 手描き風 | 線のボイル（Squigglevision）、rough.js | 揺れる線の作り方 |
| 幾何 | OpenCV approxPolyDP、potrace、Skia の曲線平坦化、Clipper2 | 折れ線化・オフセット |

---

## 2. 縁取りの範囲（どこを塗るか）

| 実装 | 作り方 | 角 |
|---|---|---|
| Photoshop / Krita 境界線 | 元画像の形を**膨張（外側）・収縮（内側）**し、その差を塗る（Krita: `applyDilate` / `applyErode` → 差分を塗りつぶし） | 外側は丸い。Photoshop の境界線（ラスター）には尖った角のオプションが無く、要望が出ている |
| AviUtl 標準「縁取り」 | 四角いカーネルで膨張 | 角張る（汚いと評されることが多い） |
| 縁取りT / 縁取りσ | 円形のカーネルで膨張（σ は5方式の円形膨張を実装） | 丸い |
| 角縁取り（微熱氏） | 輪郭を OpenCV で取り出し、**精度**で単純化し、**鋭度**で鋭角を尖らせて縁取る。v3 はテキストのフォント輪郭を直接使う | 尖る（トゲトゲ） |
| AE シェイプ（パスのオフセット＋線） | ベクターのパスを平行移動（角の形: マイター／ラウンド／ベベル＋マイター制限） | 指定どおり |
| CLIP STUDIO フチ | 描画部分の外側にくっきりしたフチ。オプション「描画の透明度を反映」（半透明部分に合わせて縁も薄く）、「フチのアンチエイリアス」 | 丸い |
| libpag（AE 互換の再生用） | 円周上を角度ごとにサンプリングしてしきい値（近似） | 近似 |
| ゲームのスプライト輪郭 | 8〜16方向の近傍サンプリング | 近似 |
| SDF（TextMeshPro 等） | 距離場の等高線。Dilate で太らせ、Outline Thickness で縁 | 丸い |

**まとめ**: 標準は「輪郭からの距離が一定以内」の範囲（＝円形の膨張）。太くしても中が空くことはない。
尖った角が欲しい場合は、輪郭をベクター化（角縁取り・Illustrator）してマイター結合でオフセットする。

## 3. ぼかし

| 実装 | 計算方法 | サイズを越えるか |
|---|---|---|
| **縁取りσ**（ソース確認） | 膨張半径を「サイズ − ぼかし幅/2」にして**元の形から直接**膨張 → 幅「ぼかし幅」のボックスぼかし。外縁はサイズちょうどで消える。単位はサイズに対する％ | 越えない |
| アウトラインσ（距離あり） | 線の帯を「ぼかし幅」だけ細くしてからぼかす（帯の両側がぼける） | 越えない |
| **Photoshop 光彩（外側）「さらにソフトに」／Krita／libpag** | スプレッド＝サイズ×％ だけ膨張（Krita: ぼかし→2値化）→ 残りのサイズ（1−スプレッド）でガウスぼかし。グラデーションはぼかし後の濃さを位置に使う | ほぼサイズまで |
| Photoshop「精細」／Krita precise | 先に縁の距離を使う（距離変換の性質が出る）。形に忠実 | 越えない |
| 縁取りT「境界ボカシ」 | 縁の境界をぼかす（詳細非公開） | — |
| AviUtl 標準「縁取り」 | ぼかし量を指定 | — |
| TextMeshPro Softness | 距離の閾値付近を滑らかに（面と縁の両側） | 両側に広がる |
| CLIP STUDIO フチ | ぼかし無し（アンチエイリアスか、元画像の半透明に合わせるのみ） | — |

**分かったこと**:
- 「外側だけ消えていき、輪郭側は塗りつぶしのまま、サイズを越えない」は**縁取りσの方式**そのもの。
- 重要なのは、ぼかす前の形を**元の形から直接**「サイズ − ぼかし幅/2」だけ膨張させること。
  前回の私の実装は「サイズ分膨張した（＝隣の文字と融合した）形を後から縮める」順序だったため、
  融合部分が埋まったまま残り（形態学のクロージング）、ぼかしても文字同士がくっついたままになった。これが「くっつく」の原因。

## 4. グラデーション

| 実装 | 種類 |
|---|---|
| Photoshop 境界線 | 線形・放射状・**円錐（角度）**・反射・菱形・**シェイプバースト**（境界線のみ。輪郭からの距離で色が変わる） |
| Krita 境界線 | 線形・放射状・円錐・反射・菱形 |
| Photoshop / Krita 光彩 | ぼかし後の濃さ（アルファ）を位置にする |
| 縁取りT | 色1＝外側、色2＝内側。「距離グラデ」で距離に基づく |
| Illustrator 線 | 線内（オブジェクト全体に直線）／**パスに沿う**／**線の幅に沿う（横切る）** |
| Trapcode 3D Stroke | **Over Path**（パス全体に固定）／**Follows Offset**（トリムで見えている部分に合わせる）／Over X・Y・Z（軸方向） |
| ゲームのシェーダ | 縁からの距離、Y 座標の正規化、輪郭モードでの角度など |

**分かったこと**:
- 「輪郭の内→外」は Photoshop の**シェイプバースト**、縁取りT の**距離グラデ**と同じ。輪郭からの距離そのもので色を決めるので継ぎ目が出ない。
  前回の私の実装は「内周と外周への距離の比」で計算し、しかも遠い画素の探索を打ち切っていたため、文字の間などで**探索が届かない画素が四角いタイル単位で単色**になっていた。
- 画像ベースのツールで「縁に沿って色が回る」表現の標準は**円錐（角度）グラデーション**（中心の周りに色が回る。継ぎ目は1本だけ）。
- 「パスに沿う」はベクターのパスを持つツール（Illustrator、3D Stroke）の機能。画像から作る場合は、輪郭線（パス）を取り出し、
  各画素を**最も近い輪郭上の点**に対応させる必要がある。前回の私の実装は、融合した中心線（複雑な形）に対応させ、さらに探索を打ち切っていたため、
  中央部がぐちゃぐちゃになり、繰り返し回数を変えても色が変わらない画素（探索が届かず位置 0 のまま）が残った。

## 5. 破線・点線

| 実装 | 方法 |
|---|---|
| SVG | `stroke-dasharray`（線分・間隔の並び）、`stroke-dashoffset`（開始のずらし）、`pathLength`（長さの基準を指定） |
| AE シェイプ | 線分・間隔を最大3組、オフセット（アニメーションで流れる）。線端は破線の各端に付く |
| Illustrator | 「線分と間隔の正確な長さを保持」／「**長さを調整して、コーナーやパス先端に破線の先端を整列**」 |
| W3C「破線の調整」提案 | `stroke-dashadjust: stretch / compress [dashes | gaps]`（1周が整数周期になるよう伸縮）、`stroke-dashcorner`（各頂点に線分を置き、辺ごとに調整） |
| ゲームの画像輪郭（マーチングアンツ等） | 輪郭マスクに、UV／画面座標の斜め縞を時間でずらしたものを掛ける（輪郭に沿った長さは使わない） |

**分かったこと**: 輪郭に沿った破線はベクターのパスで作るのが標準（AE: オートトレース→パス→破線）。
継ぎ目なくするには W3C 提案／Illustrator と同じく、周期を伸縮して1周を整数周期にする。

## 6. パスのトリミング（順次描画）

| 実装 | 方法 |
|---|---|
| AE パスのトリミング | 開始点・終了点（％）・オフセット（°）。複数シェイプ: **同時**（各パス同時）／**個別**（順番に） |
| Trapcode 3D Stroke | Start / End / Offset（100% を越えて複数パスにまたがれる）、Loop、テーパー |
| SVG | dashoffset のアニメーションで描画を進める |
| 画像素材 | AE ではオートトレースでマスク（パス）にしてから「線」エフェクトやトリミングを使う |
| **lottie-web（AE の Trim Paths の再現実装）** | 開始・終了・オフセット（°÷360）を各シェイプの長さの割合に直し、**パスそのものを切り取って新しいパスを作る**（部分的な区間はベジエを分割）。線はその後で、切り取ったパスに対して描かれる。各シェイプは自分の長さだけで切られ、他のシェイプのパスには影響しない。同時（m=1）＝各シェイプを同じ割合で切る、個別（m=2）＝全シェイプの長さを合計して順に配分。範囲が始点をまたぐと 2 区間に分け、閉じたパスなら 1 本につなぐ |
| Skia SkTrimPathEffect | パス全体の長さ（全輪郭の合計）に対する割合で切り取る（＝個別に相当）。反転モードあり。切り取りは描画の前に形に対して行う |

**分かったこと（2026-10-11 追記）**: どの実装でも、トリミングは「**線を描く前に、各パスの形を切り取る**」処理で、切り取った後の各パスはそれぞれ普通に線として描かれる。
複数のパスの線が重なる所は、単に重ねて描かれる（あるパスで消えた部分が、別のパスの線を消すことはない）。
前回の試作は「各画素は一番近い輪郭だけに属する」という簡略化をしていたため、重なった所で別の輪郭の線まで消えていた（ユーザー指摘）。

## 7. ポリゴン化・漫画的な縁（角縁取り・雑縁取りの系統）

| 実装 | 方法 |
|---|---|
| **角縁取り（微熱氏）** | OpenCV で輪郭→**精度**で単純化（低いとカクカク、高いと滑らか）→**鋭度**で鋭角を尖らせる（上げると尖る、下げると不要なトゲが消える）。方法1/2（2は線がきれいだが失敗することがある）、領域拡張 |
| **雑縁取り** | 角の数（アンカー数、初期8個）を指定し、アンカーをドラッグして粗い多角形の縁を作る。コマごとに形を変えてパラパラ漫画風に動かす |
| OpenCV approxPolyDP | Douglas–Peucker 法。「元の線からの最大のずれ ε」を指定（周囲長の割合で決めることが多い） |
| potrace | 角の判定（alphamax=0 で完全な多角形）＋ 曲線化 |
| ベクター描画の曲線平坦化（Skia 等） | 許容誤差から必要な分割数を決める（Wang の式）。直線部は分割しない |
| Illustrator 単純化 | 曲線の精度、コーナーポイントの角度のしきい値、直線に変換 |
| AE パスのウィグル | サイズ、詳細（頂点の追加数）、角／滑らか、ウィグル/秒、相関、ランダムシード |
| AE ジグザグ／ラフエッジ／タービュレントディスプレイス | 規則的なギザギザ／フラクタルで縁を荒らす（展開で時間変化） |
| 線のボイル（Squigglevision） | 少しずつ違う線を**数コマごとに切り替えて**揺らす（なめらかに動かすのではない） |
| rough.js | 端点のランダムずらし、中点の膨らみ（bowing）、2回描き |

**分かったこと**: 漫画的なポリゴン化の標準は「**輪郭を精度で単純化 → 鋭い角を鋭度で尖らせて縁取り**」（角縁取り）。
粗さの演出は「**頂点をランダムにずらし、数コマごとに形を切り替える**」（雑縁取り、ボイル）か「なめらかに揺らす」（パスのウィグル）。

## 8. ハーフトーン（網点）

| 実装 | 設定 |
|---|---|
| CLIP STUDIO トーン | 線数（大きいほど点が小さい）、網の種類（円・四角・線・星・花など）、角度（一般に45°）、濃度（画像の色／輝度） |
| Remotion halftone | 形（円・四角・線）、最大の点の大きさ、間隔、回転、オフセット、色（単色／元の色） |
| Photoshop カラーハーフトーン | 最大半径、チャンネルごとの角度 |

## 9. 速度に関する調査

| 手法 | 出典 | 要点 |
|---|---|---|
| 線形時間の厳密距離変換 | Felzenszwalb & Huttenlocher | 画素数に比例。幅に依存しない。最近傍の特徴点も得られる |
| Jump Flooding | Rong & Tan、Ben Golus | GPU で幅の広い輪郭に強い（近似） |
| PBA+ | Cao ほか、NVIDIA NPP | GPU で厳密な距離変換 |
| アンチエイリアス付き距離変換 | Gustavson & Strand | 半透明の縁からサブピクセル距離 |
| 分離可能なボックスぼかし×3 | 一般的手法 | ガウス近似。半径に依存しない計算量 |
| ベクター化（輪郭追跡）＋オフセット | AE オートトレース、Clipper2 | 尖った角・破線・トリミングに必要 |

---

## 10. 出典

- 縁取りσ（ソース）: https://github.com/sigma-axis/aviutl_CircleBorder_S
- 縁取りT: https://scrapbox.io/aviutl/%E7%B8%81%E5%8F%96%E3%82%8AT
- AviUtl の縁取り比較（縁取りT・角縁取り3・標準）: https://seguimiii.com/aviutl-tech/txtfutidori
- 角縁取り: https://jisyu-seisaku.net/archives/781 ／ 角縁取り3: https://www.nicovideo.jp/watch/sm44886870
- 雑縁取り（大雑把に縁取りするスクリプト）: https://shion-no-yahiro.com/moving-edging/ ／ https://www.youtube.com/watch?v=Ts_dUoeUJNs
- なめらか縁取り: https://sosakubiyori.com/aviutl-border/
- 脱「AviUtlっぽさ」（標準縁取りの評価）: https://scrapbox.io/leje-campus/%E8%84%B1%E3%80%8CAviUtl%E3%81%A3%E3%81%BD%E3%81%95%E3%80%8D%E3%81%AE%E3%81%99%E3%82%9D%E3%82%81
- Krita レイヤースタイル（ソース）: https://github.com/KDE/krita/tree/master/libs/image/layerstyles
- libpag レイヤースタイル（ソース）: https://github.com/Tencent/libpag/tree/main/src/rendering/filters/layerstyle
- Photoshop レイヤー効果: https://helpx.adobe.com/photoshop/desktop/create-manage-layers/apply-layer-effects/layer-style-effects-and-options-overview.html
- Photoshop 境界線のシェイプバースト（フォーラム）: https://photoshopgurus.com/forum/threads/gradient-in-a-shape.43957
- Photoshop 尖った外側境界線の要望: https://community.adobe.com/t5/photoshop-ecosystem-ideas/p-layer-styles-ability-to-make-outside-stroke-corners-sharp/idi-p/12250439
- Illustrator 線にグラデーション: https://helpx.adobe.com/africa/illustrator/desktop/paint-and-fill/create-and-edit-gradients/apply-gradients-on-stroke.html
- Illustrator 破線: https://helpx.adobe.com/ro/illustrator/desktop/paint-and-fill/apply-and-edit-strokes/create-dotted-or-dashed-lines.html ／ https://subtraction.com/2016/11/28/the-devils-in-the-dashed-line-details
- Illustrator 単純化: https://helpx.adobe.com/illustrator/desktop/draw-shapes-and-paths/modify-paths/simplify-paths-advanced-options-overview.html
- W3C 破線の調整提案: https://www.w3.org/Graphics/SVG/WG/wiki/Proposals/Stroke_dash_adjustment
- SVG stroke-dashoffset: https://developer.mozilla.org/en-US/docs/Web/SVG/Reference/Attribute/stroke-dashoffset
- Trapcode 3D Stroke: https://help.maxon.net/rg/en-us/Content/html/04-3D-Stroke-interface-overview.html
- AE パスのウィグル: https://www.provideocoalition.com/after-effects-hidden-gems-weekly-wiggle-paths/
- AE パスのトリミング: https://helpx.adobe.com/si/after-effects/how-to/animate-multiline-patterns.html
- AE オートトレース＋線: https://aejuice.com/blog/how-to-use-the-stroke-effect-in-after-effects
- 線のボイル: https://www.premiumbeat.com/blog/how-to-create-line-boil-animations/ ／ https://tvtropes.org/pmwiki/pmwiki.php/Main/LineBoil
- Remotion roughen-edges / halftone: https://www.remotion.dev/docs/effects/roughen-edges ／ https://www.remotion.dev/docs/effects/halftone
- CLIP STUDIO 境界効果: https://dentakumanga.com/clipstudiopaint-boundaryeffect/ ／ トーン: https://www.clip-studio.com/site/gd/csp/manual/userguide/csp_userguide/500_menu/500_menu_layer_new_tone.htm
- TextMeshPro SDF シェーダ: https://docs.unity3d.com/Packages/com.unity.textmeshpro@4.0/manual/ShadersDistanceField.html
- Godot 輪郭シェーダ: https://godotshaders.com/shader/2d-outline-stroke/ ／ https://godotshaders.com/shader/edge-gradient-border-shader/
- Unity マーチングアンツ: https://unitycoder.com/blog/2018/12/20/marching-ants-selection-outline-shader/
- rough.js: https://github.com/rough-stuff/rough
- OpenCV approxPolyDP: https://docs.opencv.org/4.5.2/d3/dc0/group__imgproc__shape.html
- potrace: https://man.archlinux.org/man/potrace.1.en
- Skia 曲線平坦化: https://skia.googlesource.com/skia/+/main/src/gpu/graphite/sparse_strips/Flatten.cpp
- Ben Golus, The Quest for Very Wide Outlines: https://bgolus.medium.com/the-quest-for-very-wide-outlines-ba82ed442cd9
- Felzenszwalb & Huttenlocher: https://cs.brown.edu/people/pfelzens/papers/dt.pdf ／ PBA: https://www.comp.nus.edu.sg/~tants/pba.html ／ AA-EDT: https://www.itn.liu.se/~stegu76/edtaa
- lottie-web TrimModifier（AE Trim Paths の再現）: https://github.com/airbnb/lottie-web/blob/master/player/js/utils/shapes/TrimModifier.js
- lottie-android「trim paths individually」対応: https://android.googlesource.com/platform/external/lottie/+/245d0688%5E%21/
- Skia SkTrimPathEffect: https://skia.googlesource.com/skia/+/main/src/effects/SkTrimPathEffect.cpp ／ https://api.skia.org/classSkTrimPathEffect.html
- Adobe「animate multiline patterns」（Trim Multiple Shapes の切り替え）: https://helpx.adobe.com/si/after-effects/how-to/animate-multiline-patterns.html
