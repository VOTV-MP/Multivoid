// coop/dev/pc_parts_drill_gone.cpp -- the gone arm's host: it ends the speaker before the client joins and the mouse with
// the client there, then has the big garbage bin take the keyboard and give it back; see coop/dev/pc_parts_drill.h.

#include "pc_parts_drill_detail.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/host_spawn_watcher.h"  // the capture of births, the record of spawns sent
#include "coop/props/named_child.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"  // IsLateWindowOpen

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"  // InstanceOffset
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"     // the root's physics
#include "ue_wrap/engine/engine_component.h"  // TryGetComponentLocation
#include "ue_wrap/engine/engine_pawn.h"       // DestroyActor

#include <windows.h>

namespace coop::dev::pc_parts_drill::detail::gone {
namespace {

namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace RV  = coop::rig_verdict;
namespace HSW = coop::host_spawn_watcher;

// The bin's use: the one action its getActionOptions offers on its box, and the one its actionOptionIndex goes on with.
constexpr uint8_t kUseAction = 4;

constexpr ue_wrap::FVector kBinFromKeyboard{-250.f, 70.f, -40.f};

enum class Phase : uint8_t { Rest, SpeakerEnded, WaitJoiner, WaitBefore, MouseEnded, WaitNow, Swallow, Born, WaitBin };

Phase        g_phase = Phase::Rest;
uint64_t     g_since = 0;
bool         g_ready = false;
uint32_t     g_judged = 0;  // the last Judged word's argument, 0 before one
Rest         g_rest;
std::wstring g_row;         // the keyboard's list row, which the prop out of the bin is to have
ue_wrap::CachedObjRef g_keyboard, g_bin, g_born;

void Enter(Phase p) {
    g_phase = p;
    g_since = ::GetTickCount64();
}

void Overdue(const char* what) {
    if (g_since == 0) g_since = ::GetTickCount64();
    else if (::GetTickCount64() - g_since > BoundMs())
        Finish(RV::Outcome::Invalid, "%s did not come", what);
}

// The host's own end of a part, by the call coop/props/remover_request makes for a granted remover.
void End(int i, Phase next) {
    Part p;
    if (!ReadPart(i, p) || !E::DestroyActor(p.actor))
        return Finish(RV::Outcome::Invalid, "the host's destroy of part %d did not run", i);
    UE_LOGI("pc-parts-drill: the host ends part %d (eid %u, key '%ls')", i, p.eid, p.key.c_str());
    Enter(next);
}

// The client's answer to the judge of `step`: true once it said yes, and a no ends the run here.
bool Agreed(Step step) {
    if ((g_judged >> 1) != static_cast<uint32_t>(step)) {
        Overdue("the guest's judgement");
        return false;
    }
    if (g_judged & 1) return true;
    Finish(RV::Outcome::Fail, "step %s: the guest's judge said no (its line says what it found)", NameOf(step));
    return false;
}

// The live parts' element ids; SendView needs all five, and the speaker is gone.
bool SendLiveEids(coop::net::Session& s) {
    for (int i = 0; i < kParts; ++i) {
        if (i == kSpeaker) continue;
        Part p;
        if (!ReadPart(i, p) || p.eid == coop::element::kInvalidId) return false;
        SendWord(s, static_cast<uint32_t>(Word::Eid0) + i, p.eid);
    }
    return true;
}

// The bin's `Box` component: what takes a prop in, and what a use on the bin has to name.
void* BoxOf(void* bin) {
    static R::InstanceOffset sBox{L"Box"};
    const int32_t off = bin ? sBox.Of(bin) : -1;
    if (off < 0) return nullptr;
    void* const box = *reinterpret_cast<void**>(static_cast<uint8_t*>(bin) + off);
    return box && R::IsLive(box) ? box : nullptr;
}

// The big garbage bin is an item a player owns and the map has none: the host makes one on the free floor beside the desk,
// within the reach of the keyboard's cable, and it falls the last bit.
bool PlaceBin(const ue_wrap::FVector& keyboard) {
    void* const bin = ue_wrap::item_spawn::Spawn(
        L"prop_garbageBin2_C",
        {keyboard.X + kBinFromKeyboard.X, keyboard.Y + kBinFromKeyboard.Y, keyboard.Z + kBinFromKeyboard.Z});
    g_bin.Set(bin);
    return bin != nullptr;
}

// Puts the keyboard into the bin, whose own overlap takes it.
void IntoTheBin() {
    void* const bin = g_bin.Get();
    ue_wrap::FVector at{};
    if (!E::TryGetComponentLocation(BoxOf(bin), at)) return Finish(RV::Outcome::Invalid, "the bin's Box does not read");
    Part p;
    if (!ReadPart(kKeyboard, p)) return Finish(RV::Outcome::Invalid, "the keyboard does not read before the bin");
    // The bin takes only a prop whose body simulates.
    if (!E::IsActorRootSimulatingPhysics(p.actor)) E::SetActorSimulatePhysics(p.actor, true);
    g_keyboard.Set(p.actor);
    if (!E::SetActorLocation(p.actor, at)) return Finish(RV::Outcome::Invalid, "the keyboard was not moved into the bin");
    UE_LOGI("pc-parts-drill: the host puts the keyboard into the bin at (%.1f,%.1f,%.1f), simulating=%d", at.X, at.Y, at.Z,
            E::IsActorRootSimulatingPhysics(p.actor) ? 1 : 0);
    Enter(Phase::Swallow);
}

// The host's own use of the bin, which gives back the last thing it took. The spawn is inside the call, so the capture of
// births around it holds the prop.
void TakeOut() {
    void* const bin = g_bin.Get();
    void* const box = BoxOf(bin);
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetComponentLocation(box, at)) return Finish(RV::Outcome::Invalid, "the bin or its player does not read");
    HSW::dev::ArmSpawnRecord(true);
    HSW::dev::CaptureBirths(true);
    const bool ran = ue_wrap::prop_use::CallActionOptionIndex(bin, me, box, at, kUseAction, box);
    HSW::dev::CaptureBirths(false);
    for (const ue_wrap::CachedObjRef& birth : HSW::dev::CapturedBirths()) {
        void* const a = birth.Get();
        if (a && !E::IsChildActor(a) && ue_wrap::prop::GetPropNameString(a) == g_row) g_born.Set(a);
    }
    if (!ran || !g_born.Get()) {
        HSW::dev::ArmSpawnRecord(false);
        return Finish(RV::Outcome::Invalid, "the bin's use (ran=%d) bore no prop of the keyboard's row '%ls' (%zu births)",
                      ran ? 1 : 0, g_row.c_str(), HSW::dev::CapturedBirths().size());
    }
    Enter(Phase::Born);
}

// The prop out of the bin, once the watcher's drain has named it and its spawn has gone out.
void TickBorn(coop::net::Session& s) {
    void* const actor = g_born.Get();
    if (!actor) return Finish(RV::Outcome::Invalid, "the prop out of the bin died before it was sent");
    const uint32_t eid = static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(actor));
    if (eid == coop::element::kInvalidId || HSW::IsPendingSpawn(actor))
        return Overdue("an element id for the prop out of the bin");
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    if (coop::named_child::IsNamedKey(key))
        return Finish(RV::Outcome::Fail, "step %s: the prop out of the bin keeps the part's key '%ls'", NameOf(Step::GoneBin),
                      key.c_str());
    if (HSW::dev::SpawnRefused(eid))
        return Finish(RV::Outcome::Invalid, "the session refused the spawn of the prop out of the bin");
    if (!HSW::dev::SpawnSent(eid)) return Overdue("the spawn of the prop out of the bin");
    HSW::dev::ArmSpawnRecord(false);
    UE_LOGI("pc-parts-drill: the prop out of the bin has key '%ls' eid %u", key.c_str(), eid);
    SendWord(s, static_cast<uint32_t>(Word::Key0) + kKeyboard, AnyKeyTag(key));
    SendWord(s, static_cast<uint32_t>(Word::Eid0) + kKeyboard, eid);
    SendWord(s, Word::Judge, static_cast<uint32_t>(Step::GoneBin));
    Enter(Phase::WaitBin);
}

}  // namespace

