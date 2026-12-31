# スーパー32X ハルシェーダー風サンプル

スーパー32X にはプログラマブルシェーダーもテッセレーターもありません。このサンプルでは、SH-2 上の C++ 関数をハルシェーダーに見立て、
高さマップの地形を、カメラに近い所ほど細かく分割して描きます。

次の記事の DirectX 12 版を、32X 向けに小さくしたものです。

- [DirectX 12でハルシェーダーを実装する（テッセレーションで高さマップの地形を描く）](https://massie0414.com/index.php/game_production/directx/directx12/18571/)

![分割した地形を、ワイヤーフレームを重ねて描いた画面](docs/preview.png)

| ヒートマップ（C ボタン） | LOD を固定して外から見た画面（START） |
| --- | --- |
| ![テッセレーション係数のヒートマップ](docs/heatmap.png) | ![LOD を固定して外から見た画面](docs/frozen.png) |
| 青は粗く、緑、黄、赤の順に細かくなります。 | 紫の線が、分割の計算に使っているカメラの視錐台です。外側のパッチはハルシェーダーが捨てています。 |

## ビルドと起動

`build.bat` を実行するか、PowerShell で次を実行します。`C:\32X_Toolchain` の SH-2 GCC 13.2.0 を使います。

```powershell
.\build.ps1
```

出力は `build/hullshader.32x`（256 KiB）です。PicoDrive（または PicoDrive を使う RetroArch など）で、32X の BIOS を指定せずに開いてください。

セガの起動用セキュリティコードは含めず、PicoDrive の内蔵代替 BIOS 向けに自作した起動コードを使っています。
そのため、**実機と、純正の 32X BIOS を使うエミュレーターでは起動しません**。

| ボタン | 動作 |
| --- | --- |
| A | 分割数の決め方（ADAPTIVE → UNIFORM 1 → 2 → 4） |
| B | 分割モード（FRACTIONAL ODD → FRACTIONAL EVEN → INTEGER → POW2） |
| C | 表示（SOLID/WIRE → SOLID → WIREFRAME → HEATMAP） |
| START | LOD の固定 / 解除 |
| 十字キー | 左右で旋回、上下で前進と後退。固定中は回転とズーム |

操作しなければ島を周回します。十字キーを使うと、手を離して約 10 秒後に周回へ戻ります。

画面下の `PATCH` は捨てられずに残ったパッチ、`DS` はドメインシェーダーの呼び出し回数、`TRIANGLE` はテッセレーターが作った三角形の数です。

## ハルシェーダー

| HLSL | このサンプル |
| --- | --- |
| `PatchConstantHS`（パッチ定数関数） | `patchConstantHS()` |
| `HSMain`（制御点関数） | `hsMain()` |
| `SV_TessFactor`、`SV_InsideTessFactor` | `PatchConstants` |
| `[partitioning("...")]` | `Partitioning` |
| テッセレーター（固定機能） | `tessellateQuad()` |
| `DSMain`（ドメインシェーダー） | `dsMain()` |

一番の役割は、パッチごとに分割数を決めることです。適応型では、辺が画面上で何ピクセルになるかを見積もり、目標の 28 ピクセルで割ります。

```cpp
output.edges[0] = computeEdgeTessFactor(frame, p0, p2);  // u = 0 (左)
output.edges[1] = computeEdgeTessFactor(frame, p0, p1);  // v = 0 (手前)
output.edges[2] = computeEdgeTessFactor(frame, p1, p3);  // u = 1 (右)
output.edges[3] = computeEdgeTessFactor(frame, p2, p3);  // v = 1 (奥)
```

- **クラックの防止**: 分割数を「辺の両端の点」だけから計算するので、辺を共有する 2 枚のパッチで必ず同じ値になります。頂点の位置も、整数のグリッド座標に `(u, v)` を足して求め、完全に一致させます。
- **視錐台カリング**: 画面に入らないパッチは、係数 0 を出力する代わりに `false` を返して捨てます。256 枚のうち、残るのは約 100 枚です。

## DirectX 12 版との違い

| | DirectX 12 版 | このサンプル |
| --- | --- | --- |
| パッチ | 64 × 64 枚 | 16 × 16 枚 |
| 分割数の上限 | 64 | 8（FRACTIONAL ODD では 7） |
| 距離の計算 | 平方根 | 近似（誤差は 1 割以内） |
| カリングの高さの範囲 | 地形全体 | パッチごと |
| 頂点シェーダー | 毎フレーム | 地形が動かないので起動時に 1 度だけ |
| ピクセルシェーダー | 高さマップから法線と色を計算 | 起動時に作った色の表を、三角形ごとに 1 回引く |

FRACTIONAL ODD / EVEN で伸び縮みする短い区間は、D3D の規定の位置ではなく、辺の両端に置いています。

## 1 フレームの処理

| 段階 | マスター SH-2 | スレーブ SH-2 |
| --- | --- | --- |
| 1 | HS → テッセレーター → DS → 並べ替え（市松模様の半分のパッチ） | 同じ処理（残り半分のパッチ） |
| 2 | 背景と三角形の描画（上側の行） | 背景と三角形の描画（下側の行） |

ハルシェーダーは他のパッチの結果を参照しないので、GPU と同じように並列実行できます。2 の境界は、先に終わった側の行を増やすように毎フレーム調整します。

- Z バッファーはありません。パッチを格子の遠い行と列から順に、パッチの中では三角形を奥から順に描きます。
- 小数は Q16.16 の固定小数点です。内積には積和演算命令 `MAC.L`、除算には内蔵除算器 DIVU を使います。
- 画面は 256 色のパックドピクセルで、320×224 をダブルバッファーで表示します。

## ファイル

- `src/hull_shader.cpp`: ハルシェーダー本体。最初に読むファイルです。
- `src/tessellator.cpp`: 四角形パッチの分割。
- `src/domain_shader.cpp`: 分割した点の変位とビュー変換。
- `src/shader_types.hpp`: ステージ間で受け渡すデータ。
- `src/pipeline.cpp`: 全体の流れ、クリップ、並べ替え、塗りつぶし。
- `src/terrain.cpp`: パーリンノイズの高さマップと地形の色。
- `src/camera.cpp`: カメラと視錐台。
- `src/main.cpp`: 初期化、入力、文字表示。
- `src/dual.cpp`: 2 基の SH-2 の分担。
- `src/startup.S`、`src/rom.S`、`src/picodrive_boot.inc`、`linker.ld`: 起動処理と ROM の構成。

## 検証

```powershell
python tools/smoke_picodrive.py C:/path/to/picodrive_libretro.dll
```

ROM を PicoDrive の libretro コアで動かし、三角形と DS の数、カリング、クラックの有無、全部の操作を確認します。画面は `build/picodrive-smoke` に保存します。

PicoDrive の NTSC 設定では、初期設定の周回中が 9～14 fps でした。UNIFORM 1 は約 28 fps、UNIFORM 4 は 3～6 fps です。PAL での動作は未確認です。
