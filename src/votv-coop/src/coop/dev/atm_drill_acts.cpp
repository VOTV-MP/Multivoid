// coop/dev/atm_drill_acts.cpp -- see coop/dev/atm_drill_acts.h.

#include "atm_drill_acts.h"

#include "drive_drill_verbs.h"  // Hold: the player's own pickup (co-located private header)

#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atm.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace coop::dev::atm_drill_acts {
namespace {

namespace A = ue_wrap::atm;
namespace E = ue_wrap::engine;
namespace N = coop::net;
namespace R = ue_wrap::reflection;

struct Nearest {
    ue_wrap::FVector from;
    void* best;
    float d2;
};

// The unit vector from the ATM's bill slot toward the side away from the machine, and the slot's place in `slot`.
void AwayFromAtm(void* atm, ue_wrap::FVector& at, ue_wrap::FVector& slot, float& fx, float& fy) {
    E::TryGetActorLocation(atm, at);
    slot = at;
    const int32_t os = R::FindPropertyOffset(R::ClassOf(atm), L"withdraw_loc");
    void* const comp = os >= 0 ? *reinterpret_cast<void* const*>(static_cast<uint8_t*>(atm) + os) : nullptr;
    if (comp) E::TryGetComponentLocation(comp, slot);
    fx = slot.X - at.X;
    fy = slot.Y - at.Y;
    const float fl = std::sqrt(fx * fx + fy * fy);
    if (fl < 1.f) {
        const ue_wrap::FVector f = E::GetActorForwardVector(atm);
        fx = f.X;
        fy = f.Y;
    } else {
        fx /= fl;
        fy /= fl;
    }
}

}  // namespace

void* NearestAtm(const ue_wrap::FVector& from) {
    void* const cls = ue_wrap::object_index::ClassByName(L"atm_C");
    if (!cls) return nullptr;
    Nearest n{from, nullptr, 1e12f};
    ue_wrap::object_index::ForEachInstanceOfKind(cls, [](void* ctx, void* obj, int32_t) {
        auto* const q = static_cast<Nearest*>(ctx);
        ue_wrap::FVector at{};
        if (!A::IsAtm(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, at)) return;
        if (at.X == 0.f && at.Y == 0.f && at.Z == 0.f) return;   // an ATM with no place in the world (not the level's)
        const float d2 = (at.X - q->from.X) * (at.X - q->from.X) + (at.Y - q->from.Y) * (at.Y - q->from.Y);
        if (d2 < q->d2) {
            q->d2 = d2;
            q->best = obj;
        }
    }, &n);
    return n.best;
}

ue_wrap::FVector StandOf(void* atm) { return SpotBy(atm, 0.f, 0.f, 20.f); }

ue_wrap::FVector SpotBy(void* atm, float out, float side, float up) {
    ue_wrap::FVector at{}, slot{};
    float fx = 0.f, fy = 0.f;
    AwayFromAtm(atm, at, slot, fx, fy);
    const float d = kStandCm + out;
    return ue_wrap::FVector{slot.X + fx * d - fy * side, slot.Y + fy * d + fx * side, at.Z + up};
}

bool BillNames(void* atm, std::vector<std::wstring>& names) {
    void* const screen = A::Screen(atm);
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(screen, bills, N::kAtmMaxBills) || bills.empty()) return false;
    std::vector<std::pair<int32_t, std::wstring>> priced;
    for (size_t i = 0; i < bills.size(); ++i) {
        int32_t cost = 0;
        if (A::BillCost(screen, static_cast<int32_t>(i), cost)) priced.emplace_back(cost, R::ToString(bills[i].name));
    }
    std::sort(priced.begin(), priced.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    names.clear();
    for (const auto& p : priced) names.push_back(p.second);
    return !names.empty();
}

std::wstring HeldName(void* player) {
    const int32_t off = player ? R::FindPropertyOffset(R::ClassOf(player), L"holding_name") : -1;
    if (off < 0) return {};
    R::FName held{};
    std::memcpy(&held, static_cast<const char*>(player) + off, sizeof(held));
    return R::ToString(held);
}

bool HandHolds(void* player, const std::wstring& name) {
    void* const hand = coop::hand_item::LocalHandActor();
    return hand && coop::hand_item::OwnAnnounced(R::ClassNameOf(hand).c_str()) &&
           _wcsicmp(HeldName(player).c_str(), name.c_str()) == 0;
}

bool UseHeld(void* atm, void* player, void** used) {
    void* const hand = coop::hand_item::LocalHandActor();
    const int32_t off = R::FindPropertyOffset(R::ClassOf(player), L"holding_name");
    ue_wrap::FVector at{};
    if (!hand || off < 0 || !E::TryGetActorLocation(atm, at)) return false;
    R::FName held;
    std::memcpy(&held, static_cast<const char*>(player) + off, sizeof(held));
    if (used) *used = hand;
    return ue_wrap::prop_use::CallPlayerUsedOn(atm, player, nullptr, at, nullptr, hand, held);
}

bool TakeByHand(void* player, void* prop) {
    return player && prop &&
           (coop::dev::drive_drill_verbs::Hold(player, prop) || coop::prop_act_request::dev::PendingId() != 0);
}

}  // namespace coop::dev::atm_drill_acts
