// coop/skin_convert/mdl_roles.h -- which part of a body each bone of a model is, told by its name alone. Private to
// coop/skin_convert.

#pragma once

#include "mdl_read.h"

#include <cstdint>
#include <vector>

namespace coop::skin_convert {

enum class Part : uint8_t {
    None, Pelvis, Spine, Neck, Head, Clavicle, UpperArm, Forearm, Hand, Finger, Thigh, Calf, Foot, Toe,
};
enum class Side : uint8_t { None, Left, Right };

struct Role {
    Part part = Part::None;
    Side side = Side::None;
};

// One role a bone. Pelvis, spine, neck and head have no side; the others have one.
std::vector<Role> NameRoles(const std::vector<Bone>& bones);

}  // namespace coop::skin_convert
