// ハルシェーダーからラスタライザーまでをつなぐ、パイプライン全体
#pragma once
#include "shader_types.hpp"

enum DisplayMode : uint32_t { kSolidWire, kSolid, kWireframe, kHeatmap, kDisplayModeCount };

struct Statistics {
    uint32_t patches;    // HS を通過した (捨てられなかった) パッチ
    uint32_t dsCalls;    // DS の呼び出し回数
    uint32_t triangles;  // テッセレーターが作った三角形
    uint32_t dropped;    // バッファーが足りずに捨てたパッチ (0 のはず)
};

// ジオメトリー処理: HS → テッセレーター → DS → クリップ・並べ替え。フレームバッファーには触らない
void runGeometry(const FrameConstants& frame, Partitioning partitioning, DisplayMode display, Statistics& statistics);
// 塗りつぶし。lodCamera を渡すと、その視錐台も線で描く
void rasterize(const FrameConstants& frame, const Camera* lodCamera);
