// 固定小数点 (Q16.16) とベクトル。SH-2 には FPU がないため、すべて整数で計算する
#pragma once
#include <stdint.h>

using fx = int32_t;

// 定数専用。必ずコンパイル時に計算され、実行時に浮動小数点は残らない
consteval fx FX(double v) { return static_cast<fx>(v * 65536.0 + (v < 0 ? -0.5 : 0.5)); }

// DMULS.L (32x32 -> 64 ビット) の中央 32 ビット
inline fx mul(fx a, fx b) { return static_cast<fx>((static_cast<int64_t>(a) * b) >> 16); }

// a / b。SH-2 内蔵除算器 DIVU の 64/32 ビット除算を使う (約 39 サイクル)
inline fx divide(fx a, fx b) {
    auto* divu = reinterpret_cast<volatile int32_t*>(0xffffff00);
    divu[0] = b;                                                     // DVSR
    divu[4] = a >> 16;                                               // DVDNTH
    divu[5] = static_cast<int32_t>(static_cast<uint32_t>(a) << 16);  // DVDNTL: 書き込みで開始
    return divu[5];                                                  // 完了まで自動で待たされる
}

struct Vec3 { fx x, y, z; };
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, fx s) { return {mul(a.x, s), mul(a.y, s), mul(a.z, s)}; }

// 積和演算命令 MAC.L による内積。
// "m" の入力は、2 つのベクトルをメモリーへ書き終えてから実行するようコンパイラーに伝えるために必要
inline fx dot(const Vec3& u, const Vec3& v) {
    const Vec3 *a = &u, *b = &v;
    fx result, high;
    asm("clrmac\n\t"
        "mac.l @%2+,@%3+\n\tmac.l @%2+,@%3+\n\tmac.l @%2+,@%3+\n\t"
        "sts mach,%1\n\tsts macl,%0\n\txtrct %1,%0"
        : "=&r"(result), "=&r"(high), "+r"(a), "+r"(b)
        : "m"(u), "m"(v)
        : "mach", "macl");
    return result;
}
inline fx absolute(fx v) { return v < 0 ? -v : v; }

// 角度は 65536 で 1 周。uint16_t の桁あふれがそのまま周期になる
fx sine(uint16_t angle);
inline fx cosine(uint16_t angle) { return sine(static_cast<uint16_t>(angle + 0x4000)); }
