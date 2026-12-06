// coop/dev/bury_drill_use_host.cpp -- the HOST half of the bury use arms (see coop/dev/bury_drill_use.h): the hole beside the client's
// mound, and the item the client takes (a paper for the bury arm, a chip pile for pile_fill). The client half is coop/dev/bury_drill_use.cpp.

#include "coop/dev/bury_drill_use.h"

#include "bury_drill_use_detail.h"

#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_snapshot.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/dirthole_item.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::bury_drill_use {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace H  = ue_wrap::dirthole_hole;
namespace D  = ue_wrap::dirthole_item;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

using detail::Dist;
using detail::kItemMark;
using detail::kStandMark;

constexpr float kRingsCm[] = {150.f, 250.f};   // the host's hole stands this far from the mound: outside its 40 cm reveal
constexpr int kBearings = 8;
constexpr float kStandReachCm = 230.f;     // the hole stands within this of the client: under the host's 300 cm reach, its puppet trailing its body
constexpr float kFarMinCm = 1800.f;        // the hostile arm's far hole stands beside a mound at least this far from the client's
constexpr size_t kFarCandidates = 6;       // the mounds one try of the far hole looks beside, nearest first (each is up to 16 line traces)
constexpr float kItemRingsCm[] = {150.f, 250.f};   // the host's item lies this far from the client's stand, on a ring of kBearings: within a short walk
constexpr float kItemFromHoleCm = 300.f;           // and more than this from every living hole, so it overlaps none
constexpr float kItemLiftCm = 40.f;                // the drop above the ground the item is spawned at

// A hole of the game's own spawn beside `mound`: the first of two rings (150 and 250 cm, eight bearings each) where the dig's ground trace
// takes the ground within 200 cm of the mound's height, and, when `player` is given, within the client's reach of it.
void* StageAround(const ue_wrap::FVector& mound, const ue_wrap::FVector* player) {
    for (const float r : kRingsCm)
        for (int i = 0; i < kBearings; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(kBearings);
            const H::GroundRead g = H::GroundAt({mound.X + r * std::cos(a), mound.Y + r * std::sin(a), mound.Z});
            if (g.verdict != H::Ground::Takes || std::fabs(g.point.Z - mound.Z) >= 200.f) continue;
            if (player && Dist(g.point, *player) > kStandReachCm) continue;
            H::Hole h;
            h.at = g.point;
            h.matType = g.matType;
            void* const hole = H::Spawn(h);
            if (!hole) continue;
            UE_LOGI("bury-drill: the host dug a hole of its own at %.0f %.0f %.0f (%.0f cm from the mound at %.0f %.0f %.0f)",
                    static_cast<double>(g.point.X), static_cast<double>(g.point.Y), static_cast<double>(g.point.Z), static_cast<double>(r),
                    static_cast<double>(mound.X), static_cast<double>(mound.Y), static_cast<double>(mound.Z));
            return hole;
        }
    return nullptr;
}

bool g_itemOffered = false, g_itemMarked = false;   // the host spawned the client's item; its element id is marked
uint64_t g_itemSpawnMs = 0;
ue_wrap::CachedObjRef g_offeredItem;

// What the arm's item is: the bury arm takes a paper, an ordinary world prop (class prop_paper_C, name paper) that
// dirthole.cpp's filterItems does not block (it blocks prop_shovel_C, prop_goldenIngot_C and prop_rune_1_C) and that is no erie plush or farm row.
constexpr uint8_t kDirtChipType = 9;   // the chip pile type whose clump fills a hole by its box overlap (dirthole.cpp:590-625)

struct ItemKind {
    const wchar_t* cls;
    const wchar_t* path;
};

ItemKind KindOf(Mode mode) {
    if (mode == Mode::PileFill) return {L"actorChipPile_C", L"/Game/objects/actorChipPile.actorChipPile_C"};
    return {L"prop_paper_C", L"/Game/objects/prop_paper.prop_paper_C"};
}

// Why the rings gave no point, said when none did: each of the points was refused by one test, the first it failed.
struct SpotRefusals {
    int points = 0, ground = 0, level = 0, nearHole = 0;
    size_t holes = 0;
};

// A spot for the client's item on a ring round its stand: ground the dig takes (a spawn there falls to rest), within 200 cm of the stand's
// height, and more than kItemFromHoleCm from every living hole, the staged one and any older one, so the item overlaps none. `ringCm` and
// `holeCm` (the nearest hole's distance) are set for the point taken. False when no point has all three; `why` then says what refused each.
bool ItemSpot(const Stand& st, ue_wrap::FVector& out, float& ringCm, float& holeCm, SpotRefusals& why) {
    std::vector<void*> holes;
    H::LiveHoles(holes);
    why.holes = holes.size();
    for (const float r : kItemRingsCm)
        for (int i = 0; i < kBearings; ++i) {
            ++why.points;
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(kBearings);
            const H::GroundRead g = H::GroundAt({st.player.X + r * std::cos(a), st.player.Y + r * std::sin(a), st.player.Z});
            if (g.verdict != H::Ground::Takes) {
                ++why.ground;
                continue;
            }
            if (std::fabs(g.point.Z - st.player.Z) >= 200.f) {
                ++why.level;
                continue;
            }
            float nearest = 1.0e9f;
            for (void* hole : holes) {
                H::Hole h;
                if (H::Read(hole, h)) nearest = (std::min)(nearest, Dist(h.at, g.point));
            }
            if (nearest <= kItemFromHoleCm) {
                ++why.nearHole;
                continue;
            }
            out = {g.point.X, g.point.Y, g.point.Z + kItemLiftCm};
            ringCm = r;
            holeCm = nearest;
            return true;
        }
    return false;
}

