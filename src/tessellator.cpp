// 四角形ドメインの分割
//
//   +--+--+--+--+   外周の 4 辺は edges、内側の格子は inside で分割し、
//   |\/ \/ \/ \/|   その間の帯を三角形でつなぐ。
//   +--+-----+--+   辺ごとに分割数が違っても、帯の三角形が違いを吸収する。
//   | /|     |\ |
//   +--+-----+--+
#include "tessellator.hpp"

namespace {

// 0.0 - 1.0 を count 個の区間に分ける点
struct Division {
    int count;
    fx t[kMaxTessFactor + 1];
};

// partitioning 属性に従って 1 辺を分割する。
// 引数が同じなら結果も必ず同じなので、共有する辺の点は隣のパッチと完全に一致する。
void divide1D(Factor factor, Partitioning partitioning, Division& out) {
    int count = (factor + kFactorOne - 1) >> 8;  // 切り上げ
    switch (partitioning) {
    case kInteger:
        factor = count * kFactorOne;
        break;
    case kPow2:
        count = count <= 2 ? count : count <= 4 ? 4 : 8;
        factor = count * kFactorOne;
        break;
    case kFractionalEven:  // 2, 4, 6, 8
        if (factor < 2 * kFactorOne) factor = 2 * kFactorOne;
        count = count < 2 ? 2 : (count + 1) & ~1;
        break;
    default:  // kFractionalOdd: 1, 3, 5, 7
        if (factor > (kMaxTessFactor - 1) * kFactorOne) factor = (kMaxTessFactor - 1) * kFactorOne;
        count = ((factor + kFactorOne - 1) >> 8) | 1;
        break;
    }
    out.count = count;
    out.t[0] = 0;
    if (count > 1) {
        // 長さ 1 / factor の区間を count - 2 個並べ、残りを両端の 2 区間に等分する。
        // 端数がないときは全部同じ長さになり、増えるときは両端の区間が 0 から連続的に伸びる。
        const fx length = divide(kFactorOne, factor);
        fx t = (65536 - (count - 2) * length) >> 1;
        for (int i = 1; i < count; ++i, t += length) out.t[i] = t;
    }
    out.t[count] = 65536;
}

struct Builder {
    Tessellation& out;

    int point(fx u, fx v) {
        out.points[out.pointCount] = {u, v};
        return out.pointCount++;
    }
    void triangle(int a, int b, int c) {
        uint8_t* t = out.triangles[out.triangleCount++];
        t[0] = static_cast<uint8_t>(a);
        t[1] = static_cast<uint8_t>(b);
        t[2] = static_cast<uint8_t>(c);
    }

    // 外周の辺と、向かい合う内側の点の列を三角形でつなぐ。区間の中点が手前にある側から 1 つずつ進める
    void stitch(const uint8_t* outer, const Division& outerT, int inner, int innerStep, const Division& innerT, bool flip) {
        const fx *a = outerT.t, *b = innerT.t + 1;
        int restOuter = outerT.count, restInner = innerT.count - 2;
        while (restOuter > 0 || restInner > 0) {
            if (restInner == 0 || (restOuter > 0 && a[0] + a[1] <= b[0] + b[1])) {
                flip ? triangle(outer[0], outer[1], inner) : triangle(outer[0], inner, outer[1]);
                ++outer; ++a; --restOuter;
            } else {
                const int next = inner + innerStep;
                flip ? triangle(outer[0], next, inner) : triangle(outer[0], inner, next);
                inner = next; ++b; --restInner;
            }
        }
    }
};
}  // namespace

void tessellateQuad(const PatchConstants& constants, Partitioning partitioning, Tessellation& output) {
    output.pointCount = output.triangleCount = 0;
    Builder build{output};
    const int corners[4] = {build.point(0, 0), build.point(65536, 0), build.point(0, 65536), build.point(65536, 65536)};

    Division edges[4], inside[2];
    bool split = false;
    for (int i = 0; i < 4; ++i) {
        divide1D(constants.edges[i], partitioning, edges[i]);
        split |= edges[i].count > 1;
    }
    if (!split) {  // 分割なし。内部の分割数は外周の最大なので、こちらも 1
        build.triangle(corners[0], corners[2], corners[3]);
        build.triangle(corners[0], corners[3], corners[1]);
        return;
    }
    for (int i = 0; i < 2; ++i) {
        // 外周のどこかを分割するなら、内側にも点が要る。1 は「1 より少し大きい」とみなす (D3D と同じ規則)
        const Factor factor = constants.inside[i];
        divide1D(factor > kFactorOne ? factor : kFactorOne + 1, partitioning, inside[i]);
    }

    // 内側の格子
    const Division &u = inside[0], &v = inside[1];
    const int columns = u.count - 1, rows = v.count - 1, first = output.pointCount;
    for (int j = 1; j <= rows; ++j)
        for (int i = 1; i <= columns; ++i) build.point(u.t[i], v.t[j]);
    for (int j = 0; j < rows - 1; ++j)
        for (int i = 0; i < columns - 1; ++i) {
            const int a = first + j * columns + i, b = a + 1, c = a + columns, d = c + 1;
            build.triangle(a, c, d);
            build.triangle(a, d, b);
        }

    // 外周。点は必ず +u / +v の向きに並べる
    static constexpr uint8_t ends[4][2] = {{0, 2}, {0, 1}, {1, 3}, {2, 3}};
    for (int e = 0; e < 4; ++e) {
        const Division& edge = edges[e];
        uint8_t index[kMaxTessFactor + 1];
        index[0] = static_cast<uint8_t>(corners[ends[e][0]]);
        index[edge.count] = static_cast<uint8_t>(corners[ends[e][1]]);
        for (int i = 1; i < edge.count; ++i) {
            const fx t = edge.t[i];
            index[i] = static_cast<uint8_t>(e == 0   ? build.point(0, t)
                                            : e == 1 ? build.point(t, 0)
                                            : e == 2 ? build.point(65536, t)
                                                     : build.point(t, 65536));
        }
        switch (e) {
        case 0: build.stitch(index, edge, first, columns, v, true); break;
        case 1: build.stitch(index, edge, first, 1, u, false); break;
        case 2: build.stitch(index, edge, first + columns - 1, columns, v, false); break;
        case 3: build.stitch(index, edge, first + (rows - 1) * columns, 1, u, true); break;
        }
    }
}
