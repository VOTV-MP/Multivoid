// coop/skin_convert/skin_segments.cpp -- see skin_segments.h.

#include "skin_segments.h"

#include "coop/skin_file/skin_shape.h"

#include <algorithm>
#include <cmath>

namespace coop::skin_convert {

namespace {

constexpr double kMinJoint = 0.01;                    // of the model's height
constexpr double kStretchMin = 0.25, kStretchMax = 8.0;
constexpr double kSoleMin = 0.6, kSoleMax = 1.2;

// The smallest turn taking unit `a` onto unit `b`.
Mat3 Turn(const Vec3& a, const Vec3& b) {
    const Vec3 v = Cross(a, b);
    const double c = Dot(a, b);
    if (c < -0.999999) {
        const Vec3 o = *Unit(Cross(a, std::fabs(a[0]) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}));
        Mat3 out{};
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k) out[r][k] = 2 * o[r] * o[k] - (r == k ? 1 : 0);
        return out;
    }
    const Mat3 skew{Vec3{0, -v[2], v[1]}, Vec3{v[2], 0, -v[0]}, Vec3{-v[1], v[0], 0}};
    const Mat3 square = Times(skew, skew);
    Mat3 out = Uniform(1);
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) out[r][k] += skew[r][k] + square[r][k] / (1 + c);
    return out;
}

Mat3 ScaledBy(Mat3 m, double s) {
    for (auto& row : m)
        for (double& v : row) v *= s;
    return m;
}

Vec3 Mean(const std::vector<Vec3>& points) {
    Vec3 sum{};
    for (const Vec3& p : points) sum = Add(sum, p);
    const double n = static_cast<double>(points.size());
    return {sum[0] / n, sum[1] / n, sum[2] / n};
}

}  // namespace

std::optional<Vec3> Unit(const Vec3& v) {
    const double length = Length(v);
    if (length > 1e-9) return Vec3{v[0] / length, v[1] / length, v[2] / length};
    return std::nullopt;
}

// The table holds floats of two decimals: the numbers those name, not the nearest floats.
Vec3 PlaceOfBone(int bone) {
    const auto two = [](float v) { return std::nearbyint(static_cast<double>(v) * 100) / 100; };
    const coop::skin_file::BoneRow& row = coop::skin_file::kBones[bone];
    return {two(row.x), two(row.y), two(row.z)};
}

bool BetweenJoints(const Vec3& near, const Vec3& far, const Vec3& playerNear, const Vec3& playerFar, double scale,
                   double height, Segment& out, double& along) {
    Vec3 d = Sub(far, near);
    Vec3 p = Sub(playerFar, playerNear);
    const double lm = Length(d), lp = Length(p);
    if (!(lm > kMinJoint * height)) return false;
    const double a = lp / lm;
    along = a / scale;
    if (!(along >= kStretchMin && along <= kStretchMax)) return false;
    d = {d[0] / lm, d[1] / lm, d[2] / lm};
    p = {p[0] / lp, p[1] / lp, p[2] / lp};
    Mat3 stretch = Uniform(scale);
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) stretch[r][k] += (a - scale) * (d[r] * d[k]);
    out = Segment{near, playerNear, Times(Turn(d, p), stretch)};
    return true;
}

Segment FootSegment(const Vec3& ankle, const Vec3& playerAnkle, const std::vector<Vec3>& own, double scale,
                    double floor, bool& shortened) {
    Mat3 turn = Uniform(1);
    if (!own.empty()) {
        Vec3 d = Sub(Mean(own), ankle);
        d[2] = 0;
        if (const auto ahead = Unit(d)) turn = Turn(*ahead, Vec3{0, 1, 0});
    }
    turn = ScaledBy(turn, scale);
    const double high = (ankle[2] - floor) * scale;
    const double ratio = high > 0 ? std::min(kSoleMax, std::max(kSoleMin, playerAnkle[2] / high)) : kSoleMax;
    for (int k = 0; k < 3; ++k) turn[2][k] *= ratio;
    shortened |= ratio < 1;
    return Segment{ankle, playerAnkle, turn};
}

Segment HandSegment(const Vec3& wrist, const Vec3& playerWrist, const std::vector<Vec3>& own, const Vec3& elbow,
                    double sx, double scale) {
    std::optional<Vec3> d;
    if (!own.empty()) d = Unit(Sub(Mean(own), wrist));
    if (!d) d = Unit(Sub(wrist, elbow));
    const Mat3 turn = d ? Turn(*d, Vec3{sx, 0, 0}) : Uniform(1);
    return Segment{wrist, playerWrist, ScaledBy(turn, scale)};
}

bool NormalTurn(const Mat3& m, Mat3& out) {
    const Mat3 cofactor{Cross(m[1], m[2]), Cross(m[2], m[0]), Cross(m[0], m[1])};
    const double det = Dot(m[0], cofactor[0]);
    if (det == 0) return false;
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) out[r][k] = cofactor[r][k] / det;
    return true;
}

}  // namespace coop::skin_convert
