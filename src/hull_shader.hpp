#pragma once
#include "shader_types.hpp"

// パッチ定数関数。戻り値が false ならパッチは捨てられる (係数 0 と同じ)
bool patchConstantHS(const FrameConstants& frame, const Patch& patch, PatchConstants& output);
// 制御点関数。出力する制御点 1 つにつき 1 回呼ばれる
const ControlPoint& hsMain(const Patch& patch, int controlPointId);