void Tick(coop::net::Session& s) {
    switch (g_phase) {
    case Phase::Rest: {
        if (!g_rest.Tick()) return Overdue("the rest of the five in the host's world");
        SayMeasure("host");  // each part's key and element id, as they were before any was ended
        Part keyboard;
        if (ReadPart(kKeyboard, keyboard)) g_row = ue_wrap::prop::GetPropNameString(keyboard.actor);
        if (g_row.empty()) return Finish(RV::Outcome::Invalid, "the keyboard's list row does not read");
        if (!PlaceBin(keyboard.at)) return Finish(RV::Outcome::Invalid, "the host's bin was not made");
        return End(kSpeaker, Phase::SpeakerEnded);
    }
    case Phase::SpeakerEnded:
        if (!PartEnded(kSpeaker)) return Finish(RV::Outcome::Invalid, "the host's destroy left the speaker there");
        UE_LOGI("pc-parts-drill: host staged");
        return Enter(Phase::WaitJoiner);
    case Phase::WaitJoiner:   // the client's launch and join are the rig's to bound
        if (!g_ready || !s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) ||
            coop::join_window_baseline::IsLateWindowOpen(1))
            return;
        if (!SendLiveEids(s)) return Finish(RV::Outcome::Invalid, "a live part of the host's has no element id");
        SendWord(s, Word::Judge, static_cast<uint32_t>(Step::GoneBefore));
        return Enter(Phase::WaitBefore);
    case Phase::WaitBefore:
        if (!Agreed(Step::GoneBefore)) return;
        return End(kMouse, Phase::MouseEnded);
    case Phase::MouseEnded:
        if (!PartEnded(kMouse)) return Finish(RV::Outcome::Invalid, "the host's destroy left the mouse there");
        // The destroy went out inside the call, on the lane this word takes (coop/net/session_lanes.h).
        SendWord(s, Word::Judge, static_cast<uint32_t>(Step::GoneNow));
        return Enter(Phase::WaitNow);
    case Phase::WaitNow:
        if (!Agreed(Step::GoneNow)) return;
        return IntoTheBin();
    case Phase::Swallow:   // the bin takes a prop one latent step after the overlap
        if (g_keyboard.Alive()) return Overdue("the bin's taking of the keyboard");
        return TakeOut();
    case Phase::Born:
        return TickBorn(s);
    case Phase::WaitBin:
        if (!Agreed(Step::GoneBin)) return;
        return Finish(RV::Outcome::Pass,
                      "a part the host ended is gone for the guest, and the one out of the bin is a prop like any other");
    }
}

void OnWord(Word word, uint32_t arg) {
    if (word == Word::Ready) g_ready = true;
    else if (word == Word::Judged) g_judged = arg;
}

}  // namespace coop::dev::pc_parts_drill::detail::gone
