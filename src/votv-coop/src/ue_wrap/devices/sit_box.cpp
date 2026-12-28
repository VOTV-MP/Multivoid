// ue_wrap/devices/sit_box.cpp -- see ue_wrap/devices/sit_box.h.

#include "ue_wrap/devices/sit_box.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/root_frame.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace ue_wrap::sit_box {
namespace {

namespace R = reflection;
namespace P = profile;

constexpr int kMaxWalk = 64;       // components of one chair visited
constexpr int kMaxChildren = 256;  // past it a count is not a count

// The seated body's actor from the sitter's capsule, in the box's axes: 80 cm ahead and 145 below. Its pelvis is then drawn
// 14 cm behind the capsule's middle and 41 below it (the seat pose's pelvis, coop/interactables/atv_passenger_places).
constexpr FVector kBodyFromCapsule{80.f, 0.f, -145.f};

bool IsBox(void* actor) {
    for (void* c = actor ? R::ClassOf(actor) : nullptr; c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), L"sitBox_C")) return true;
    return false;
}

// The chair's boxes with the names of the components they hang on, in the names' order: down the chair's own components, where
// a child that a box owns names that box.
std::vector<std::pair<std::wstring, void*>> BoxesOf(void* chair) {
    std::vector<std::pair<std::wstring, void*>> boxes;
    void* const root = chair && R::IsLive(chair) ? engine::RootComponentOf(chair) : nullptr;
    if (!root) return boxes;
    std::vector<void*> todo{root};
    for (int visited = 0; !todo.empty() && visited < kMaxWalk; ++visited) {
        void* const comp = todo.back();
        todo.pop_back();
        const uint8_t* const at = static_cast<const uint8_t*>(comp) + P::off::USceneComponent_AttachChildren;
        void* const* const children = *reinterpret_cast<void* const* const*>(at);
        const int32_t num = *reinterpret_cast<const int32_t*>(at + 8);
        if (!children || num <= 0 || num > kMaxChildren) continue;
        for (int32_t i = 0; i < num; ++i) {
            void* const child = children[i];
            if (!child || !R::IsLive(child)) continue;
            void* const owner = R::OuterOf(child);
            if (owner == chair) todo.push_back(child);
            else if (IsBox(owner)) boxes.emplace_back(R::ToString(R::NameOf(comp)), owner);
        }
    }
    std::sort(boxes.begin(), boxes.end());
    return boxes;
}

}  // namespace

int IndexOf(void* chair, void* box) {
    const auto boxes = BoxesOf(chair);
    for (size_t i = 0; i < boxes.size() && i < kMaxBoxes; ++i)
        if (boxes[i].second == box) return static_cast<int>(i);
    return -1;
}

void* At(void* chair, int index) {
    const auto boxes = BoxesOf(chair);
    return index >= 0 && index < kMaxBoxes && static_cast<size_t>(index) < boxes.size() ? boxes[static_cast<size_t>(index)].second
                                                                                      : nullptr;
}

void* PlaceOf(void* player) {
    static R::InstanceOffset sPlace{L"sitPlace"};
    const int32_t off = player && R::IsLive(player) ? sPlace.Of(player) : -1;
    void* const box = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(player) + off) : nullptr;
    return box && R::IsLive(box) ? box : nullptr;
}

bool CapsuleAt(void* box, FVector& loc, FRotator& rot) {
    FVector at{}, local{};
    if (!box || !R::IsLive(box) || !engine::TryGetActorLocation(box, at) || !engine::TryGetActorRotation(box, rot)) return false;
    static R::InstanceOffset sSitting{L"sitting"}, sLocation{L"location"};
    const int32_t off = sSitting.Of(box);
    void* const comp = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(box) + off) : nullptr;
    const int32_t place = comp && R::IsLive(comp) ? sLocation.Of(comp) : -1;
    if (place < 0) return false;
    std::memcpy(&local, static_cast<const uint8_t*>(comp) + place, sizeof(local));
    loc = root_frame::FromRootFrame(local, at, rot);
    return true;
}

bool BodyAt(void* box, FVector& loc, FRotator& rot) {
    FVector capsule{};
    if (!CapsuleAt(box, capsule, rot)) return false;
    loc = root_frame::FromRootFrame(kBodyFromCapsule, capsule, rot);
    return true;
}

}  // namespace ue_wrap::sit_box
