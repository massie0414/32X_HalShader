// 1 フレームの流れ (2 基の SH-2 が同時に実行)
//
//   1. パッチを市松模様に分け、HS → テッセレーター → DS → プリミティブ組み立て まで進める
//   2. 画面を上下に分け、背景と三角形を奥から順に描く
#include "pipeline.hpp"

#include "domain_shader.hpp"
#include "dual.hpp"
#include "hardware.hpp"
#include "hull_shader.hpp"
#include "input.hpp"
#include "palette.hpp"
#include "terrain.hpp"
#include "tessellator.hpp"

namespace {
constexpr int kPatchCount = kGridSize * kGridSize;
constexpr int kMaxPoints = 4200, kMaxPolygons = 4000;  // CPU 1 基あたり
constexpr int kBuckets = 64;

struct Point { int16_t x, y; };  // 表示域の左上が原点 (Q4)
struct Polygon {                 // 三角形。近クリップ面で切ると四角形にもなる
    uint16_t point[4];
    uint8_t count, color;
};

// 作業領域。CPU ごとに別なので、互いに待たずに書ける
struct Workspace {
    Point points[kMaxPoints];
    Polygon polygons[kMaxPolygons];
    int pointCount, polygonCount;
    // パッチ 1 枚分の一時領域
    Tessellation tessellation;
    DomainOutput vertices[kMaxDomainPoints];
    Polygon pending[kMaxDomainTriangles];
    fx depth[kMaxDomainTriangles];
    int16_t head[kBuckets], next[kMaxDomainTriangles];
    Statistics statistics;
};
Workspace workspaces[2];

struct PatchRange { uint16_t first, count; };
PatchRange ranges[kPatchCount];  // 描く順。担当した CPU は patchOrder から分かる
struct PatchId { uint8_t x, z; };
PatchId patchOrder[kPatchCount];

const FrameConstants* constants;
Partitioning partitioningMode;
DisplayMode displayMode;
int splitRow = kViewHeight / 2;  // ここより上をマスター、以下をスレーブが描く

inline int ownerOf(PatchId id) { return (id.x ^ id.z) & 1; }

// ---- パッチの順番 ---------------------------------------------------------------

// カメラから遠い行 (列) から順に並べる。
// 視線は格子の上を行も列も一方向に進むので、この順に描けばパッチの前後は必ず正しくなる
void farToNear(fx eye, uint8_t (&order)[kGridSize]) {
    const int cell = eye < 0 ? -1 : eye >> 16;
    int n = 0;
    for (int i = 0; i < cell && i < kGridSize; ++i) order[n++] = static_cast<uint8_t>(i);
    for (int i = kGridSize - 1; i > cell; --i) order[n++] = static_cast<uint8_t>(i);
    if (cell >= 0 && cell < kGridSize) order[n] = static_cast<uint8_t>(cell);
}

void orderPatches() {
    uint8_t columns[kGridSize], rows[kGridSize];
    farToNear(constants->camera.eye.x, columns);
    farToNear(constants->camera.eye.z, rows);
    PatchId* out = patchOrder;
    for (uint8_t z : rows)
        for (uint8_t x : columns) *out++ = {x, z};
}

// ---- 透視除算とクリップ -----------------------------------------------------------

Point project(const Vec3& view) {
    constexpr int kLimit = 16000;  // 桁あふれしない範囲 (画面の外、約 1000 ピクセル)
    const fx scale = divide((kFocal * 16) << 16, view.z);
    const auto axis = [scale](fx v, int center) {
        const int64_t p = center + ((static_cast<int64_t>(v) * scale) >> 32);
        const int32_t q = static_cast<int32_t>(p);
        return static_cast<int16_t>(q < -kLimit ? -kLimit : q > kLimit ? kLimit : q);
    };
    return {axis(view.x, kViewWidth * 8), axis(-view.y, kViewHeight * 8)};
}

// 辺 (内側の点 → 外側の点) が近クリップ面と交わる点。向きをそろえ、隣の三角形と同じ値にする
Vec3 intersectNear(const Vec3& inside, const Vec3& outside) {
    const fx t = divide(inside.z - kNear, inside.z - outside.z);
    return {inside.x + mul(outside.x - inside.x, t), inside.y + mul(outside.y - inside.y, t), kNear};
}

// 見える三角形を pending に加える
void assemble(Workspace& w, const uint8_t (&index)[3], int basePoint, int heatColor, int& count) {
    const DomainOutput* v[3] = {&w.vertices[index[0]], &w.vertices[index[1]], &w.vertices[index[2]]};
    Polygon& polygon = w.pending[count];
    int corners = 0;
    if (v[0]->view.z >= kNear && v[1]->view.z >= kNear && v[2]->view.z >= kNear) {
        for (int i = 0; i < 3; ++i) polygon.point[i] = static_cast<uint16_t>(basePoint + index[i]);
        corners = 3;
    } else {
        for (int i = 0; i < 3; ++i) {
            const int j = i == 2 ? 0 : i + 1;
            const Vec3 &a = v[i]->view, &b = v[j]->view;
            const bool insideA = a.z >= kNear, insideB = b.z >= kNear;
            if (insideA) polygon.point[corners++] = static_cast<uint16_t>(basePoint + index[i]);
            if (insideA != insideB && w.pointCount < kMaxPoints) {
                w.points[w.pointCount] = project(insideA ? intersectNear(a, b) : intersectNear(b, a));
                polygon.point[corners++] = static_cast<uint16_t>(w.pointCount++);
            }
        }
        if (corners < 3) return;
    }

    // 裏面と、画面の外にあるものを除く
    const Point &a = w.points[polygon.point[0]], &b = w.points[polygon.point[1]];
    const Point &c = w.points[polygon.point[2]], &d = corners == 4 ? w.points[polygon.point[3]] : a;
    if (corners == 3 ? (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y) <= 0
                     : (c.x - a.x) * (d.y - b.y) - (d.x - b.x) * (c.y - a.y) <= 0) return;
    if ((a.x & b.x & c.x & d.x) < 0 || (a.y & b.y & c.y & d.y) < 0) return;
    constexpr int right = kViewWidth * 16, bottom = kViewHeight * 16;
    if (a.x > right && b.x > right && c.x > right && d.x > right) return;
    if (a.y > bottom && b.y > bottom && c.y > bottom && d.y > bottom) return;

    // 三角形の重心で色を引く (ピクセルシェーダーの代わり)
    constexpr int kThird = 65536 / 3 * kCellsPerPatch;
    const auto cell = [](fx sum) { return static_cast<int>((static_cast<int64_t>(sum) * kThird) >> 32); };
    const int color = colorMap[cell(v[0]->gridZ + v[1]->gridZ + v[2]->gridZ)][cell(v[0]->gridX + v[1]->gridX + v[2]->gridX)];
    polygon.count = static_cast<uint8_t>(corners);
    polygon.color = static_cast<uint8_t>(displayMode == kWireframe ? heatColor + kHeatShades - 1
                                         : displayMode == kHeatmap ? heatColor + ((color & (kShades - 1)) >> 3)
                                                                   : color);
    w.depth[count++] = v[0]->view.z + v[1]->view.z + v[2]->view.z;
}

// パッチの中の三角形を奥から順に並べて、描画リストへ移す
void sortPolygons(Workspace& w, int count) {
    if (count == 0) return;
    fx nearest = w.depth[0];
    for (int i = 1; i < count; ++i)
        if (w.depth[i] < nearest) nearest = w.depth[i];
    for (int16_t& head : w.head) head = -1;
    for (int i = 0; i < count; ++i) {
        int bucket = (w.depth[i] - nearest) >> 13;
        if (bucket >= kBuckets) bucket = kBuckets - 1;
        w.next[i] = w.head[bucket];
        w.head[bucket] = static_cast<int16_t>(i);
    }
    for (int bucket = kBuckets - 1; bucket >= 0; --bucket)
        for (int i = w.head[bucket]; i >= 0; i = w.next[i]) w.polygons[w.polygonCount++] = w.pending[i];
}

// ---- 1. ジオメトリー処理 ----------------------------------------------------------

void processPatch(Workspace& w, const Patch& patch) {
    const FrameConstants& frame = *constants;

    // ハルシェーダー
    PatchConstants patchConstants;
    if (!patchConstantHS(frame, patch, patchConstants)) return;
    const ControlPoint* output[4];
    for (int i = 0; i < 4; ++i) output[i] = &hsMain(patch, i);

    // テッセレーター
    Tessellation& t = w.tessellation;
    tessellateQuad(patchConstants, partitioningMode, t);
    // 近クリップで増える点の分 (三角形 1 つにつき最大 2) も見込む
    if (w.pointCount + t.pointCount + t.triangleCount * 2 > kMaxPoints || w.polygonCount + t.triangleCount > kMaxPolygons) {
        ++w.statistics.dropped;
        return;
    }

    // ドメインシェーダー
    const int basePoint = w.pointCount;
    w.pointCount += t.pointCount;
    for (int i = 0; i < t.pointCount; ++i) {
        DomainOutput& vertex = w.vertices[i];
        dsMain(frame, t.points[i], *output[0], vertex);
        if (vertex.view.z >= kNear) w.points[basePoint + i] = project(vertex.view);
    }

    // 係数 1.0 - 8.0 をヒートマップの 16 色へ
    int heat = ((patchConstants.inside[0] + patchConstants.inside[1]) / 2 - kFactorOne) * kHeatSteps /
               ((kMaxTessFactor - 1) * kFactorOne);
    if (heat >= kHeatSteps) heat = kHeatSteps - 1;

    int count = 0;
    for (int i = 0; i < t.triangleCount; ++i) assemble(w, t.triangles[i], basePoint, kHeat + heat * kHeatShades, count);
    sortPolygons(w, count);
    ++w.statistics.patches;
    w.statistics.dsCalls += static_cast<uint32_t>(t.pointCount);
    w.statistics.triangles += static_cast<uint32_t>(t.triangleCount);
}

void geometryJob(int cpu) {
    Workspace& w = workspaces[cpu];
    w.pointCount = w.polygonCount = 0;
    w.statistics = {};
    for (int i = 0; i < kPatchCount; ++i) {
        if (cpu == 0) pollPad();
        const PatchId id = patchOrder[i];
        if (ownerOf(id) != cpu) continue;
        const int first = w.polygonCount;
        processPatch(w, patches[id.z][id.x]);
        ranges[i] = {static_cast<uint16_t>(first), static_cast<uint16_t>(w.polygonCount - first)};
    }
}

// ---- 2. ラスタライザー ------------------------------------------------------------

constexpr uint32_t kStartMask[4] = {0xffffffff, 0x00ffffff, 0x0000ffff, 0x000000ff};
constexpr uint32_t kEndMask[4] = {0, 0xff000000, 0xffff0000, 0xffffff00};

// 値が 0 のバイトは書き込まれない「オーバーライト領域」。
// 4 ピクセルをまとめて書いても 0 の所には前の絵が残るので、端の処理に読み出しが要らない
inline uint8_t* overwriteRow(int y) {
    return reinterpret_cast<uint8_t*>(0x24020000) + kFirstPixel + (kViewTop + y) * kScreenWidth;
}

struct Edge {
    int32_t x, step;  // 16.16 ピクセル
    int bottom;       // この行の手前まで有効
};

// 辺 a → b (下向き) が、行の中心を横切る位置。row は最初に描く行
inline void startEdge(Edge& edge, const Point& a, const Point& b, int row) {
    auto* const divu = reinterpret_cast<volatile int32_t*>(0xffffff00);
    divu[0] = b.y - a.y;
    divu[1] = (b.x - a.x) * 65536;  // 書き込みで 32/32 ビットの除算が始まる
    edge.bottom = (b.y + 7) >> 4;
    const int32_t offset = row * 16 + 8 - a.y;
    edge.step = divu[1];  // 終わるまで自動で待たされる
    edge.x = a.x * 4096 + static_cast<int32_t>((static_cast<int64_t>(offset) * edge.step) >> 4);
}

// 画面上で時計回りに並んだ凸多角形を、top 行から bottom 行の手前まで塗る。
// 中心が多角形に入る画素だけを塗るので、隣の三角形との隙間も重なりも生じない
void fillPolygon(const Point* const* p, int count, uint8_t color, int top, int bottom) {
    int highest = 0, low = p[0]->y, high = low;
    for (int i = 1; i < count; ++i) {
        const int y = p[i]->y;
        if (y < low) low = y, highest = i;
        if (y > high) high = y;
    }
    int row = (low + 7) >> 4, last = (high + 7) >> 4;
    if (row < top) row = top;
    if (last > bottom) last = bottom;
    if (row >= last) return;

    uint32_t fill = color;
    fill |= fill << 8;
    fill |= fill << 16;
    uint8_t* line = overwriteRow(row);
    int l = highest, r = highest;
    Edge left = {0, 0, row}, right = {0, 0, row};
    for (; row < last; ++row, line += kScreenWidth) {
        while (left.bottom <= row) {
            const int from = l;
            l = l ? l - 1 : count - 1;
            if (((p[l]->y + 7) >> 4) > row) startEdge(left, *p[from], *p[l], row);
            else if (p[l]->y < p[from]->y) return;
        }
        while (right.bottom <= row) {
            const int from = r;
            r = r + 1 < count ? r + 1 : 0;
            if (((p[r]->y + 7) >> 4) > row) startEdge(right, *p[from], *p[r], row);
            else if (p[r]->y < p[from]->y) return;
        }
        int x0 = (left.x + 0x7fff) >> 16, x1 = (right.x + 0x7fff) >> 16;
        left.x += left.step;
        right.x += right.step;
        if (x0 < 0) x0 = 0;
        if (x1 > kViewWidth) x1 = kViewWidth;
        if (x0 >= x1) continue;

        auto* out = reinterpret_cast<volatile uint32_t*>(line + (x0 & ~3));
        auto* const end = reinterpret_cast<volatile uint32_t*>(line + (x1 & ~3));
        const uint32_t first = fill & kStartMask[x0 & 3], rest = kEndMask[x1 & 3];
        if (out == end) {
            *out = first & rest;
            continue;
        }
        *out++ = first;
        while (out != end) *out++ = fill;
        if (rest) *out = fill & rest;
    }
}

// 線を top 行から bottom 行の手前まで描く。端点の順をそろえ、共有する辺がどちらの三角形からも同じ画素になるようにする
void drawLine(const Point* a, const Point* b, uint8_t color, int top, int bottom) {
    const int width = absolute(b->x - a->x), height = absolute(b->y - a->y);
    const Point* t;
    if (width > height) {
        if (a->x > b->x) { t = a; a = b; b = t; }
        int x = a->x >> 4, end = b->x >> 4;
        if (x < 0) x = 0;
        if (end > kViewWidth - 1) end = kViewWidth - 1;
        if (x > end) return;
        const int32_t slope = (b->y - a->y) * 65536 / width;
        int32_t y = a->y * 4096 + static_cast<int32_t>((static_cast<int64_t>(x * 16 + 8 - a->x) * slope) >> 4);
        for (; x <= end; ++x, y += slope) {
            const int row = y >> 16;
            if (row >= top && row < bottom) *backBuffer(x, kViewTop + row) = color;
        }
    } else {
        if (height == 0) return;
        if (a->y > b->y) { t = a; a = b; b = t; }
        int y = a->y >> 4, end = b->y >> 4;
        if (y < top) y = top;
        if (end > bottom - 1) end = bottom - 1;
        if (y > end) return;
        const int32_t slope = (b->x - a->x) * 65536 / height;
        int32_t x = a->x * 4096 + static_cast<int32_t>((static_cast<int64_t>(y * 16 + 8 - a->y) * slope) >> 4);
        for (; y <= end; ++y, x += slope)
            if (static_cast<uint32_t>(x >> 16) < static_cast<uint32_t>(kViewWidth)) *backBuffer(x >> 16, kViewTop + y) = color;
    }
}

void clearSky(int top, int bottom) {
    for (int y = top; y < bottom; ++y) {
        int step = y / 3;
        if (step >= kSkySteps) step = kSkySteps - 1;
        const uint32_t color = static_cast<uint32_t>(kSky + step) * 0x01010101u;
        auto* p = reinterpret_cast<volatile uint32_t*>(backBuffer(0, kViewTop + y));
        for (int i = kViewWidth / 16; i > 0; --i, p += 4) {
            p[0] = color;
            p[1] = color;
            p[2] = color;
            p[3] = color;
        }
    }
}

// LOD 用カメラの視錐台。頂点は [0] 目の位置、[1] - [4] 画面の四隅の方向
Point frustumPoints[5];
bool frustumVisible;

void projectFrustum(const Camera& lod) {
    const Camera& camera = constants->camera;
    frustumVisible = true;
    for (int i = 0; i < 5; ++i) {
        Vec3 p = lod.eye;
        if (i) {
            constexpr fx length = FX(3), halfWidth = FX(3.0 * (kViewWidth / 2) / kFocal), halfHeight = FX(3.0 * (kViewHeight / 2) / kFocal);
            p = p + lod.forward * length + lod.right * (i == 1 || i == 4 ? -halfWidth : halfWidth) +
                lod.up * (i <= 2 ? halfHeight : -halfHeight);
        }
        const Vec3 d = p - camera.eye, view = {dot(camera.right, d), dot(camera.up, d), dot(camera.forward, d)};
        if (view.z < kNear) frustumVisible = false;
        else frustumPoints[i] = project(view);
    }
}

void rasterJob(int cpu) {
    const int top = cpu ? splitRow : 0, bottom = cpu ? kViewHeight : splitRow;
    clearSky(top, bottom);
    const bool fill = displayMode != kWireframe, wire = displayMode != kSolid;
    for (int i = 0; i < kPatchCount; ++i) {
        if (cpu == 0) pollPad();
        const PatchRange range = ranges[i];
        const Workspace& w = workspaces[ownerOf(patchOrder[i])];
        const Polygon* polygon = w.polygons + range.first;
        for (int n = range.count; n > 0; --n, ++polygon) {
            const Point* corners[4];
            const int count = polygon->count;
            int low = 32767, high = -32768;
            for (int k = 0; k < count; ++k) {
                corners[k] = &w.points[polygon->point[k]];
                const int y = corners[k]->y;
                if (y < low) low = y;
                if (y > high) high = y;
            }
            if (low >= bottom * 16 || high < top * 16) continue;  // 担当の行にかからない
            if (fill) fillPolygon(corners, count, polygon->color, top, bottom);
            if (wire)
                for (int k = 0; k < count; ++k)
                    drawLine(corners[k], corners[k + 1 < count ? k + 1 : 0], fill ? static_cast<uint8_t>(kWire) : polygon->color, top, bottom);
        }
    }
    if (frustumVisible)
        for (int i = 1; i < 5; ++i) {
            drawLine(&frustumPoints[0], &frustumPoints[i], kHudFrustum, top, bottom);
            drawLine(&frustumPoints[i], &frustumPoints[i == 4 ? 1 : i + 1], kHudFrustum, top, bottom);
        }
}
}  // namespace

void runGeometry(const FrameConstants& frame, Partitioning partitioning, DisplayMode display, Statistics& statistics) {
    constants = &frame;
    partitioningMode = partitioning;
    displayMode = display;
    orderPatches();
    runOnBoth(geometryJob);
    const Statistics &a = workspaces[0].statistics, &b = workspaces[1].statistics;
    statistics = {a.patches + b.patches, a.dsCalls + b.dsCalls, a.triangles + b.triangles, a.dropped + b.dropped};
}

void rasterize(const FrameConstants& frame, const Camera* lodCamera) {
    constants = &frame;
    frustumVisible = false;
    if (lodCamera) projectFrustum(*lodCamera);
    // 先に終わった側の担当行を次のフレームで増やし、負荷を釣り合わせる
    splitRow += runOnBoth(rasterJob) ? -2 : 2;
    if (splitRow < 16) splitRow = 16;
    if (splitRow > kViewHeight - 16) splitRow = kViewHeight - 16;
}
