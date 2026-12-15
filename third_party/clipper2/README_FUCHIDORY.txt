Clipper2 1.4.0 (https://github.com/AngusJohnson/Clipper2, tag Clipper2_1.4.0), CPP/Clipper2Lib only. Boost Software License 1.0.

Fuchidory での変更（2026-12-15、commit 1f70797、結果は元とビット単位で同じ）:
- src/clipper.engine.cpp の AdjustCurrX・BuildIntersectList: 走査線ごとに辺を並べ直す処理を、連結リストのたどりから配列の並べ替えに変えた。
- include/clipper2/clipper.engine.h: Active の並び（上の配列のための欄）。
- 交わりの順番は元と同じに保つこと（この後の std::sort が安定でないため、順番が変わると結果が変わりうる）。
- 元の Clipper と乱数の図形 4 万通りで比べて違い 0。
- 上流の新しい版に上げるときは、この変更をやり直すか外す。
