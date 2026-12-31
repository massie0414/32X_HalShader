// パッドの入力 (マスター SH-2 専用)
#pragma once
#include <stdint.h>

enum PadBit : uint16_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kB = 16, kC = 32, kA = 64, kStart = 128 };

// パッドの今の状態を返し、新しく押されたボタンを覚える。
// 1 フレームが長いと、その間に押して離したボタンを見落とす。そこで、描画の途中でも何度も呼ぶ
uint16_t pollPad();
// 前回から後に押されたボタン。呼ぶと消える
uint16_t takePressed();
