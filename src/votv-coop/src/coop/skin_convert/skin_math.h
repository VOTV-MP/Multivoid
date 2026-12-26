// coop/skin_convert/skin_math.h -- vectors, 3 x 3 matrices and a sine. Private to coop/skin_convert.

#pragma once

#include <array>
#include <cmath>

namespace coop::skin_convert {

using Vec3 = std::array<double, 3>;
using Mat3 = std::array<Vec3, 3>;   // rows

inline Vec3 Add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec3 Sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec3 Scaled(const Vec3& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

inline Vec3 Apply(const Mat3& m, const Vec3& v) { return {Dot(m[0], v), Dot(m[1], v), Dot(m[2], v)}; }

inline Mat3 Times(const Mat3& a, const Mat3& b) {
    Mat3 out{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
    return out;
}

inline Mat3 Uniform(double s) { return {Vec3{s, 0, 0}, Vec3{0, s, 0}, Vec3{0, 0, s}}; }

// Sine and cosine made of additions and multiplications alone, so that every PC gets the same bits: a C library picks
// its routine by the processor. For |x| under 1e6; pi / 2 is taken in two parts so that the first product is exact.
inline void SinCos(double x, double& sine, double& cosine) {
    constexpr double kHalfPiHigh = 0x1.921fb544p+0, kHalfPiLow = 0x1.0b4611a626331p-34;
    constexpr double kTwoOverPi = 0x1.45f306dc9c883p-1;
    const double k = std::nearbyint(x * kTwoOverPi);
    const double r = (x - k * kHalfPiHigh) - k * kHalfPiLow;
    const double z = r * r;
    // Taylor series; on |r| <= pi / 4 the first term left out is under 1e-18.
    const double s = r + r * z *
        (-1.0 / 6 + z * (1.0 / 120 + z * (-1.0 / 5040 + z * (1.0 / 362880 + z * (-1.0 / 39916800 +
        z * (1.0 / 6227020800.0 + z * (-1.0 / 1307674368000.0 + z / 355687428096000.0)))))));
    const double c = 1.0 + z *
        (-1.0 / 2 + z * (1.0 / 24 + z * (-1.0 / 720 + z * (1.0 / 40320 + z * (-1.0 / 3628800 +
        z * (1.0 / 479001600.0 + z * (-1.0 / 87178291200.0 + z / 20922789888000.0)))))));
    switch (static_cast<long long>(k) & 3) {
        case 0: sine = s; cosine = c; break;
        case 1: sine = c; cosine = -s; break;
        case 2: sine = -s; cosine = -c; break;
        default: sine = -c; cosine = s; break;
    }
}

}  // namespace coop::skin_convert
