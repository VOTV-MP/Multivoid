// coop/skin_convert/skin_fit.cpp -- see skin_fit.h. The model's file space is x left, y back, z up, the player's
// component space x left, y forward, z up, so y changes sign. A part of the body is one transform: its near joint goes
// to the player's, the direction to its far joint turns onto the player's, and it is scaled by the height ratio across
// and by the joints' ratio along. The head and the hands keep the height ratio every way.

#include "skin_fit.h"

#include "skin_segments.h"

#include "coop/skin_file/skin_shape.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace coop::skin_convert {

namespace {

using coop::skin_file::kBoneCount;
using coop::skin_file::kBones;

constexpr int kPelvis = 0, kBelly = 1, kChest = 2, kNeck = 3, kHead = 4;
constexpr int kThighR = 5, kCalfR = 6, kFootR = 7, kUpperarmR = 9, kForearmR = 10, kHandR = 11;
constexpr int kThighL = 24, kCalfL = 25, kFootL = 26, kUpperarmL = 28, kForearmL = 29, kHandL = 30;
static_assert(std::string_view(kBones[kChest].name) == "chest" && std::string_view(kBones[kHead].name) == "head");
static_assert(std::string_view(kBones[kThighR].name) == "thigh_R" && std::string_view(kBones[kFootR].name) == "foot_R");
static_assert(std::string_view(kBones[kUpperarmR].name) == "upperarm_R" &&
              std::string_view(kBones[kHandR].name) == "hand_R");
static_assert(std::string_view(kBones[kThighL].name) == "thigh_L" && std::string_view(kBones[kFootL].name) == "foot_L");
static_assert(std::string_view(kBones[kUpperarmL].name) == "upperarm_L" &&
              std::string_view(kBones[kHandL].name) == "hand_L");

constexpr double kTall = 190.9;          // the player's height, centimetres
constexpr double kWidthMin = 0.8, kWidthMax = 1.25;

// The places of the joints the fit stands on, in component space, by part and side (0 left, 1 right).
struct Joints {
    std::optional<Vec3> pelvis, neck, head;
    std::optional<Vec3> thigh[2], calf[2], foot[2], upperarm[2], forearm[2], hand[2];
};

class Fit {
public:
    // Reads the model into component space and settles whose role each bone takes; nothing of it can fail.
    Fit(const Model& model, const std::vector<Role>& roles, Fitted& out);
    Refusal Run();

private:
    int First(Part part, Side side) const;
    bool Under(int bone, int above) const;
    Refusal CollectJoints();
    void SettleSides();
    Refusal SettleHeight();
    void SettleSegments();
    bool Stretch(int slot, const Vec3& near, const Vec3& far, const Vec3& playerNear, const Vec3& playerFar,
                 double width = 1.0);
    Refusal Trunk();
    Refusal Limbs(int side);
    void Ends(int side);
    std::vector<Vec3> OwnPoints(int slot) const;
    Refusal Place();