// The item that was spawned is gone before it was named: its slot, its world and its age, so the cause reads from the log.
void SayItemLost(const wchar_t* cls) {
    const bool slotLive = R::IsLiveByIndex(g_offeredItem.Raw(), g_offeredItem.Idx());
    void* const stamped = g_offeredItem.StampedWorld();
    const bool sameWorld = !stamped || stamped == ue_wrap::world_identity::CurrentWorld();
    UE_LOGW("bury-drill: the host's %ls, spawned %llu ms ago, is gone before it was named: its object slot is %s, its world is %s", cls,
            static_cast<unsigned long long>(coop::net::NowMs() - g_itemSpawnMs), slotLive ? "still live (the serial or the world moved)" : "no longer live",
            sameWorld ? "the current one" : "no longer the current one");
}

}  // namespace

HostItem HostOfferItem(Mode mode) {
    if (g_itemMarked) return HostItem::Offered;
    const ItemKind kind = KindOf(mode);
    if (g_itemOffered && !g_offeredItem.Alive()) {
        SayItemLost(kind.cls);
        return HostItem::Lost;
    }
    if (!g_itemOffered) {
        Stand st;
        if (!ReadStand(st)) return HostItem::Wait;
        void* cls = OI::ClassByName(kind.cls);
        if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kind.path);
        if (!cls) {
            UE_LOGW("bury-drill: the host's item class %ls does not resolve by name or by path %ls", kind.cls, kind.path);
            return HostItem::Lost;
        }
        ue_wrap::FVector at{};
        float ringCm = 0.f, holeCm = 0.f;
        SpotRefusals why;
        if (!ItemSpot(st, at, ringCm, holeCm, why)) {
            UE_LOGW("bury-drill: no point of the rings (%.0f and %.0f cm) round the client's stand took the %ls: of %d points, %d refused by the dig's ground "
                    "trace, %d off the stand's height by 200 cm or more, %d within %.0f cm of a living hole (%zu hole(s) stand)",
                    static_cast<double>(kItemRingsCm[0]), static_cast<double>(kItemRingsCm[1]), kind.cls, why.points, why.ground, why.level,
                    why.nearHole, static_cast<double>(kItemFromHoleCm), why.holes);
            return HostItem::NoSpot;
        }
        void* const item = E::SpawnActor(cls, at);
        if (!item) {
            UE_LOGW("bury-drill: SpawnActor of %ls at %.0f %.0f %.0f returned no actor", kind.cls, static_cast<double>(at.X), static_cast<double>(at.Y),
                    static_cast<double>(at.Z));
            return HostItem::Lost;
        }
        if (mode == Mode::PileFill) {
            ue_wrap::prop::SetChipTypeAndRebuild(item, kDirtChipType);   // a spawn runs init with chipType 0: the pile is made a dirt pile
            // A pile born outside the grab and the broom has no identity at its birth and the prop lane sends a client nothing of it until a re-seed:
            // the host enrols it and sends its PropSpawn as the express seam does, so the client holds a copy to walk to.
            coop::prop_element_tracker::MarkPropElement(item, std::wstring(), R::ClassNameOf(item), coop::prop_element_tracker::EnrollSource::kExpressSeam);
            coop::prop_snapshot::ExpressIncrementalSpawn(item);
        }
        g_offeredItem.Set(item);
        g_itemOffered = true;
        g_itemSpawnMs = coop::net::NowMs();
        UE_LOGI("bury-drill: the host spawned a %ls at %.0f %.0f %.0f, %.0f cm from the client's stand and %.0f cm from the nearest hole, for the client to take",
                kind.cls, static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z), static_cast<double>(ringCm),
                static_cast<double>(holeCm));
        return HostItem::Wait;
    }
    void* const ac = g_offeredItem.Get();
    const coop::element::ElementId eid = ac ? coop::element::Registry::Get().EidForActor(ac) : coop::element::kInvalidId;
    if (eid == coop::element::kInvalidId || eid == 0) return HostItem::Wait;   // the prop lane has not minted its element id yet
    PS::Mark(kItemMark, std::to_string(eid));
    g_itemMarked = true;
    UE_LOGI("bury-drill: the host's %ls is prop %u: named to the client", kind.cls, static_cast<uint32_t>(eid));
    return HostItem::Offered;
}

bool ReadStand(Stand& out) {
    std::string text;
    if (!PS::Peek(kStandMark, text)) return false;
    float v[6];
    const char* p = text.c_str();
    for (float& f : v) {
        char* end = nullptr;
        f = std::strtof(p, &end);
        if (end == p) return false;
        p = end;
    }
    while (*p == ' ') ++p;
    if (*p != 0) return false;
    out.mound = ue_wrap::FVector{v[0], v[1], v[2]};
    out.player = ue_wrap::FVector{v[3], v[4], v[5]};
    return true;
}

void* StageNear(const Stand& st) { return StageAround(st.mound, &st.player); }

bool StageFar(const Stand& st) {
    std::vector<void*> held;
    if (!D::ReadHeld(held)) return false;
    struct Cand {
        ue_wrap::FVector at;
        float dist;
    };
    std::vector<Cand> cands;
    for (void* actor : held) {
        D::Mound m;
        if (D::ReadPartial(actor, m) != D::ReadState::Whole || m.grab) continue;
        const float d = Dist(m.at, st.mound);
        if (d >= kFarMinCm) cands.push_back({m.at, d});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
    if (cands.size() > kFarCandidates) cands.resize(kFarCandidates);
    for (const Cand& c : cands)
        if (StageAround(c.at, nullptr)) return true;
    return false;
}

namespace detail {

void ResetHost() {
    g_itemOffered = g_itemMarked = false;
    g_itemSpawnMs = 0;
    g_offeredItem.Reset();
}

}  // namespace detail

}  // namespace coop::dev::bury_drill_use
