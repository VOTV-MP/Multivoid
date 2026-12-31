// coop/dev/floppy_fill_drill.cpp -- see coop/dev/floppy_fill_drill.h.

#include "coop/dev/floppy_fill_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/element/bind_wait.h"
#include "coop/element/registry.h"
#include "coop/interactables/floppybox_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/floppybox.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::floppy_fill_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace FB = ue_wrap::floppybox;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kVerdict = "floppyfill";
constexpr const char* kHead    = "[FLOPPYFILL-DRILL] ";
constexpr int      kDiscs     = 2;
constexpr uint64_t kTickMs    = 200;
constexpr uint64_t kBoundMs   = 60000;   // a step's bound; past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::floppy_fill_drill) == "run";
    return on;
}

// HOST: Arm, Bound (its box has an eid), Told (the lane has sent its discs), Report, Done.
// CLIENT: Arm, Bound (its copy stands), Read (the host's told line, and no canonical of the box held back), Done.
enum class Step : uint8_t { Arm, Bound, Told, Read, Report, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
void* g_box = nullptr;      // HOST: the box, unbound until its eid stands
uint32_t g_eid = coop::element::kInvalidId;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const std::string& s) { return kHead + s; }

// A box's discs as one word: their count and the digest of their types and contents, equal on two peers for equal discs.
std::string Discs(void* box) {
    FB::BoxArrays a;
    uint64_t dig = 0;
    if (!box || !FB::ReadArrays(box, a) || !FB::ReadDigest(box, dig)) return "none";
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%zu/%016llx", a.types.size(), static_cast<unsigned long long>(dig));
    return buf;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

// A new box beside this player with its discs in it, all in this tick: the lane's sweep never sees it empty.
bool MakeFilledBox() {
    void* const me = coop::players::Registry::Get().Local();
    FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    g_box = ue_wrap::item_spawn::Spawn(L"prop_floppyBox_C", FVector{at.X + 120.f, at.Y, at.Z + 60.f});
    void* const disc = ue_wrap::item_spawn::Spawn(L"prop_floppyDisc_C", FVector{at.X, at.Y + 120.f, at.Z + 60.f});
    int put = 0;
    ue_wrap::ParamFrame f(g_box && disc ? R::FindDispatchFunctionCached(R::ClassOf(g_box), L"addFloppy") : nullptr);
    for (int i = 0; i < kDiscs && f.valid(); ++i)
        put += f.Set<int32_t>(L"type", 0) && f.Set<void*>(L"object", disc) && ue_wrap::Call(g_box, f) ? 1 : 0;
    if (disc) E::DestroyActor(disc);   // the game's caller destroys the disc it put in, too
    FB::BoxArrays a;
    // The class test resolves the box's fields, which the first box of a session has not done yet.
    return put == kDiscs && FB::IsFloppyBoxClass(R::ClassOf(g_box)) && FB::ReadArrays(g_box, a) &&
           a.types.size() == kDiscs;
}

void HostTick(coop::net::Session* s) {
    std::string rest;
    if (DC::SeenRestOf(W("c1 void="), &rest)) return HostEnds(RV::Outcome::Invalid, "slot 1: " + rest);
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready");
            return;
        }
        if (!MakeFilledBox()) return HostEnds(RV::Outcome::Invalid, "the host could not make a box with its discs");
        Next(Step::Bound);
        return;
    case Step::Bound:
        g_eid = coop::element::Registry::Get().EidForActor(g_box);
        if (g_eid == coop::element::kInvalidId) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the host's box never got an eid");
            return;
        }
        UE_LOGI("%shost: box eid=%u holds %s", kHead, g_eid, Discs(g_box).c_str());
        DC::Say(W("host box=" + std::to_string(g_eid)));
        Next(Step::Told);
        return;
    case Step::Told:
        if (!coop::floppybox_sync::Told(g_eid)) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the host's lane never told its box");
            return;
        }
        // The canonical of its first sight, if the lane sends one, is ahead of this line on the same lane.
        DC::Say(W("host told=" + std::to_string(g_eid)));
        Next(Step::Report);
        return;
    case Step::Report: {
        if (!DC::SeenRestOf(W("c1 read="), &rest)) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never read its copy");
            return;
        }
        void* const box = coop::element::LivePropActor(g_eid);
        const std::string mine = Discs(box);
        if (box) E::DestroyActor(box);
        if (mine.rfind(std::to_string(kDiscs) + "/", 0) != 0)
            return HostEnds(RV::Outcome::Invalid, "the host's own box holds " + mine);
        HostEnds(rest == mine ? RV::Outcome::Pass : RV::Outcome::Fail,
                 "the host's box holds " + mine + " (count/contents), slot 1's copy " + rest);
        return;
    }
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    std::string rest;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        DC::Say(W("c1 ready"));
        Next(Step::Bound);
        return;
    case Step::Bound:
        if (!DC::SeenRestOf(W("host box="), &rest)) return;
        g_eid = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
        if (!coop::element::LivePropActor(g_eid)) {
            if (Expired()) {
                DC::Say(W("c1 void=the host's box never came"));
                Next(Step::Done);
            }
            return;
        }
        Next(Step::Read);
        return;
    case Step::Read: {
        // The host's line is behind the canonical; one that came before the box bound here is held until it has.
        void* const box = coop::element::LivePropActor(g_eid);
        if (!DC::SeenRestOf(W("host told="), &rest) || !box ||
            coop::element::bind_wait::Holds(g_eid, static_cast<uint16_t>(coop::net::ReliableKind::FloppyBoxState))) {
            if (Expired()) {
                DC::Say(W("c1 void=the host's box was never told or bound"));
                Next(Step::Done);
            }
            return;
        }
        const std::string mine = Discs(box);
        UE_LOGI("%sclient: its copy eid=%u holds %s", kHead, g_eid, mine.c_str());
        DC::Say(W("c1 read=" + mine));
        Next(Step::Done);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    static uint64_t s_next = 0;
    if (::GetTickCount64() < s_next) return;
    s_next = ::GetTickCount64() + kTickMs;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On() || g_step == Step::Done) return;
    Next(Step::Arm);
    g_stepMs = 0;
    g_box = nullptr;
    g_eid = coop::element::kInvalidId;
}

}  // namespace coop::dev::floppy_fill_drill
