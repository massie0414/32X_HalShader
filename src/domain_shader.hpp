#pragma once
#include "shader_types.hpp"

// テッセレーターが作った点 1 つにつき 1 回呼ばれる
void dsMain(const FrameConstants& frame, const DomainPoint& uv, const ControlPoint& firstPoint, DomainOutput& output);
