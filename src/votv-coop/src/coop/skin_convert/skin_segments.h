// coop/skin_convert/skin_segments.h -- the transform of one part of a body, from the model's joints onto the player's.
// Private to coop/skin_convert.

#pragma once

#include "skin_math.h"

#include <optional>
#include <vector>

namespace coop::skin_convert {

// p' = player + turn (p - model).
struct Segment {
    Vec3 model{}, player{};
    Mat3 turn{};
};

// `v` at length 1; nothing for a vector too short to have a direction.
std::optional<Vec3> Unit(const Vec3& v);

// The reference place of a bone of the skin table.
Vec3 PlaceOfBone(int bone);

// A part between two joints: its near joint goes to `playerNear`, the direction to `far` turns onto the player's, it is
// scaled by `scale` across and by the joints' ratio along. False when the joints are closer than a hundredth of the
// model's `height`, or the part would be stretched along past 0.25..8 of `scale`; `along` is that ratio.
bool BetweenJoints(const Vec3& near, const Vec3& far, const Vec3& playerNear, const Vec3& playerFar, double scale,
                   double height, Segment& out, double& along);

// The foot: turned about the upright to point forward, scaled by `scale`, and in height so that the sole (`floor`, the
// model's lowest point) stands on the floor, within 0.6..1.2 of it. `own` are the foot's points. `shortened` is set
// when it is made lower.
Segment FootSegment(const Vec3& ankle, const Vec3& playerAnkle, const std::vector<Vec3>& own, double scale,
                    double floor, bool& shortened);

// The hand: turned to point sideways, `sx` 1 for the left and -1 for the right; the palm is not turned about that line.
Segment HandSegment(const Vec3& wrist, const Vec3& playerWrist, const std::vector<Vec3>& own, const Vec3& elbow,
                    double sx, double scale);

// The inverse transpose of `m`, what turns a normal. False for a flat matrix.
bool NormalTurn(const Mat3& m, Mat3& out);

}  // namespace coop::skin_convert
