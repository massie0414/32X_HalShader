// ドメインシェーダー本体 (DX12 版の TerrainDS.hlsl にあたる)
// 分割された点を高さマップで持ち上げ (ディスプレイスメントマッピング)、ビュー空間へ変換する。
#include "domain_shader.hpp"

#include "terrain.hpp"

void dsMain(const FrameConstants& frame, const DomainPoint& uv, const ControlPoint& firstPoint, DomainOutput& output) {
    // 制御点の座標を補間するのではなく、整数のグリッド座標に (u, v) を足す。
    // 共有する辺の点が、どちらのパッチから計算しても完全に同じ値になる (クラック防止)
    output.gridX = (firstPoint.gridX << 16) + uv.u;
    output.gridZ = (firstPoint.gridZ << 16) + uv.v;

    // パッチ 1 枚 = ワールドの 1.0 なので、グリッド座標がそのまま X, Z になる
    const Vec3 worldPos = {output.gridX, sampleTerrainHeight(output.gridX, output.gridZ), output.gridZ};

    const Camera& camera = frame.camera;
    const Vec3 d = worldPos - camera.eye;
    output.view = {dot(camera.right, d), dot(camera.up, d), dot(camera.forward, d)};
}
