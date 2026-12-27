// Montage — a pixel between four others, its red, green, blue and alpha worked out at once (media/Float4.h).
//
// The same numbers as one channel after another gives, in a fraction of the time: the warps and smears of the picture
// effects read a few to a hundred of these for each pixel.
#pragma once

#include <cmath>

#include "media/Float4.h"

namespace montage {

// As int(std::floor(v)), without the call to the C library that needs on processors of the oldest kind we run on.
inline int floorToInt(double v) {
    if (!(std::fabs(v) < 1e9)) return int(std::floor(v));
    const int i = int(v);
    return i - (v < double(i));
}

// Between the upper two (a, b) and the lower two (c, d) pixels, `fx` of the way across and `fy` down.
inline Float4 between4(const float* a, const float* b, const float* c, const float* d, float fx, float fy) {
    const Float4 x = all4(fx), y = all4(fy), va = load4(a), vc = load4(c);
    const Float4 top = va + (load4(b) - va) * x, bottom = vc + (load4(d) - vc) * x;
    return top + (bottom - top) * y;
}

// Rows y0 to y1 of a picture `width` wide, a stretch of each at a time: a smear reads from many rows, and those of a
// short stretch stay in the processor's cache for the row after.
template <class F>
inline void inStretches(int width, int y0, int y1, F fn) {
    constexpr int kStretch = 96;
    for (int x0 = 0; x0 < width; x0 += kStretch)
        for (int y = y0; y < y1; ++y) fn(x0, x0 + kStretch < width ? x0 + kStretch : width, y);
}

}  // namespace montage
