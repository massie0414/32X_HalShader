// テッセレーター。GPU では固定機能にあたる
#pragma once
#include "shader_types.hpp"

constexpr int kMaxDomainPoints = 4 * kMaxTessFactor + (kMaxTessFactor - 1) * (kMaxTessFactor - 1);
constexpr int kMaxDomainTriangles = 2 * kMaxTessFactor * kMaxTessFactor;

struct Tessellation {
    DomainPoint points[kMaxDomainPoints];
    uint8_t triangles[kMaxDomainTriangles][3];  // 上 (+Y) から見て時計回り
    int pointCount, triangleCount;
};

void tessellateQuad(const PatchConstants& constants, Partitioning partitioning, Tessellation& output);
