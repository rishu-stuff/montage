// Montage — four floats worked on at once: a pixel's red, green, blue and alpha, or four neighbours.
//
// The compilers' own vectors (GCC and Clang, so every platform the program is built for), which become SSE on Intel and
// NEON on ARM and need no newer processor than the program does. Each lane is worked out exactly as a single float would
// be, so a loop written with these gives the same pixels as the plain one.
#pragma once

#include <cstdint>
#include <cstring>

namespace montage {

using Float4 = float __attribute__((vector_size(16)));
using Int4 = int32_t __attribute__((vector_size(16)));

inline Float4 load4(const float* p) {
    Float4 v;
    std::memcpy(&v, p, sizeof v);
    return v;
}
inline void store4(float* p, Float4 v) { std::memcpy(p, &v, sizeof v); }
inline void store4(int32_t* p, Int4 v) { std::memcpy(p, &v, sizeof v); }
inline Float4 all4(float v) { return Float4{v, v, v, v}; }

// As std::clamp(v, 0.0f, 1.0f) in each lane (what is not a number stays so).
inline Float4 unit4(Float4 v) {
    const Float4 zero = all4(0), one = all4(1);
    v = v < zero ? zero : v;
    return one < v ? one : v;
}

inline Int4 toInt4(Float4 v) { return __builtin_convertvector(v, Int4); }

// Four RGBA pixels from `p` as their four reds, greens, blues and alphas, and back.
#if defined(__has_builtin) && __has_builtin(__builtin_shufflevector)
#define MONTAGE_SHUFFLE4(a, b, i, j, k, l) __builtin_shufflevector(a, b, i, j, k, l)
#else
#define MONTAGE_SHUFFLE4(a, b, i, j, k, l) __builtin_shuffle(a, b, Int4{i, j, k, l})
#endif
struct Pixels4 {
    Float4 r, g, b, a;
};
inline Pixels4 transposed(const Pixels4& p) {
    const Float4 lo1 = MONTAGE_SHUFFLE4(p.r, p.g, 0, 4, 1, 5), hi1 = MONTAGE_SHUFFLE4(p.r, p.g, 2, 6, 3, 7);
    const Float4 lo2 = MONTAGE_SHUFFLE4(p.b, p.a, 0, 4, 1, 5), hi2 = MONTAGE_SHUFFLE4(p.b, p.a, 2, 6, 3, 7);
    return {MONTAGE_SHUFFLE4(lo1, lo2, 0, 1, 4, 5), MONTAGE_SHUFFLE4(lo1, lo2, 2, 3, 6, 7), MONTAGE_SHUFFLE4(hi1, hi2, 0, 1, 4, 5),
            MONTAGE_SHUFFLE4(hi1, hi2, 2, 3, 6, 7)};
}
#undef MONTAGE_SHUFFLE4
inline Pixels4 loadPixels4(const float* p) { return transposed({load4(p), load4(p + 4), load4(p + 8), load4(p + 12)}); }
inline void storePixels4(float* p, const Pixels4& v) {
    const Pixels4 t = transposed(v);
    store4(p, t.r), store4(p + 4, t.g), store4(p + 8, t.b), store4(p + 12, t.a);
}

}  // namespace montage
