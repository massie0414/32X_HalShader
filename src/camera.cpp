#include "camera.hpp"

#include "terrain.hpp"

namespace {
constexpr uint16_t degrees(double v) { return static_cast<uint16_t>(static_cast<int32_t>(v * 65536 / 360)); }
constexpr uint16_t kPitch = degrees(15), kOrbitPitch = degrees(48);
constexpr fx kCenter = kGridSize << 15;
constexpr fx kSpeed = FX(0.018);  // 1/60 秒あたり
constexpr int32_t kGaze = degrees(38);
constexpr unsigned kManualTime = 600;

fx clampPosition(fx v) {
    constexpr fx low = FX(0.6), high = (kGridSize << 16) - FX(0.6);
    return v < low ? low : v > high ? high : v;
}
}  // namespace

Camera makeCamera(const Vec3& eye, uint16_t yaw, uint16_t pitch) {
    const fx sy = sine(yaw), cy = cosine(yaw), sp = sine(pitch), cp = cosine(pitch);
    return {eye, {cy, 0, -sy}, {mul(sy, sp), cp, mul(cy, sp)}, {mul(sy, cp), -sp, mul(cy, cp)}};
}

void extractFrustum(const Camera& camera, Plane (&planes)[kFrustumPlanes]) {
    // 画面の端を通る平面の法線。符号だけを使うので正規化しない
    const Vec3 side = camera.forward * FX(static_cast<double>(kViewWidth / 2) / kFocal);
    const Vec3 vertical = camera.forward * FX(static_cast<double>(kViewHeight / 2) / kFocal);
    planes[0].normal = camera.forward;
    planes[1].normal = side + camera.right;
    planes[2].normal = side - camera.right;
    planes[3].normal = vertical - camera.up;
    planes[4].normal = vertical + camera.up;
    for (Plane& plane : planes) plane.distance = -dot(plane.normal, camera.eye);
    planes[0].distance -= kNear;
}

void FlyCamera::reset() {
    eye = {kCenter + FX(5.6), FX(2.0), kCenter - FX(2.0)};
    yaw = 0;
    gaze = kGaze;
    manual = 0;
}

void FlyCamera::update(int turn, int move, unsigned elapsed) {
    const fx step = kSpeed * static_cast<int32_t>(elapsed);
    if (turn || move) {
        if (!manual) yaw = static_cast<uint16_t>(yaw - gaze), gaze = 0;  // 今見ている向きから操作を始める
        manual = kManualTime;
        yaw = static_cast<uint16_t>(yaw + turn * 200 * static_cast<int>(elapsed));
        eye.x += mul(sine(yaw), step) * move * 2;
        eye.z += mul(cosine(yaw), step) * move * 2;
    } else if (manual) {
        manual = manual > elapsed ? manual - elapsed : 0;
    } else {
        // 島の中心のまわりを反時計回りに飛ぶ。半径が目標からずれたら内か外へ向ける
        constexpr fx radius = FX(5.6);
        const fx x = eye.x - kCenter, z = eye.z - kCenter;
        const fx error = FX(1) - divide(mul(x, x) + mul(z, z), mul(radius, radius));
        const fx targetX = mul(x, error) - z, targetZ = mul(z, error) + x;
        const fx cross = mul(targetX, cosine(yaw)) - mul(targetZ, sine(yaw));  // 正なら右へ曲がる
        int32_t rate = cross >> 10;
        if (mul(targetX, sine(yaw)) + mul(targetZ, cosine(yaw)) < 0) rate = cross < 0 ? -160 : 160;
        rate = rate > 160 ? 160 : rate < -160 ? -160 : rate;
        yaw = static_cast<uint16_t>(yaw + rate * static_cast<int>(elapsed));
        gaze += (kGaze - gaze) * static_cast<int32_t>(elapsed) / 64;
        eye.x += mul(sine(yaw), step);
        eye.z += mul(cosine(yaw), step);
    }
    eye.x = clampPosition(eye.x);
    eye.z = clampPosition(eye.z);

    // 足元と少し先の高い方から一定の高さを、なめらかに保つ
    const uint16_t facing = static_cast<uint16_t>(yaw - gaze);
    const fx ground = sampleTerrainHeight(eye.x, eye.z);
    const fx ahead = sampleTerrainHeight(eye.x + sine(facing), eye.z + cosine(facing));
    const fx target = (ground > ahead ? ground : ahead) + FX(1.0);
    eye.y += (target - eye.y) / 32 * static_cast<int32_t>(elapsed);
    if (eye.y < ground + FX(0.6)) eye.y = ground + FX(0.6);
}

Camera FlyCamera::camera() const { return makeCamera(eye, static_cast<uint16_t>(yaw - gaze), kPitch); }

void OrbitCamera::start(const FlyCamera& from) {
    const auto facing = static_cast<uint16_t>(from.yaw - from.gaze);
    pivot = {from.eye.x + sine(facing) * 5, FX(0.5), from.eye.z + cosine(facing) * 5};
    yaw = static_cast<uint16_t>(facing + degrees(25));
    distance = FX(12);
}

void OrbitCamera::update(int turn, int move, unsigned elapsed) {
    const int time = static_cast<int>(elapsed);
    yaw = static_cast<uint16_t>(yaw + turn * 200 * time);
    distance -= move * FX(0.08) * time;
    if (distance < FX(7)) distance = FX(7);
    if (distance > FX(20)) distance = FX(20);
}

Camera OrbitCamera::camera() const {
    Camera result = makeCamera(pivot, yaw, kOrbitPitch);
    result.eye = pivot - result.forward * distance;
    return result;
}
