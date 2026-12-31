// ハルシェーダー本体 (DX12 版の TerrainHS.hlsl にあたる)
//
//   (1) 制御点関数 hsMain
//       制御点を加工してドメインシェーダーへ渡す。この例ではそのまま通すだけ。
//   (2) パッチ定数関数 patchConstantHS
//       パッチ 1 枚につき 1 回呼ばれ、「どれくらい細かく分割するか」を決める。一番の役割。
//
// 入力だけから出力を決め、他のパッチを参照しないので、2 基の SH-2 が別々のパッチを同時に処理できる。
#include "hull_shader.hpp"

namespace {

// ベクトルの長さの近似 (誤差は 1 割以内)。平方根を使わない。
// 分割数の目安になればよく、同じ入力から必ず同じ値が出ることの方が大切。
fx approximateLength(const Vec3& v) {
    fx a = absolute(v.x), b = absolute(v.y), c = absolute(v.z), t;
    if (a < b) { t = a; a = b; b = t; }
    if (a < c) { t = a; a = c; c = t; }
    return a - (a >> 4) + ((b + c) >> 2) + ((b + c) >> 4);
}

// 辺 1 本の分割数を求める。
// 隣り合うパッチが共有する辺で分割数が食い違うと、すき間 (クラック) ができる。
// そこで「辺の両端の点」だけから計算し、どちらのパッチでも同じ値になるようにする。
Factor computeEdgeTessFactor(const FrameConstants& frame, const Vec3& p0, const Vec3& p1) {
    if (!frame.adaptive) return frame.uniformFactor;

    // 適応型: 辺が画面上で何ピクセルになるかを見積もり、目標の長さで割る。近いほど細かくなる
    const Vec3 center = {(p0.x + p1.x) >> 1, (p0.y + p1.y) >> 1, (p0.z + p1.z) >> 1};
    fx distance = approximateLength(center - frame.lodEye);
    if (distance < kNear) distance = kNear;
    const fx pixels = divide(approximateLength(p1 - p0) * 16, distance) * (kFocal / 8) >> 1;
    return divide(pixels >> 8, frame.targetEdgePixels << 16);
}

// 軸に平行な箱 (AABB) が視錐台の完全に外側にあるか
bool isOutsideFrustum(const FrameConstants& frame, const Vec3& low, const Vec3& high) {
    for (const Plane& plane : frame.frustum) {
        // 箱の頂点のうち、平面の法線方向に一番進んだ点。それですら外側なら、箱全体が外側
        const Vec3& n = plane.normal;
        const Vec3 p = {n.x >= 0 ? high.x : low.x, n.y >= 0 ? high.y : low.y, n.z >= 0 ? high.z : low.z};
        if (dot(n, p) + plane.distance < 0) return true;
    }
    return false;
}

inline Factor larger(Factor a, Factor b) { return a > b ? a : b; }
}  // namespace

bool patchConstantHS(const FrameConstants& frame, const Patch& patch, PatchConstants& output) {
    const Vec3 &p0 = patch.point[0]->worldPos, &p1 = patch.point[1]->worldPos;
    const Vec3 &p2 = patch.point[2]->worldPos, &p3 = patch.point[3]->worldPos;

    // 視錐台カリング: 画面に入らないパッチは、テッセレーター以降の処理ごと省く
    if (isOutsideFrustum(frame, {p0.x, patch.minY, p0.z}, {p3.x, patch.maxY, p3.z})) return false;

    // 辺の分割数 (SV_TessFactor)
    output.edges[0] = computeEdgeTessFactor(frame, p0, p2);  // u = 0 (左)
    output.edges[1] = computeEdgeTessFactor(frame, p0, p1);  // v = 0 (手前)
    output.edges[2] = computeEdgeTessFactor(frame, p1, p3);  // u = 1 (右)
    output.edges[3] = computeEdgeTessFactor(frame, p2, p3);  // v = 1 (奥)
    for (Factor& edge : output.edges) {
        if (edge < kFactorOne) edge = kFactorOne;
        if (edge > kMaxTessFactor * kFactorOne) edge = kMaxTessFactor * kFactorOne;
    }

    // 内部の分割数 (SV_InsideTessFactor): 向かい合う 2 辺の大きい方
    output.inside[0] = larger(output.edges[1], output.edges[3]);
    output.inside[1] = larger(output.edges[0], output.edges[2]);
    return true;
}

const ControlPoint& hsMain(const Patch& patch, int controlPointId) {
    return *patch.point[controlPointId];  // そのまま通す
}
