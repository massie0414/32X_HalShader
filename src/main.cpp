// スーパー32X ハルシェーダー風サンプル。高さマップの地形を、カメラからの距離に応じて分割する
//
// A: 分割数の決め方  B: 分割モード  C: 表示  START: LOD を固定して外から見る  十字キー: 移動
#include "camera.hpp"
#include "hardware.hpp"
#include "hud.hpp"
#include "input.hpp"
#include "pipeline.hpp"
#include "terrain.hpp"

// 検証ツールがこの名前で参照する
struct AppState {
    uint32_t frames;  // 描画したフレーム数
    uint32_t fps;
    uint32_t tessMode, partitioning, display, frozen;
    Statistics statistics;
};
extern "C" AppState app_state;
AppState app_state;

namespace {
AppState& app = app_state;
FrameConstants frame;
FlyCamera fly;
OrbitCamera orbit;
Camera lodCamera;

constexpr int kTargetEdgePixels = 28;
constexpr uint32_t kTessModeCount = 4;
constexpr struct { const char* name; bool adaptive; Factor factor; } kTessModes[kTessModeCount] = {
    {"ADAPTIVE", true, 0},
    {"UNIFORM 1", false, 1 * kFactorOne},
    {"UNIFORM 2", false, 2 * kFactorOne},
    {"UNIFORM 4", false, 4 * kFactorOne},
};
constexpr const char* kPartitioningNames[kPartitioningCount] = {"FRACTIONAL ODD", "FRACTIONAL EVEN", "INTEGER", "POW2"};
constexpr const char* kDisplayNames[kDisplayModeCount] = {"SOLID/WIRE", "SOLID", "WIREFRAME", "HEATMAP"};

// ---- 画面の文字 --------------------------------------------------------------

constexpr int kStatsRow = kViewTop + kViewHeight + 3;

void drawStaticHud() {  // 操作したときだけ描き直す部分
    fillRect(0, 0, kScreenWidth, kViewTop, kHudBack);
    fillRect(0, kViewTop + kViewHeight, kScreenWidth, kScreenHeight - kViewTop - kViewHeight, kHudBack);
    drawText("32X HULL SHADER", 8, 3, kHudWhite, 2);
    if (app.frozen) drawText("LOD FROZEN", 200, 7, kHudRed);
    drawNumber(app.fps, drawText("FPS:", 276, 7, kHudLabel), 7, kHudValue);

    constexpr int row1 = kStatsRow + 9, row2 = row1 + 9;
    drawText(kTessModes[app.tessMode].name, drawText("A:", 8, row1, kHudLabel), row1, kHudValue);
    drawText(kPartitioningNames[app.partitioning], drawText("B:", 92, row1, kHudLabel), row1, kHudValue);
    drawText(kDisplayNames[app.display], drawText("C:", 218, row1, kHudLabel), row1, kHudValue);
    drawText(app.frozen ? "RESUME" : "FREEZE LOD", drawText("START:", 8, row2, kHudLabel), row2, kHudValue);
    drawText(app.frozen ? "PAD:ROTATE/ZOOM" : "PAD:TURN/MOVE", 218, row2, kHudLabel);
}

void drawDynamicHud() {  // 毎フレーム描き直す部分
    const Statistics& s = app.statistics;
    fillRect(0, kStatsRow, kScreenWidth, 7, kHudBack);
    int x = drawNumber(s.patches, drawText("PATCH:", 8, kStatsRow, kHudLabel), kStatsRow, kHudWhite);
    drawNumber(kGridSize * kGridSize, drawText("/", x, kStatsRow, kHudLabel), kStatsRow, kHudLabel);
    drawNumber(s.dsCalls, drawText("DS:", 122, kStatsRow, kHudLabel), kStatsRow, kHudWhite);
    drawNumber(s.triangles, drawText("TRIANGLE:", 218, kStatsRow, kHudLabel), kStatsRow, kHudWhite);
}

// ---- 表示の切り替え ------------------------------------------------------------

// 描き終わった面を次の VBlank で表示するよう予約する。切り替わるまで、次の面には描けない
uint16_t shownBuffer;
void requestFlip() {
    shownBuffer ^= 1;
    reg16(kFrameControl) = shownBuffer;
}
void waitFlip() {
    while ((reg16(kFrameControl) & 1u) != shownBuffer) {}
}

void initVideo() {
    reg16(kAdapterControl) = 0x8000;  // 32X VDP を SH-2 側で使う
    while (!(reg16(kAdapterControl) & 0x8000u)) {}
    for (uint32_t address = 0x20004014; address <= 0x2000401c; address += 2) {
        reg16(address) = 0;  // 割り込み要因をすべて消す
        reg16(address) = 0;
    }
    reg16(kBitmapMode) = 0;  // 準備中は画面を消す
    while (reg16(kFrameControl) & 2u) {}
    shownBuffer = reg16(kFrameControl) & 1u;
    for (int buffer = 0; buffer < 2; ++buffer) {
        volatile uint16_t* const table = reinterpret_cast<volatile uint16_t*>(0x24000000);
        for (int i = 0; i < 256; ++i) {
            const int line = i < kScreenHeight ? i : kScreenHeight - 1;
            table[i] = static_cast<uint16_t>((kFirstPixel + line * kScreenWidth) / 2);
        }
        fillRect(0, 0, kScreenWidth, kScreenHeight, kHudBack);
        requestFlip();
        waitFlip();
    }
    reg16(kScreenShift) = 0;
    for (uint32_t i = 0; i < 256; ++i) reg16(kPalette + i * 2) = palette[i];
}

// ---- 入力と定数バッファー --------------------------------------------------------

void handleButtons(uint16_t pressed) {
    if (pressed & kA) app.tessMode = (app.tessMode + 1) % kTessModeCount;
    if (pressed & kB) app.partitioning = (app.partitioning + 1) % kPartitioningCount;
    if (pressed & kC) app.display = (app.display + 1) % kDisplayModeCount;
    if (pressed & kStart) {
        app.frozen ^= 1;
        if (app.frozen) orbit.start(fly);
    }
}

void updateConstants(uint16_t pad, unsigned elapsed) {
    const int turn = (pad & kRight ? 1 : 0) - (pad & kLeft ? 1 : 0);
    const int move = (pad & kUp ? 1 : 0) - (pad & kDown ? 1 : 0);
    if (app.frozen) {
        // 描画用のカメラだけを動かす。HS が使う LOD 用カメラはそのまま
        orbit.update(turn, move, elapsed);
        frame.camera = orbit.camera();
    } else {
        fly.update(turn, move, elapsed);
        frame.camera = lodCamera = fly.camera();
        frame.lodEye = lodCamera.eye;
        extractFrustum(lodCamera, frame.frustum);
    }
    frame.adaptive = kTessModes[app.tessMode].adaptive;
    frame.uniformFactor = kTessModes[app.tessMode].factor;
    frame.targetEdgePixels = kTargetEdgePixels;
}
}  // namespace

