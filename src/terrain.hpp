// 高さマップと、パッチの制御点
#pragma once
#include "shader_types.hpp"

constexpr int kGridSize = 16;       // 1 辺のパッチ数
constexpr int kCellsPerPatch = 8;   // パッチ 1 枚あたりの高さマップの区間数 (= 分割数の上限)
constexpr int kMapSize = kGridSize * kCellsPerPatch;

extern int16_t heightMap[kMapSize + 1][kMapSize + 1];  // ワールドの高さ (Q12)
extern uint8_t colorMap[kMapSize][kMapSize];           // 陰影を付けた地形の色 (パレット番号)
extern Patch patches[kGridSize][kGridSize];            // [z][x]

void createTerrain();
fx sampleTerrainHeight(fx gridX, fx gridZ);  // グリッド座標。範囲外は端の値
