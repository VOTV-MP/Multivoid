// coop/creatures/creature_show_looks.cpp -- see creature_show_looks.h.

#include "creature_show_looks.h"

#include "coop/creatures/creature_show_wire.h"
#include "coop/dev/erie_red.h"       // [dev] the Erie drill's red arms
#include "coop/dev/hole_red.h"  // [dev] the hole drill's red
#include "coop/dev/murderfur_red.h"  // [dev] the murder kerfur drill's red arms
#include "coop/dev/show_red.h"       // [dev] the drill's red arms
#include "coop/net/net_clock.h"
#include "creature_look.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <chrono>
#include <cwchar>

namespace coop::creature_show_looks {
namespace {

namespace N = coop::net;
namespace B = coop::npc_mirror_brain;
namespace W = coop::creature_show_wire;

static_assert(N::kCreatureShowLooks <= 8, "Told's mask holds a bit per place");

Cost g_cost;  // game thread

// Adds the time of one send to the count, whichever way it returns.
struct Timed {
    const std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
    ~Timed() {
        g_cost.nanos += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                  std::chrono::steady_clock::now() - began)
                                                  .count());
    }
};

}  // namespace

bool Send(void* creature, uint32_t eid, const B::Family& family, int slot, bool all, Told& told, const Way& way) {
    const Timed timed;
    // The rows go in the table's order and none ahead of one above it: the first that does not go ends the send. A
    // whole set costs one token, so no late row of it starves; a row sent alone costs one.
    bool paid = false;
    for (size_t i = 0; i < family.lookCount; ++i) {
        const B::Look& look = family.looks[i];
        if (coop::dev::show_red::LeavesOutSkin() && look.asset == coop::creature_show_table::AssetKind::SkeletalMesh)
            continue;  // [dev] red noskin
        if (coop::dev::show_red::LeavesOutShow() && look.kind == B::Look::Kind::ActorHidden &&
            std::wcscmp(family.cls, ue_wrap::profile::name::NpcClass_Fossilhound) == 0)
            continue;  // [dev] red nohound
        if (look.kind == B::Look::Kind::PropMesh && coop::dev::erie_red::Is(coop::dev::erie_red::Red::NoPropMesh))
            continue;  // [dev] red nopropmesh
        if (coop::dev::murderfur_red::Is(coop::dev::murderfur_red::Red::Look) &&
            std::wcscmp(family.cls, ue_wrap::profile::name::PropClass_MurderKerfur) == 0)
            continue;  // [dev] red look
        if (look.kind == B::Look::Kind::Aim && coop::dev::murderfur_red::Is(coop::dev::murderfur_red::Red::Aim))
            continue;  // [dev] red aim
        if (look.kind == B::Look::Kind::Player && coop::dev::hole_red::Is("aim")) continue;  // [dev] the hole drill's
        int32_t value = 0;
        ++g_cost.reads;
        if (!coop::creature_look::Read(creature, look, way.lists, value)) continue;
        const uint8_t bit = static_cast<uint8_t>(1u << i);
        if (!all && (told.sent & bit) && coop::creature_look::Same(look.kind, told.values[i], value)) continue;
        if (value < look.min || value > look.max) {
            way.invalid();
            continue;
        }
        const uint16_t tag = way.lists ? way.lists->tag : 0;  // checked for an Asset look, which needs the lists
        const N::CreatureShowPayload p = W::Look(eid, tag, static_cast<uint16_t>(i), value);
        paid = (all && paid) || way.bucket.Take(way.budget, coop::net::NowMs());
        if (!paid || !way.put(p, slot)) {
            if (slot < 0) told.sent &= static_cast<uint8_t>(~bit);  // read again, and sent to all
            return false;
        }
        if (slot < 0) {
            told.values[i] = value;
            told.sent |= bit;
        }
    }
    return true;
}

bool HiddenOnHost(void* creature) {
    void* const cls = creature ? ue_wrap::reflection::ClassOf(creature) : nullptr;
    const B::Family* const family = cls ? B::ParkedFamilyOf(cls) : nullptr;
    for (size_t i = 0; family && i < family->lookCount; ++i) {
        if (family->looks[i].kind != B::Look::Kind::ActorHidden) continue;
        int32_t hidden = 0;
        return coop::creature_look::Read(creature, family->looks[i], nullptr, hidden) && hidden != 0;
    }
    return false;
}

Cost TakeCost() {
    const Cost cost = g_cost;
    g_cost = Cost{};
    return cost;
}

}  // namespace coop::creature_show_looks
