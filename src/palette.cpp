#include "palette.hpp"

#include "hardware.hpp"

namespace {
struct Rgb { double r, g, b; };  // 0 - 1

constexpr uint16_t pack(const Rgb& c) {
    const auto channel = [](double v) { return v <= 0 ? 0 : v >= 1 ? 31 : static_cast<int>(v * 31 + 0.5); };
    return rgb555(channel(c.r), channel(c.g), channel(c.b));
}
constexpr Rgb mix(const Rgb& a, const Rgb& b, double t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

struct Table {
    uint16_t color[256] = {};
    constexpr void material(int first, const Rgb& base) {
        for (int i = 0; i < kShades; ++i) {
            const double light = 0.12 + 0.98 * i / (kShades - 1);
            // 影には空の青が少し混ざる
            color[first + i] = pack({base.r * light, base.g * light + 0.015, base.b * light + 0.045});
        }
    }
    constexpr Table() {
        for (int i = 0; i < kSkySteps; ++i)
            color[kSky + i] = pack(mix({0.28, 0.50, 0.86}, {0.74, 0.86, 0.95}, static_cast<double>(i) / (kSkySteps - 1)));
        color[kHudBack] = rgb555(1, 1, 4);
        color[kHudWhite] = rgb555(30, 30, 30);
        color[kHudLabel] = rgb555(12, 20, 28);
        color[kHudValue] = rgb555(31, 25, 8);
        color[kHudRed] = rgb555(31, 8, 6);
        color[kWire] = rgb555(2, 4, 4);
        color[kHudFrustum] = rgb555(31, 4, 28);
        material(kWater, {0.16, 0.42, 0.66});
        material(kSand, {0.86, 0.76, 0.52});
        material(kGrass, {0.36, 0.62, 0.25});
        material(kRock, {0.58, 0.52, 0.47});
        material(kSnow, {0.95, 0.97, 1.00});
        // 寒色 = 粗い、暖色 = 細かい
        constexpr Rgb keys[] = {{0.10, 0.20, 0.85}, {0.05, 0.70, 0.90}, {0.20, 0.85, 0.30}, {0.98, 0.85, 0.15}, {0.95, 0.15, 0.10}};
        for (int i = 0; i < kHeatSteps; ++i) {
            const double t = 4.0 * i / (kHeatSteps - 1);
            const int k = t >= 4 ? 3 : static_cast<int>(t);
            const Rgb hue = mix(keys[k], keys[k + 1], t - k);
            for (int s = 0; s < kHeatShades; ++s) {
                const double light = 0.55 + 0.15 * s;
                color[kHeat + i * kHeatShades + s] = pack({hue.r * light, hue.g * light, hue.b * light});
            }
        }
    }
};
constexpr Table table;
}  // namespace

const uint16_t (&palette)[256] = table.color;
