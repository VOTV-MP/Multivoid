// coop/dev/garbage_gun_drill.cpp -- see coop/dev/garbage_gun_drill.h.
//   Slot 1 takes a garbage gun into its hand; once the host sees it there, slot 1 fires the gun's own left use twice and
//   says how many clumps those uses left of its own (red garbage_gun_own_birth: one each). The host fails at a refused
//   shot (step blind, red garbage_gun_hand_blind) or at a clump of the client's own (step birth), with both reds in one
//   game it names both; it passes when it has made two clumps, two
//   clumps or the piles they became stand more than before, and slot 1 sees exactly two more. A bound says INVALID only.

#include "coop/dev/garbage_gun_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/garbage_gun_sync.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdlib>
#include <string>

namespace coop::dev::garbage_gun_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace N  = coop::net;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace GG = coop::garbage_gun_sync;

bool On() {
    static const bool s = coop::config::ResolveEnum(coop::config_registry::rows::garbage_gun_drill) == "fire";
    return s;
}

constexpr const char* kTag     = "ggun";
constexpr const char* kHead    = "[GGUN-DRILL] ";
constexpr const wchar_t* kGun   = L"prop_garbageGun_C";
constexpr const wchar_t* kClump = L"prop_garbageClump_C";
constexpr const wchar_t* kPile  = L"actorChipPile_C";
constexpr int kShots = 2;
constexpr uint32_t kCountEvery = 10;   // ticks between two counts of the world's trash (a walk of the object array)
constexpr uint64_t kBoundMs = 180000;  // any wait: past it the run says INVALID, never a verdict

enum class Step { Wait, Fire, See, Judge, Done };
Step g_step = Step::Wait;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
int g_fired = 0, g_own = 0, g_trash0 = 0;
bool g_took = false;
GG::Counts g_base{};

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
void End(RV::Outcome o, const std::string& why) {
    UE_LOGI("%s%s", kHead, why.c_str());
    RV::Say(kTag, o, "%s", why.c_str());
    Next(Step::Done);
}

// The live instances of exactly `cls` (a subclass's clump is no gun's).
int CountOf(const wchar_t* cls) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), cls) && !R::NameStartsWith(R::NameOf(o), L"Default__"))
            ++n;
    return n;
}
int CountTrash() { return CountOf(kClump) + CountOf(kPile); }

void* HeldGun() {
    void* const held = coop::hand_item::LocalHandActor();
    return held && R::IsLive(held) && R::NameEquals(R::NameOf(R::ClassOf(held)), kGun) ? held : nullptr;
}

// ---- HOST ----
void HostTick(N::Session& s) {
    if (g_step == Step::Wait) {
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !DC::SeenHas("ggun c1 ready")) return;
        if (!g_stepMs) g_stepMs = ::GetTickCount64();
        if (!coop::hand_item::HeldClassIs(1, kGun)) {
            if (Expired()) End(RV::Outcome::Invalid, "the gun never showed in slot 1's hand here");
            return;
        }
        g_base = GG::GetCounts();
        g_trash0 = CountTrash();
        DC::Say("ggun armed");
        Next(Step::Judge);
        return;
    }
    const GG::Counts c = GG::GetCounts();
    // With the host's blind red on, a refusal waits for slot 1's word on its own clumps, so one game names both faults.
    const bool blindRed = coop::config::ResolveFlag(coop::config_registry::rows::garbage_gun_hand_blind);
    std::string rest;
    const bool fired = DC::SeenRestOf("ggun c1 fired own=", &rest);
    const bool own = fired && rest != "0", refused = c.refused > g_base.refused;
    if ((refused && (fired || !blindRed)) || (own && (refused || !blindRed))) {
        const std::string steps = own ? (refused ? "birth, blind" : "birth") : "blind";
        return End(RV::Outcome::Fail, "steps: " + steps + "; slot 1's own clumps " + (fired ? rest : "unsaid") +
                                          ", the host refused " + std::to_string(c.refused - g_base.refused));
    }
    if (c.made - g_base.made >= kShots && DC::SeenRestOf("ggun c1 sees ", &rest)) {
        const int here = CountTrash() - g_trash0;
        return End(here >= kShots && std::atoi(rest.c_str()) == kShots ? RV::Outcome::Pass : RV::Outcome::Fail,
                   "slot 1 fired twice: the host made " + std::to_string(c.made - g_base.made) + " clumps, more clumps or " +
                       "piles here " + std::to_string(here) + ", on slot 1 " + rest);
    }
    if (Expired()) End(RV::Outcome::Invalid, "the client's word never came");
}

// ---- THE CLIENT IN SLOT 1 ----
void ClientTick() {
    if (g_step == Step::Wait) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (!g_took) {
            g_took = true;
            g_stepMs = ::GetTickCount64();
            void* const cls = ue_wrap::object_index::ClassByName(kGun);
            void* const cdo = cls ? R::DefaultObjectOf(cls) : nullptr;
            const std::wstring row = cdo ? ue_wrap::prop::GetPropNameString(cdo) : std::wstring();
            if (row.empty() || !coop::dev::drill_hand::TakeIntoHandNow(row.c_str(), kGun)) {
                UE_LOGW("%sclient: no garbage gun came into the hand (row '%ls')", kHead, row.c_str());
                Next(Step::Done);
                return;
            }
        }
        if (!HeldGun()) {
            if (Expired()) Next(Step::Done);
            return;
        }
        DC::Say("ggun c1 ready");
        Next(Step::Fire);
        return;
    }
    if (g_step == Step::Fire) {
        if (!DC::SeenHas("ggun armed")) {
            if (Expired()) Next(Step::Done);
            return;
        }
        void* const gun = HeldGun();
        void* const me = coop::players::Registry::Get().Local();
        if (!gun || !me) { Next(Step::Done); return; }
        if (g_fired == 0) g_trash0 = CountTrash();
        const int before = CountOf(kClump);
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gun), L"playerHandUse_LMB"));
        if (!f.valid() || !f.Set<void*>(L"player", me) || !ue_wrap::Call(gun, f)) { Next(Step::Done); return; }
        // A clump of this machine's own is born inside the call.
        g_own += CountOf(kClump) - before;
        if (++g_fired < kShots) return;
        DC::Say("ggun c1 fired own=" + std::to_string(g_own));
        UE_LOGI("%sclient: fired %d times, %d clumps of its own", kHead, g_fired, g_own);
        Next(Step::See);
        return;
    }
    if (g_step == Step::See) {
        if (++g_ticks % kCountEvery) return;
        const int more = CountTrash() - g_trash0;
        if (more >= kShots) {
            DC::Say("ggun c1 sees " + std::to_string(more));
            Next(Step::Done);
        } else if (Expired()) {
            UE_LOGW("%sclient: the host's clumps never showed here (%d more)", kHead, more);
            Next(Step::Done);
        }
    }
}

}  // namespace

void Tick(N::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (s->role() == N::Role::Host) HostTick(*s);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Wait;
    g_stepMs = 0;
    g_ticks = 0;
    g_fired = g_own = 0;
    g_took = false;
}

}  // namespace coop::dev::garbage_gun_drill