extern "C" int main() {
    while (reg32(kMasterStatus) == 0x4d5f4f4bu) {}  // 68000 側の準備を待つ
    reg16(kCommand) = 0;
    initVideo();
    reg32(kSlaveStatus) = 0;  // スレーブを slave_main() へ進める
    while (readComm(kCompleted) != 0) {}
    createTerrain();
    fly.reset();

    const unsigned refreshRate = (reg16(kBitmapMode) & 0x8000u) ? 60 : 50;
    uint16_t lastTick = readComm(kVBlankCount), fpsTick = lastTick;
    unsigned fpsFrames = 0;
    int hudBuffers = 2;  // ダブルバッファーなので、変更は 2 面に描く

    for (;;) {
        // 表示が何 fps でも、動きの速さは実時間どおり
        const uint16_t tick = readComm(kVBlankCount);
        unsigned elapsed = static_cast<uint16_t>(tick - lastTick);
        lastTick = tick;
        if (elapsed > 15) elapsed = 15;
        const uint16_t pad = pollPad(), pressed = takePressed();
        handleButtons(pressed);
        if (pressed) hudBuffers = 2;
        updateConstants(pad, elapsed);

        const unsigned interval = static_cast<uint16_t>(tick - fpsTick);
        if (interval >= refreshRate) {
            const unsigned fps = (fpsFrames * refreshRate + interval / 2) / interval;
            if (fps != app.fps) hudBuffers = 2;
            app.fps = fps;
            fpsFrames = 0;
            fpsTick = tick;
        }

        runGeometry(frame, static_cast<Partitioning>(app.partitioning), static_cast<DisplayMode>(app.display), app.statistics);
        waitFlip();
        rasterize(frame, app.frozen ? &lodCamera : nullptr);
        if (hudBuffers) {
            drawStaticHud();
            --hudBuffers;
        }
        drawDynamicHud();
        if (app.frames == 0) reg16(kBitmapMode) = 1;  // 256 色、224 ライン
        requestFlip();
        ++fpsFrames;
        ++app.frames;
    }
}