    const Model& model_;
    const std::vector<Role>& roles_;
    Fitted& out_;
    std::vector<Vec3> points_;        // component space, the model's own size
    std::vector<Vec3> bonePlaces_;
    std::vector<int> follows_;        // per bone: the bone whose role it takes, or -1
    std::vector<Role> takes_;         // per bone: that role with its side settled
    std::vector<int> slot_;           // per bone: the skin table's number
    Joints joints_;
    std::optional<Segment> segments_[kBoneCount];
    bool swapLegs_ = false, swapArms_ = false;
    double floor_ = 0, height_ = 0, scale_ = 0;
    Vec3 hips_{}, chest_{};           // the middle of the hips and the chest joint
};

int Fit::First(Part part, Side side) const {
    for (size_t i = 0; i < roles_.size(); ++i) {
        if (roles_[i].part == part && roles_[i].side == side) return static_cast<int>(i);
    }
    return -1;
}

bool Fit::Under(int bone, int above) const {
    for (; bone >= 0; bone = model_.bones[bone].parent) {
        if (bone == above) return true;
    }
    return false;
}

// Component space is the file's with y turned back.
Vec3 ToComponent(const Vec3& v) { return {v[0], -v[1], v[2]}; }

Refusal Fit::CollectJoints() {
    const auto at = [&](Part part, Side side) -> std::optional<Vec3> {
        const int bone = First(part, side);
        if (bone < 0) return std::nullopt;
        return bonePlaces_[bone];
    };
    joints_.pelvis = at(Part::Pelvis, Side::None);
    joints_.head = at(Part::Head, Side::None);
    joints_.neck = at(Part::Neck, Side::None);
    for (int s = 0; s < 2; ++s) {
        const Side side = s == 0 ? Side::Left : Side::Right;
        joints_.thigh[s] = at(Part::Thigh, side);
        joints_.calf[s] = at(Part::Calf, side);
        joints_.foot[s] = at(Part::Foot, side);
        joints_.upperarm[s] = at(Part::UpperArm, side);
        joints_.forearm[s] = at(Part::Forearm, side);
        joints_.hand[s] = at(Part::Hand, side);
    }
    if (!joints_.pelvis) return Refusal::NoPelvis;
    if (First(Part::Spine, Side::None) < 0) return Refusal::NoSpine;
    if (!joints_.head) return Refusal::NoHead;
    if (!joints_.thigh[0] || !joints_.thigh[1]) return Refusal::NoThigh;
    if (!joints_.calf[0] || !joints_.calf[1]) return Refusal::NoCalf;
    if (!joints_.upperarm[0] || !joints_.upperarm[1]) return Refusal::NoUpperArm;
    if (!joints_.forearm[0] || !joints_.forearm[1]) return Refusal::NoForearm;
    if (!joints_.neck) joints_.neck = Scaled(Add(*joints_.upperarm[0], *joints_.upperarm[1]), 0.5);
    return Refusal::None;
}

// A side's letter is checked against where the joints lie: the player's left is +x. Legs by the thighs, arms by the
// upper arms.
void Fit::SettleSides() {
    swapLegs_ = (*joints_.thigh[0])[0] < (*joints_.thigh[1])[0];
    swapArms_ = (*joints_.upperarm[0])[0] < (*joints_.upperarm[1])[0];
    if (swapLegs_) {
        std::swap(joints_.thigh[0], joints_.thigh[1]);
        std::swap(joints_.calf[0], joints_.calf[1]);
        std::swap(joints_.foot[0], joints_.foot[1]);
    }
    if (swapArms_) {
        std::swap(joints_.upperarm[0], joints_.upperarm[1]);
        std::swap(joints_.forearm[0], joints_.forearm[1]);
        std::swap(joints_.hand[0], joints_.hand[1]);
    }
    for (Role& role : takes_) {
        const bool leg = role.part == Part::Thigh || role.part == Part::Calf || role.part == Part::Foot ||
                         role.part == Part::Toe;
        if (role.side != Side::None && (leg ? swapLegs_ : swapArms_))
            role.side = role.side == Side::Left ? Side::Right : Side::Left;
    }
}

// The model's height over the points its triangles use.
Refusal Fit::SettleHeight() {
    std::vector<bool> used(points_.size(), false);
    for (const Face& face : model_.faces) {
        for (const Corner& corner : face) used[corner.point] = true;
    }
    double low = 0, high = 0;
    bool any = false;
    for (size_t i = 0; i < points_.size(); ++i) {
        if (!used[i]) continue;
        const double z = points_[i][2];
        low = any ? std::min(low, z) : z;
        high = any ? std::max(high, z) : z;
        any = true;
    }
    if (!any || !(high - low >= 1e-3)) return Refusal::Shape;
    floor_ = low;
    height_ = high - low;
    scale_ = kTall / height_;
    return Refusal::None;
}

// The chest joint is the spine bone that lies nearest the player's chest along the line from the hips to the neck, or
// with none in reach the point there. A spine bone goes to the chest when it hangs from that bone, or lies no lower than
// that point.
void Fit::SettleSegments() {
    hips_ = Scaled(Add(*joints_.thigh[0], *joints_.thigh[1]), 0.5);
    const Vec3 axis = Sub(*joints_.neck, hips_);
    const std::optional<Vec3> along = Unit(axis);
    const double hipZ = PlaceOfBone(kThighL)[2];
    const double want = (PlaceOfBone(kChest)[2] - hipZ) / (PlaceOfBone(kNeck)[2] - hipZ);
    chest_ = Add(hips_, Scaled(axis, want));
    int chestBone = -1;
    double nearest = 0;
    for (size_t i = 0; along && i < roles_.size(); ++i) {
        if (roles_[i].part != Part::Spine) continue;
        const double t = Dot(Sub(bonePlaces_[i], hips_), *along) / Length(axis);
        if (!(t > 0.08 && t < 0.8)) continue;
        if (chestBone < 0 || std::fabs(t - want) < nearest) {
            nearest = std::fabs(t - want);
            chestBone = static_cast<int>(i);
        }
    }
    if (chestBone >= 0) chest_ = bonePlaces_[chestBone];

    slot_.resize(model_.bones.size());
    for (size_t i = 0; i < model_.bones.size(); ++i) {
        const Role role = takes_[i];
        const bool left = role.side == Side::Left;
        int slot = kPelvis;
        switch (role.part) {
            case Part::Spine: {
                const int from = follows_[i];
                const bool high = chestBone >= 0
                                      ? Under(from, chestBone)
                                      : along && Dot(Sub(bonePlaces_[from], hips_), *along) >=
                                                     Dot(Sub(chest_, hips_), *along) - 1e-6;
                slot = high ? kChest : kBelly;
                break;
            }
            case Part::Clavicle: slot = kChest; break;
            case Part::Neck: slot = kNeck; break;
            case Part::Head: slot = kHead; break;
            case Part::Thigh: slot = left ? kThighL : kThighR; break;
            case Part::Calf: slot = left ? kCalfL : kCalfR; break;
            case Part::Foot:
            case Part::Toe: slot = left ? kFootL : kFootR; break;
            case Part::UpperArm: slot = left ? kUpperarmL : kUpperarmR; break;
            case Part::Forearm: slot = left ? kForearmL : kForearmR; break;
            case Part::Hand:
            case Part::Finger: slot = left ? kHandL : kHandR; break;
            case Part::Pelvis:
            case Part::None: break;
        }
        slot_[i] = slot;
    }
}

// Lays the part `slot` between the model's joints `near` and `far`; `width` scales it sideways.
bool Fit::Stretch(int slot, const Vec3& near, const Vec3& far, const Vec3& playerNear, const Vec3& playerFar,
                  double width) {
    Segment segment;
    double along = 0;
    if (!BetweenJoints(near, far, playerNear, playerFar, scale_, height_, segment, along)) return false;
    for (double& v : segment.turn[0]) v *= width;
    segments_[slot] = segment;
    out_.largestStretch = std::max(out_.largestStretch, along);
    return true;
}

// The trunk runs from the middle of the hips through the chest joint to the neck.
Refusal Fit::Trunk() {
    if (!Unit(Sub(*joints_.neck, hips_))) return Refusal::Shape;
    const double wide = Length(Sub(*joints_.upperarm[0], *joints_.upperarm[1])) * scale_;
    const double width =
        std::min(kWidthMax, std::max(kWidthMin, 2 * PlaceOfBone(kUpperarmL)[0] / std::max(wide, 1e-6)));

    // The lower trunk runs from the player's hips, a place the table holds only as the two thighs' height.
    const Vec3 base{0, 0, PlaceOfBone(kThighL)[2]};
    if (!Stretch(kPelvis, hips_, chest_, base, PlaceOfBone(kChest))) return Refusal::Shape;
    segments_[kBelly] = segments_[kPelvis];
    if (!Stretch(kChest, chest_, *joints_.neck, PlaceOfBone(kChest), PlaceOfBone(kNeck), width)) return Refusal::Shape;
    if (!Stretch(kNeck, *joints_.neck, *joints_.head, PlaceOfBone(kNeck), PlaceOfBone(kHead))) return Refusal::Shape;
    segments_[kHead] = Segment{*joints_.head, PlaceOfBone(kHead), Uniform(scale_)};
    return Refusal::None;
}

std::vector<Vec3> Fit::OwnPoints(int slot) const {
    std::vector<Vec3> own;
    for (size_t i = 0; i < points_.size(); ++i) {
        if (slot_[model_.pointBone[i]] == slot) own.push_back(points_[i]);
    }
    return own;
}

Refusal Fit::Limbs(int side) {
    const bool left = side == 0;
    struct Limb {
        const std::optional<Vec3>& near;
        const std::optional<Vec3>& far;
        int slot, next;
    };
    const Limb limbs[] = {
        {joints_.thigh[side], joints_.calf[side], left ? kThighL : kThighR, left ? kCalfL : kCalfR},
        {joints_.upperarm[side], joints_.forearm[side], left ? kUpperarmL : kUpperarmR,
         left ? kForearmL : kForearmR},
        {joints_.calf[side], joints_.foot[side], left ? kCalfL : kCalfR, left ? kFootL : kFootR},
        {joints_.forearm[side], joints_.hand[side], left ? kForearmL : kForearmR, left ? kHandL : kHandR},
    };
    for (const Limb& limb : limbs) {
        Vec3 far{};
        Vec3 playerFar = PlaceOfBone(limb.next);
        if (limb.far) {
            far = *limb.far;
        } else if (limb.slot == kCalfL || limb.slot == kCalfR) {
            // A shin with no foot bone ends in its own sole: the point straight under the knee at the height of its
            // lowest point goes to the player's floor under the ankle.
            std::vector<Vec3> own = OwnPoints(limb.slot);
            const std::vector<Vec3> toes = OwnPoints(limb.next);
            own.insert(own.end(), toes.begin(), toes.end());
            double low = (*limb.near)[2];
            for (const Vec3& p : own) low = std::min(low, p[2]);
            if (!(low < (*limb.near)[2])) continue;
            far = {(*limb.near)[0], (*limb.near)[1], low};
            playerFar[2] = 0;
        } else {
            // A limb whose end has no bone runs to its own farthest point.
            const std::vector<Vec3> own = OwnPoints(limb.slot);
            if (own.empty()) continue;
            double most = -1;
            for (const Vec3& p : own) {
                const double length = Length(Sub(p, *limb.near));
                if (length > most) {
                    most = length;
                    far = p;
                }
            }
        }
        if (!Stretch(limb.slot, *limb.near, far, PlaceOfBone(limb.slot), playerFar)) return Refusal::Shape;
    }
    Ends(side);
    return Refusal::None;
}

// The foot and the hand hang on one joint.
void Fit::Ends(int side) {
    if (joints_.foot[side]) {
        const int slot = side == 0 ? kFootL : kFootR;
        segments_[slot] = FootSegment(*joints_.foot[side], PlaceOfBone(slot), OwnPoints(slot), scale_, floor_,
                                      out_.feetShortened);
    }
    if (joints_.hand[side]) {
        const int slot = side == 0 ? kHandL : kHandR;
        segments_[slot] = HandSegment(*joints_.hand[side], PlaceOfBone(slot), OwnPoints(slot), *joints_.forearm[side],
                                      side == 0 ? 1 : -1, scale_);
    }
}

Refusal Fit::Place() {
    // A part with no transform of its own takes that of the nearest part up the tree that has one.
    for (size_t b = 0; b < model_.bones.size(); ++b) {
        int j = static_cast<int>(b);
        while (!segments_[slot_[b]] && model_.bones[j].parent >= 0) {
            j = model_.bones[j].parent;
            if (segments_[slot_[j]]) segments_[slot_[b]] = segments_[slot_[j]];
        }
        if (!segments_[slot_[b]]) segments_[slot_[b]] = segments_[kPelvis];
    }
    out_.points.resize(points_.size());
    out_.pointBone.resize(points_.size());
    for (size_t i = 0; i < points_.size(); ++i) {
        const int slot = slot_[model_.pointBone[i]];
        const Segment& segment = *segments_[slot];
        out_.points[i] = Add(segment.player, Apply(segment.turn, Sub(points_[i], segment.model)));
        out_.pointBone[i] = static_cast<uint8_t>(slot);
    }
    out_.normals.resize(model_.normals.size());
    std::optional<Mat3> turns[kBoneCount];
    for (size_t i = 0; i < model_.normals.size(); ++i) {
        const int slot = slot_[model_.normalBone[i]];
        if (!turns[slot]) {
            Mat3 turn{};
            if (!NormalTurn(segments_[slot]->turn, turn)) return Refusal::Shape;
            turns[slot] = turn;
        }
        Vec3 n = Apply(*turns[slot], ToComponent(model_.normals[i]));
        const double length = Length(n);
        if (length > 0) n = {n[0] / length, n[1] / length, n[2] / length};
        out_.normals[i] = n;
    }
    return Refusal::None;
}

Fit::Fit(const Model& model, const std::vector<Role>& roles, Fitted& out) : model_(model), roles_(roles), out_(out) {
    points_.reserve(model_.points.size());
    for (const Vec3& p : model_.points) points_.push_back(ToComponent(p));
    bonePlaces_.reserve(model_.bones.size());
    for (const Bone& bone : model_.bones) bonePlaces_.push_back(ToComponent(bone.place));
    // A bone with no role follows the nearest one above it that has one, and the pelvis when none has.
    follows_.assign(model_.bones.size(), -1);
    takes_.assign(model_.bones.size(), Role{Part::Pelvis, Side::None});
    for (size_t i = 0; i < model_.bones.size(); ++i) {
        int j = static_cast<int>(i);
        while (j >= 0 && roles_[j].part == Part::None) j = model_.bones[j].parent;
        follows_[i] = j;
        if (j >= 0) takes_[i] = roles_[j];
    }
    for (const uint8_t bone : model_.pointBone) out_.unroledPoints += follows_[bone] < 0 ? 1 : 0;
}

Refusal Fit::Run() {
    if (const Refusal why = CollectJoints(); why != Refusal::None) return why;
    SettleSides();
    if (const Refusal why = SettleHeight(); why != Refusal::None) return why;
    SettleSegments();
    if (const Refusal why = Trunk(); why != Refusal::None) return why;
    for (int side = 0; side < 2; ++side) {
        if (const Refusal why = Limbs(side); why != Refusal::None) return why;
    }
    return Place();
}

}  // namespace

Refusal FitModel(const Model& model, const std::vector<Role>& roles, Fitted& out) {
    out = {};
    return Fit(model, roles, out).Run();
}

}  // namespace coop::skin_convert
