#pragma once
#include "shader_types.hpp"

Camera makeCamera(const Vec3& eye, uint16_t yaw, uint16_t pitch);  // pitch は下向きが正
void extractFrustum(const Camera& camera, Plane (&planes)[kFrustumPlanes]);

// 地形の上を飛ぶカメラ。操作がなければ島を周回する
struct FlyCamera {
    Vec3 eye;
    uint16_t yaw;
    int32_t gaze;     // 自動で飛ぶとき、進行方向から島の側へ向ける角度
    unsigned manual;  // 手動操作の残り時間 (VBlank 単位)

    void reset();
    void update(int turn, int move, unsigned elapsed);  // turn, move は -1, 0, 1
    Camera camera() const;
};

// START で LOD を固定している間、外から見下ろすカメラ
struct OrbitCamera {
    Vec3 pivot;
    uint16_t yaw;
    fx distance;

    void start(const FlyCamera& from);
    void update(int turn, int move, unsigned elapsed);
    Camera camera() const;
};
