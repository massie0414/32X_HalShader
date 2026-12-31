// 256 色パレットの割り当て
#pragma once
#include <stdint.h>

// 0 番は使わない (フレームバッファーのオーバーライト領域では「書き込まない」という意味になる)
constexpr uint8_t kSky = 1;
constexpr int kSkySteps = 20;

enum HudColor : uint8_t { kHudBack = 21, kHudWhite, kHudLabel, kHudValue, kHudRed, kWire, kHudFrustum };

// 地形の素材。1 つにつき 32 段階の明るさを持つ
enum Material : uint8_t { kWater = 32, kSand = 64, kGrass = 96, kRock = 128, kSnow = 160 };
constexpr int kShades = 32;

// テッセレーション係数のヒートマップ。16 段階 x 明るさ 4 段階
constexpr uint8_t kHeat = 192;
constexpr int kHeatSteps = 16, kHeatShades = 4;

extern const uint16_t (&palette)[256];
