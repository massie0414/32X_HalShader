#include "terrain.hpp"

#include "palette.hpp"

int16_t heightMap[kMapSize + 1][kMapSize + 1];
uint8_t colorMap[kMapSize][kMapSize];
Patch patches[kGridSize][kGridSize];

namespace {
constexpr int kSeaLevel = 0;  // これより低い所は海面にそろえる
ControlPoint controlPoints[kGridSize + 1][kGridSize + 1];

uint32_t hash(int x, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 0x27d4eb2du ^ static_cast<uint32_t>(z) * 0x165667b1u ^ 0x5f3759dfu;
    h = (h ^ h >> 15) * 0x85ebca6bu;
    return h ^ h >> 13;
}

// パーリンノイズ。座標は Q8、戻り値は Q12 で、およそ -0.7 - 0.7
int perlin(int x, int z) {
    static constexpr int8_t gradients[8][2] = {{16, 0}, {11, 11}, {0, 16}, {-11, 11}, {-16, 0}, {-11, -11}, {0, -16}, {11, -11}};
    const int cellX = x >> 8, cellZ = z >> 8, fx8 = x & 255, fz8 = z & 255;
    const auto corner = [&](int i, int j) {
        const int8_t* g = gradients[hash(cellX + i, cellZ + j) & 7];
        return g[0] * (fx8 - i * 256) + g[1] * (fz8 - j * 256);  // Q12
    };
    const auto fade = [](int t) { return t * t * (768 - 2 * t) >> 16; };
    const int u = fade(fx8), v = fade(fz8);
    const int a = corner(0, 0), b = corner(1, 0), c = corner(0, 1), d = corner(1, 1);
    const int low = a + ((b - a) * u >> 8), high = c + ((d - c) * u >> 8);
    return low + ((high - low) * v >> 8);
}

int terrainHeight(int x, int z) {
    // 細かさを倍、強さを半分にしながら重ねる
    int sum = 0;
    for (int octave = 0; octave < 5; ++octave)
        sum += perlin((x << octave) * 8 + octave * 1700, (z << octave) * 8 + octave * 900) >> octave;
    // 端へ向かって海に沈め、島にする
    const int dx = (x - kMapSize / 2) * 64, dz = (z - kMapSize / 2) * 64;  // 端で 4096
    const int distance = (dx * dx + dz * dz) >> 12;                        // 中心からの距離の 2 乗 (Q12)
    int h = 2300 + sum * 3 / 2 - distance * 3 / 4;
    if (h > 0) h = h / 2 + (h * h >> 12) * 5 / 4;  // 低い所はなだらかに、高い所は険しく
    if (h > 14000) h = 14000;
    return h < kSeaLevel ? kSeaLevel : h;
}

uint32_t squareRoot(uint32_t v) {
    uint32_t root = 0;
    for (uint32_t bit = 1u << 30; bit; bit >>= 2) {
        if (v >= root + bit) {
            v -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
    }
    return root;
}

// ピクセルシェーダーの代わりに、素材と陰影を起動時に計算しておく。
// 法線を高さマップから求めるので、陰影は分割数の影響を受けない (DX12 版と同じ考え方)
uint8_t surfaceColor(int x, int z) {
    const int a = heightMap[z][x], b = heightMap[z][x + 1], c = heightMap[z + 1][x], d = heightMap[z + 1][x + 1];
    const int height = (a + b + c + d) >> 2;
    if (height == kSeaLevel) return kWater + 20 + (hash(x, z) & 3);

    // 1 区間は 4096 / 8 = 512 なので、傾きを Q8 にするには差 (2 区間分の和) を 4 で割る
    const int slopeX = (b + d - a - c) >> 2, slopeZ = (c + d - a - b) >> 2;
    const int length = static_cast<int>(squareRoot(static_cast<uint32_t>(slopeX * slopeX + slopeZ * slopeZ + 256 * 256)));
    // 太陽の向き (-0.62, 0.62, -0.48)
    int light = (slopeX * 159 + 256 * 159 + slopeZ * 123) / length;  // Q8
    if (light < 0) light = 0;
    int shade = 5 + light * 27 / 256;
    if (shade > kShades - 1) shade = kShades - 1;

    const int noise = static_cast<int>(hash(x, z + 500) & 1023) - 512;  // 境目をぼかす
    int material = kGrass;
    if (height < 330 + noise / 4) material = kSand;
    else if (height > 7000 + noise * 2 && length < 520) material = kSnow;
    else if (length > 390 + noise / 8 || height > 5200 + noise * 2) material = kRock;
    return static_cast<uint8_t>(material + shade);
}
}  // namespace

fx sampleTerrainHeight(fx gridX, fx gridZ) {
    constexpr int32_t kLast = kMapSize << 8;
    int32_t x = gridX >> 5, z = gridZ >> 5;  // 高さマップの座標 (Q8)
    x = x < 0 ? 0 : x > kLast ? kLast : x;
    z = z < 0 ? 0 : z > kLast ? kLast : z;
    // 右端と奥の端では、1 つ手前の区間の終点とみなす
    const int column = x == kLast ? kMapSize - 1 : x >> 8, row = z == kLast ? kMapSize - 1 : z >> 8;
    const int u = x - (column << 8), v = z - (row << 8);
    const int16_t *near = &heightMap[row][column], *far = near + kMapSize + 1;
    const int a = near[0] * 256 + (near[1] - near[0]) * u, b = far[0] * 256 + (far[1] - far[0]) * u;  // Q20
    return (a + ((b - a) >> 8) * v) >> 4;
}

void createTerrain() {
    for (int z = 0; z <= kMapSize; ++z)
        for (int x = 0; x <= kMapSize; ++x) heightMap[z][x] = static_cast<int16_t>(terrainHeight(x, z));
    for (int z = 0; z < kMapSize; ++z)
        for (int x = 0; x < kMapSize; ++x) colorMap[z][x] = surfaceColor(x, z);

    // 頂点シェーダーにあたる処理。地形は動かないので、毎フレームではなく 1 度だけ計算する
    for (int z = 0; z <= kGridSize; ++z)
        for (int x = 0; x <= kGridSize; ++x) {
            const fx gridX = x << 16, gridZ = z << 16;
            controlPoints[z][x] = {{gridX, sampleTerrainHeight(gridX, gridZ), gridZ}, x, z};
        }
    for (int z = 0; z < kGridSize; ++z)
        for (int x = 0; x < kGridSize; ++x) {
            int low = 32767, high = 0;
            for (int j = 0; j <= kCellsPerPatch; ++j)
                for (int i = 0; i <= kCellsPerPatch; ++i) {
                    const int h = heightMap[z * kCellsPerPatch + j][x * kCellsPerPatch + i];
                    if (h < low) low = h;
                    if (h > high) high = h;
                }
            patches[z][x] = {{&controlPoints[z][x], &controlPoints[z][x + 1], &controlPoints[z + 1][x],
                              &controlPoints[z + 1][x + 1]}, low * 16, high * 16};
        }
}
