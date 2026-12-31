// ステージ間で受け渡すデータ (DX12 版の Common.hlsli にあたる)
//
//   HLSL                                このサンプル
//   ----------------------------------  ----------------------------------
//   cbuffer FrameConstants              FrameConstants
//   InputPatch / OutputPatch            ControlPoint の参照 4 つ (Patch)
//   SV_TessFactor / SV_InsideTessFactor PatchConstants
//   [partitioning("...")]               Partitioning
//   SV_DomainLocation                   DomainPoint
#pragma once
#include "fixed.hpp"

// 分割数は Q8 (256 = 1.0)。32X の処理能力に合わせ、上限は D3D の 64 ではなく 8 にしている
using Factor = int32_t;
constexpr Factor kFactorOne = 256;
constexpr int kMaxTessFactor = 8;

enum Partitioning : uint8_t { kFractionalOdd, kFractionalEven, kInteger, kPow2, kPartitioningCount };

struct ControlPoint {
    Vec3 worldPos;
    int32_t gridX, gridZ;  // 整数のグリッド座標
};

// 制御点 4 つ。並びは DX12 版と同じ
//
//     v
//     ^   [2] ------ [3]
//     |    |          |        u = +X 方向、v = +Z 方向
//     |   [0] ------ [1]
//     +--------------------> u
struct Patch {
    const ControlPoint* point[4];
    fx minY, maxY;  // 起伏の範囲。視錐台カリングに使う
};

struct PatchConstants {
    Factor edges[4];   // SV_TessFactor: [0] u=0, [1] v=0, [2] u=1, [3] v=1
    Factor inside[2];  // SV_InsideTessFactor: [0] u 方向, [1] v 方向
};

struct DomainPoint { fx u, v; };  // 0.0 - 1.0

struct DomainOutput {
    Vec3 view;    // ビュー空間。z が奥行き。透視除算は後段が行う
    fx gridX, gridZ;  // グリッド座標 (パッチ 1 枚 = 1.0)。色を引くのに使う
};

struct Camera {
    Vec3 eye;
    Vec3 right, up, forward;
};

constexpr int kFrustumPlanes = 5;  // 近, 左, 右, 上, 下 (遠い側は地形の端なので調べない)
struct Plane { Vec3 normal; fx distance; };  // 内側が正

struct FrameConstants {
    Camera camera;                  // 描画用カメラ
    Vec3 lodEye;                    // 分割数の計算に使うカメラの位置 (START で固定できる)
    Plane frustum[kFrustumPlanes];  // 同じく LOD 用カメラの視錐台
    bool adaptive;
    Factor uniformFactor;           // 一様モードの分割数
    int targetEdgePixels;           // 適応型で目標にする、三角形の辺の長さ (ピクセル)
};

// 投影
constexpr int kViewTop = 20, kViewWidth = 320, kViewHeight = 176;
constexpr int kFocal = 200;  // 画面までの距離 (ピクセル) = DX12 版の g_ProjScale
constexpr fx kNear = FX(0.25);
