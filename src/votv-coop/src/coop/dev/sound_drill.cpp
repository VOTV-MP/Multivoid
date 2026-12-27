// coop/dev/sound_drill.cpp -- see coop/dev/sound_drill.h.

#include "coop/dev/sound_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/event_trigger.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/sound_catalog.h"
#include "coop/world/sound_relay.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/hit_result.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::sound_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;
namespace PS = harness::autotest::peer_signal;
namespace SC = coop::sound_catalog;
namespace SR = coop::sound_relay;
namespace N  = coop::net;

constexpr const char* kHead = "[SOUND-DRILL] ";
constexpr uint64_t kBoundMs = 120000;   // INVALID bound of a phase: an event that did not come
constexpr uint64_t kTryEveryMs = 500;   // the pace of a swing, or of a look for the knocker
constexpr int kMaxTries = 6;
constexpr float kFarCm = 8000.f;        // the far arm's place, from the sender's body: far past any swing's reach
constexpr int kPeers = 3;

enum class Arm : uint8_t { Off, Hit, Knock, Far, HostWorld, Index, Grime, Tool, Body, Device };

Arm TheArm() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::sound_drill);
        return v == "hit" ? Arm::Hit : v == "knock" ? Arm::Knock : v == "far" ? Arm::Far
             : v == "hostworld" ? Arm::HostWorld : v == "index" ? Arm::Index : v == "grime" ? Arm::Grime : v == "tool" ? Arm::Tool : v == "body" ? Arm::Body : v == "device" ? Arm::Device : Arm::Off;
    }();
    return a;
}

const char* Tag() {
    switch (TheArm()) {
    case Arm::Hit: return "sound-hit";
    case Arm::Knock: return "sound-knock";
    case Arm::Far: return "sound-far";
    case Arm::HostWorld: return "sound-hostworld";
    case Arm::Index: return "sound-index";
    case Arm::Grime: return "sound-grime";
    case Arm::Tool: return "sound-tool";
    case Arm::Body: return "sound-body";
    case Arm::Device: return "sound-device";
    default: return "sound-off";
    }
}

bool g_begun = false;
bool g_ended = false;
bool g_go = false;
const char* g_phase = "the arrival of the other peers";
uint64_t g_phaseAt = 0;
int g_stage = 0;
int g_tries = 0;
uint64_t g_nextTryAt = 0;
bool g_heardSaid = false;

uint64_t Now() { return ::GetTickCount64(); }
int MySlot() { return static_cast<int>(coop::players::Registry::Get().LocalPeerId()); }
bool IsHost() { return coop::roster::LocalIsHost(); }
const char* Who() { return IsHost() ? "the host" : (MySlot() == 1 ? "client 1" : "client 2"); }

void Enter(const char* phase) {
    g_phase = phase;
    g_phaseAt = Now();
}

std::string Named(const char* name, int slot) { return std::string(name) + "_" + std::to_string(slot); }
bool PeekOf(const char* name, int slot, std::string& text) { return PS::Peek(Named(name, slot).c_str(), text); }

// Ends this peer's drill with a verdict, and tells the others, who end without one.
void Decide(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    g_ended = true;
    const char kind = o == RV::Outcome::Pass ? 'P' : o == RV::Outcome::Fail ? 'F' : 'I';
    PS::Mark("end", std::string(1, kind) + " " + text);
    RV::Say(Tag(), o, "%s", text);
}

bool Over() {
    if (g_ended) return true;
    std::string text;
    if (PS::Peek("end", text) && !text.empty()) {
        g_ended = true;
        UE_LOGI("%sthe run was ended by another peer: %s", kHead, text.c_str());
    }
    return g_ended;
}

bool Overdue() {
    if (Now() - g_phaseAt <= kBoundMs) return false;
    Decide(RV::Outcome::Invalid, "%s: no event within %llu s on %s", g_phase, static_cast<unsigned long long>(kBoundMs / 1000),
           Who());
    return true;
}

bool WorldUp(N::Session& s) {
    if (!coop::players::Registry::Get().Local()) return false;
    if (IsHost()) return s.IsSlotWorldReady(1) && s.IsSlotWorldReady(2);
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

bool HostHasBodyOfClient1() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose();
}

// True once every peer is in and the host has said go. The clients mark themselves in on every tick until the host's
// go is read: a peer whose drill began later reads only a mark written after its own start.
bool Arrive(N::Session& s) {
    if (!g_begun) {
        if (!WorldUp(s)) return false;
        if (!PS::Begin(Tag())) {   // says its own INVALID line
            g_ended = true;
            return false;
        }
        g_begun = true;
        Enter("the arrival of the other peers");
        UE_LOGI("%sarmed on %s (slot %d), arm %s", kHead, Who(), MySlot(), Tag());
    }
    if (Over() || Overdue()) return false;
    if (g_go) return true;
    if (IsHost()) {
        std::string text;
        bool all = true;
        for (int slot = 1; slot < kPeers; ++slot)
            if (!PS::Peek(Named("up", slot).c_str(), text)) all = false;
        if (!all || !HostHasBodyOfClient1()) return false;
        PS::Mark("go");
        g_go = true;
    } else {
        PS::Mark(Named("up", MySlot()).c_str(), "up");
        std::string text;
        if (!PS::Peek("go", text)) return false;
        g_go = true;
    }
    Enter("the arm's own event");
    UE_LOGI("%sall three peers are in: go", kHead);
    return g_go;
}

// A listener's half: the first sound a peer played here is said to the host, once.
void SayHeard() {
    if (g_heardSaid) return;
    const SR::Counts c = SR::GetCounts();
    if (c.played == 0) return;
    g_heardSaid = true;
    PS::Mark(Named("heard", MySlot()).c_str(), "index " + std::to_string(c.lastPlayed));
    UE_LOGI("%s%s played index %u from the relay", kHead, Who(), static_cast<unsigned>(c.lastPlayed));
}

// A refusal the arm did not ask for, read at the host: the first one decides.
const char* RefusalOtherThan(SR::Refusal want, SR::Refusal& got) {
    const SR::Counts c = SR::GetCounts();
    for (int i = 0; i < static_cast<int>(SR::Refusal::kCount); ++i) {
        if (c.refused[i] == 0 || i == static_cast<int>(want)) continue;
        got = static_cast<SR::Refusal>(i);
        return SR::RefusalName(got);
    }
    return nullptr;
}

// ---- hit -------------------------------------------------------------------------------------

// Client 1: a crowbar in the hand, a look at the floor, then swings through the player's own attack until one plays a
// catalogued sound here.
void HitActor() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (g_stage == 0) {
        const bool held = coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", L"prop_crowbar_C");
        void* const pc = E::GetController(me);
        ue_wrap::FRotator r = pc ? E::GetControlRotation(pc) : ue_wrap::FRotator{};
        r.Pitch = -70.f;
        if (pc) E::SetControlRotation(pc, r);
        UE_LOGI("%sclient 1: a crowbar in the hand (%d), looking at the floor", kHead, held ? 1 : 0);
        g_stage = 1;
        g_nextTryAt = Now() + kTryEveryMs;
        return;
    }
    if (g_stage != 1 || Now() < g_nextTryAt) return;
    g_nextTryAt = Now() + kTryEveryMs;
    ++g_tries;
    const SR::Counts before = SR::GetCounts();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(me), L"attack"));
    const bool ran = f.valid() && ue_wrap::Call(me, f);
    const bool hit = ran && f.Get<bool>(L"hit");
    const SR::Counts after = SR::GetCounts();
    UE_LOGI("%sclient 1: swing %d (ran=%d, hit=%d)", kHead, g_tries, ran ? 1 : 0, hit ? 1 : 0);
    // The sound plays inside the swing, so what the hook did with it is decided when the swing returns.
    if (after.notReadyHere > before.notReadyHere) {
        Decide(RV::Outcome::Invalid, "client 1's sound table was not built when its hit played: nothing could be sent");
        return;
    }
    if (after.notCatalogued > before.notCatalogued) {
        Decide(RV::Outcome::Fail, "client 1's hit played a sound the table does not hold for a melee hit");
        return;
    }
    if (after.playedHere > before.playedHere) {
        if (after.sent == before.sent) {
            Decide(RV::Outcome::Fail, "client 1's hit played index %u here and sent nothing for it",
                   static_cast<unsigned>(after.lastPlayedHere));
            return;
        }
        PS::Mark("swung", "index " + std::to_string(after.lastPlayedHere));
        g_stage = 2;
        Enter("the other peers playing the hit");
        return;
    }
    if (g_tries >= kMaxTries)
        Decide(RV::Outcome::Invalid, "client 1 swung %d times and the game played no catalogued sound for it", g_tries);
}

void HitHost() {
    const SR::Counts c = SR::GetCounts();
    for (int i = 0; i < static_cast<int>(SR::Refusal::kCount); ++i)
        if (c.refused[i]) {
            const SR::Refusal why = static_cast<SR::Refusal>(i);
            if (why == SR::Refusal::NotReady || why == SR::Refusal::NoBody)
                Decide(RV::Outcome::Invalid, "the host could not judge the hit: '%s'", SR::RefusalName(why));
            else
                Decide(RV::Outcome::Fail, "the host refused an honest melee hit as '%s'", SR::RefusalName(why));
            return;
        }
    std::string heard;
    if (c.played >= 1 && PeekOf("heard", 2, heard))
        Decide(RV::Outcome::Pass, "client 1's melee hit played on the host (index %u) and on client 2 (%s)",
               static_cast<unsigned>(c.lastPlayed), heard.c_str());
}

// What a host's own call did at the relay's hook, judged once the call returns: the sound did not play for the table
// (INVALID or FAIL), played and sent nothing (FAIL), or played and was sent (the arm moves on to wait for the listeners).
// False while the call played no catalogued sound.
bool JudgePlay(const SR::Counts& before, const SR::Counts& after, const char* what, const char* nextPhase) {
    if (after.notReadyHere > before.notReadyHere) {
        Decide(RV::Outcome::Invalid, "the host's sound table was not built when %s played: nothing could be sent", what);
        return true;
    }
    if (after.notCatalogued > before.notCatalogued) {
        Decide(RV::Outcome::Fail, "%s played a sound the table does not hold for its caller", what);
        return true;
    }
    if (after.playedHere <= before.playedHere) return false;
    if (after.sent == before.sent) {
        Decide(RV::Outcome::Fail, "%s played index %u here and sent nothing for it", what,
               static_cast<unsigned>(after.lastPlayedHere));
        return true;
    }
    g_stage = 2;
    Enter(nextPhase);
    return true;
}

// ---- knock -----------------------------------------------------------------------------------

// The host: the vent knocker event, then the knocker's own knock, as its box's overlap runs it.
void KnockHost() {
    if (g_stage == 0) {
        bool ok = false;
        for (const auto& ev : coop::dev::event_trigger::Events())
            if (std::strcmp(ev.name, "ventKnocker") == 0) ok = coop::dev::event_trigger::Trigger(ev);
        UE_LOGI("%sthe host: the ventKnocker event fired (ok=%d)", kHead, ok ? 1 : 0);
        g_stage = 1;
        g_nextTryAt = Now() + kTryEveryMs;
        return;
    }
    if (g_stage == 1) {
        if (Now() < g_nextTryAt) return;
        g_nextTryAt = Now() + kTryEveryMs;
        void* kocker = nullptr;
        for (void* o : R::FindObjectsByClass(L"kocker_C"))
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) kocker = o;
        if (!kocker) return;
        ++g_tries;
        const SR::Counts before = SR::GetCounts();
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(kocker), L"knock"));
        const bool ran = f.valid() && ue_wrap::Call(kocker, f);
        const SR::Counts after = SR::GetCounts();
        UE_LOGI("%sthe host: the knocker's knock %d (ran=%d)", kHead, g_tries, ran ? 1 : 0);
        if (JudgePlay(before, after, "the knock", "both clients playing the knock")) return;
        if (g_tries >= kMaxTries) Decide(RV::Outcome::Invalid, "the knocker's knock ran %d times and played no sound here", g_tries);
        return;
    }
    std::string a, b;
    if (PeekOf("heard", 1, a) && PeekOf("heard", 2, b))
        Decide(RV::Outcome::Pass, "the vent knock played on client 1 (%s) and on client 2 (%s)", a.c_str(), b.c_str());
}

// ---- grime -----------------------------------------------------------------------------------

// The host: a sponge in the hand, then the game's own clean of a grime decal with it, which plays the squelch inside
// grime_C's graph. The decal is the first live one the game can clean.
void GrimeHost() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (g_stage == 0) {
        const bool held = coop::dev::drill_hand::TakeIntoHandNow(L"sponge", L"prop_sponge_C");
        UE_LOGI("%sthe host: a sponge in the hand (%d)", kHead, held ? 1 : 0);
        g_stage = 1;
        g_nextTryAt = Now() + kTryEveryMs;
        return;
    }
    if (g_stage == 1) {
        if (Now() < g_nextTryAt) return;
        g_nextTryAt = Now() + kTryEveryMs;
        E::MainPlayerGrabState gs{};
        void* const sponge = E::ReadMainPlayerGrabState(me, gs) ? gs.holdingActor : nullptr;
        // Every decal class, the game's own decals: the base class alone holds none (the world's are its subclasses).
        void* decal = nullptr;
        ue_wrap::grime::ForEachDecal(
            [](void* ctx, void* o) {
                void*& pick = *static_cast<void**>(ctx);
                bool cleanable = false;
                float process = 0.f;
                if (!pick && ue_wrap::grime::ReadIsCleanable(o, cleanable) && cleanable && ue_wrap::grime::ReadProcess(o, process) &&
                    process > 0.f)
                    pick = o;
            },
            &decal);
        if (!sponge || !decal) {
            if (++g_tries >= kMaxTries) Decide(RV::Outcome::Invalid, "the host has %s", !sponge ? "no sponge in its hand" : "no decal to scrub");
            return;
        }
        ++g_tries;
        const SR::Counts before = SR::GetCounts();
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(decal), L"clean"));
        const bool ran = f.valid() && f.Set<void*>(L"sponge", sponge) && f.Set<float>(L"Sub", 0.01f) && f.Set<bool>(L"noSound", false) &&
                         ue_wrap::Call(decal, f);
        const SR::Counts after = SR::GetCounts();
        UE_LOGI("%sthe host: the sponge's clean %d (ran=%d)", kHead, g_tries, ran ? 1 : 0);
        if (JudgePlay(before, after, "the scrub", "both clients playing the squelch")) return;
        if (g_tries >= kMaxTries) Decide(RV::Outcome::Invalid, "the host's clean ran %d times and played no sound here", g_tries);
        return;
    }
    std::string a, b;
    if (PeekOf("heard", 1, a) && PeekOf("heard", 2, b))
        Decide(RV::Outcome::Pass, "the scrubbed decal's squelch played on client 1 (%s) and on client 2 (%s)", a.c_str(), b.c_str());
}

// ---- tool ------------------------------------------------------------------------------------

constexpr const wchar_t* kSawPath = L"/Game/audio/effects/sawSaw_Cue.sawSaw_Cue";
R::InstanceOffset g_sawPlayer{L"player"}, g_sawTarget{L"sawingprop"};

// Client 1: every held item's sound of the table loads, and the path its object has here leads back to its own entry.
// False once it has decided.
bool ToolPathsHold() {
    int checked = 0, respelt = 0;
    for (uint16_t i = 1; i <= SC::Size(); ++i) {
        const SC::Entry* const e = SC::Find(i);
        if (!e || !(e->callers & SC::kHand)) continue;
        ++checked;
        void* const sound = ue_wrap::asset_load::LoadObjectByPath(e->path.c_str());
        const std::wstring path = ue_wrap::object_path::Of(sound);
        if (path != e->path) ++respelt;
        if (sound && SC::IndexOf(path) == i) continue;
        Decide(RV::Outcome::Fail, "the table's '%ls' %s '%ls'", e->path.c_str(), sound ? "is not found by its object's path" : "did not load",
               path.c_str());
        return false;
    }
    UE_LOGI("%sclient 1: %d held items' sounds load and are found (%d spelt in another case)", kHead, checked, respelt);
    return true;
}

// Client 1: a hacksaw in the hand, a look at the floor, then the saw's own sound for a cut of what the look strikes.
void ToolActor() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (g_stage == 0) {
        if (!ue_wrap::asset_load::Available()) {
            Decide(RV::Outcome::Invalid, "client 1 has no asset loader: the table's sounds cannot be checked");
            return;
        }
        if (!SC::Ready() || !ToolPathsHold()) return;   // the table is tried again on the next tick
        const bool held = coop::dev::drill_hand::TakeIntoHandNow(L"hacksaw", L"prop_hacksaw_C");
        void* const pc = E::GetController(me);
        ue_wrap::FRotator r = pc ? E::GetControlRotation(pc) : ue_wrap::FRotator{};
        r.Pitch = -70.f;
        if (pc) E::SetControlRotation(pc, r);
        UE_LOGI("%sclient 1: a hacksaw in the hand (%d), looking at the floor", kHead, held ? 1 : 0);
        g_stage = 1;
        g_nextTryAt = Now() + kTryEveryMs;
        return;
    }
    if (g_stage != 1 || Now() < g_nextTryAt) return;
    g_nextTryAt = Now() + kTryEveryMs;
    ++g_tries;
    E::MainPlayerGrabState gs{};
    void* const saw = E::ReadMainPlayerGrabState(me, gs) ? gs.holdingActor : nullptr;
    const int32_t playerOff = g_sawPlayer.Of(saw), targetOff = g_sawTarget.Of(saw);
    ue_wrap::hit_result::Hit hit;
    const bool ready = playerOff >= 0 && targetOff >= 0 && ue_wrap::hit_result::ReadField(me, L"hitresult", &hit) &&
                       hit.blocking && hit.actor;
    const SR::Counts before = SR::GetCounts();
    bool ran = false;
    if (ready) {   // the saw sounds only while its player still looks at what it cuts
        void** const target = reinterpret_cast<void**>(static_cast<uint8_t*>(saw) + targetOff);
        *reinterpret_cast<void**>(static_cast<uint8_t*>(saw) + playerOff) = me;
        *target = hit.actor;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(saw), L"sawSound"));
        ran = f.valid() && ue_wrap::Call(saw, f);
        *target = nullptr;
    }
    const SR::Counts after = SR::GetCounts();
    UE_LOGI("%sclient 1: saw %d (in hand=%d, looks at something=%d, ran=%d)", kHead, g_tries, saw ? 1 : 0, ready ? 1 : 0, ran ? 1 : 0);
    if (after.notCatalogued > before.notCatalogued)
        Decide(RV::Outcome::Fail, "client 1's saw played a sound the table does not hold for a held item");
    else if (after.playedHere > before.playedHere && after.sent == before.sent)
        Decide(RV::Outcome::Fail, "client 1's saw played index %u here and sent nothing for it", static_cast<unsigned>(after.lastPlayedHere));
    else if (after.playedHere > before.playedHere) {
        g_stage = 2;
        Enter("the other peers playing the saw");
    } else if (g_tries >= kMaxTries)
        Decide(RV::Outcome::Invalid, "client 1 sawed %d times and the game played no sound for it", g_tries);
}

void ToolHost() {
    const SR::Counts c = SR::GetCounts();
    SR::Refusal why{};
    if (const char* const refused = RefusalOtherThan(SR::Refusal::kCount, why)) {
        const bool blind = why == SR::Refusal::NotReady || why == SR::Refusal::NoBody;
        Decide(blind ? RV::Outcome::Invalid : RV::Outcome::Fail, "the host refused client 1's saw as '%s'", refused);
        return;
    }
    std::string heard;
    if (c.played < 1 || !PeekOf("heard", 2, heard)) return;
    const unsigned saw = SC::IndexOf(kSawPath);
    const bool same = saw && c.lastPlayed == saw && heard == "index " + std::to_string(saw);
    Decide(same ? RV::Outcome::Pass : RV::Outcome::Fail, "client 1's saw is index %u; the host played index %u and client 2 %s", saw,
           static_cast<unsigned>(c.lastPlayed), heard.c_str());
}

// ---- body ------------------------------------------------------------------------------------

constexpr const wchar_t* kDrownPath = L"/Game/audio/effects/player_drowning_Cue.player_drowning_Cue";

// Client 1: every body sound of the table loads, and the path its object has here leads back to its own entry. False once
// it has decided.
bool BodyPathsHold() {
    int checked = 0;
    for (uint16_t i = 1; i <= SC::Size(); ++i) {
        const SC::Entry* const e = SC::Find(i);
        if (!e || !(e->callers & SC::kBody)) continue;
        ++checked;
        void* const sound = ue_wrap::asset_load::LoadObjectByPath(e->path.c_str());
        const std::wstring path = ue_wrap::object_path::Of(sound);
        if (sound && SC::IndexOf(path) == i) continue;
        Decide(RV::Outcome::Fail, "the table's '%ls' %s '%ls'", e->path.c_str(), sound ? "is not found by its object's path" : "did not load",
               path.c_str());
        return false;
    }
    UE_LOGI("%sclient 1: %d body sounds load and are found", kHead, checked);
    return true;
}

// Client 1: no air for one run of the game's own breath timer, which hurts the player and plays the drowning breath.
void BodyActor() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || g_stage != 0) return;
    if (!ue_wrap::asset_load::Available()) {
        Decide(RV::Outcome::Invalid, "client 1 has no asset loader: the table's sounds cannot be checked");
        return;
    }
    if (!SC::Ready() || !BodyPathsHold()) return;   // the table is tried again on the next tick
    namespace V = ue_wrap::vitals;
    float air = 0.f;
    if (!V::Read(V::Field::Air, &air) || !V::Write(V::Field::Air, 0.f)) {
        Decide(RV::Outcome::Invalid, "client 1's air cannot be read and written");
        return;
    }
    const SR::Counts before = SR::GetCounts();
    const bool ran = ue_wrap::component_calls::CallParamlessNamed(me, L"breathTimer");
    const SR::Counts after = SR::GetCounts();
    V::Write(V::Field::Air, air);
    UE_LOGI("%sclient 1: a breath with no air (ran=%d, air was %.1f)", kHead, ran ? 1 : 0, air);
    if (after.notCatalogued > before.notCatalogued)
        Decide(RV::Outcome::Fail, "client 1's drowning played a sound the table does not hold for a body");
    else if (after.playedHere == before.playedHere)
        Decide(RV::Outcome::Invalid, "client 1's breath with no air played no sound of the table (ran=%d)", ran ? 1 : 0);
    else if (after.sent == before.sent)
        Decide(RV::Outcome::Fail, "client 1's drowning played index %u here and sent nothing for it", static_cast<unsigned>(after.lastPlayedHere));
    else {
        g_stage = 1;
        Enter("the other peers playing the drowning");
    }
}

void BodyHost() {
    const SR::Counts c = SR::GetCounts();
    SR::Refusal why{};
    if (const char* const refused = RefusalOtherThan(SR::Refusal::kCount, why)) {
        const bool blind = why == SR::Refusal::NotReady || why == SR::Refusal::NoBody;
        Decide(blind ? RV::Outcome::Invalid : RV::Outcome::Fail, "the host refused client 1's drowning as '%s'", refused);
        return;
    }
    std::string heard;
    if (c.played < 1 || !PeekOf("heard", 2, heard)) return;
    const unsigned drown = SC::IndexOf(kDrownPath);
    const bool same = drown && c.lastPlayed == drown && heard == "index " + std::to_string(drown);
    Decide(same ? RV::Outcome::Pass : RV::Outcome::Fail, "client 1's drowning is index %u; the host played index %u and client 2 %s", drown,
           static_cast<unsigned>(c.lastPlayed), heard.c_str());
}

// ---- device ----------------------------------------------------------------------------------

constexpr const wchar_t* kStruckPath = L"/Game/audio/effects/physics/impact/glass_impact_Cue.glass_impact_Cue";

// Client 1: every device sound of the table loads, and the path its object has here leads back to its own entry. False
// once it has decided.
bool DevicePathsHold() {
    int checked = 0;
    for (uint16_t i = 1; i <= SC::Size(); ++i) {
        const SC::Entry* const e = SC::Find(i);
        if (!e || !(e->callers & SC::kDevice)) continue;
        ++checked;
        void* const sound = ue_wrap::asset_load::LoadObjectByPath(e->path.c_str());
        const std::wstring path = ue_wrap::object_path::Of(sound);
        if (sound && SC::IndexOf(path) == i) continue;
        Decide(RV::Outcome::Fail, "the table's '%ls' %s '%ls'", e->path.c_str(), sound ? "is not found by its object's path" : "did not load",
               path.c_str());
        return false;
    }
    UE_LOGI("%sclient 1: %d device sounds load and are found", kHead, checked);
    return true;
}

// Client 1: a pickaxe in the hand, then one blow on a crystal of its own beside it, by the crystal's own damageByPlayer.
void DeviceActor() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || g_stage > 1) return;
    if (g_stage == 0) {
        if (!ue_wrap::asset_load::Available()) {
            Decide(RV::Outcome::Invalid, "client 1 has no asset loader: the table's sounds cannot be checked");
            return;
        }
        if (!SC::Ready() || !DevicePathsHold()) return;   // the table is tried again on the next tick
        const bool taken = coop::dev::drill_hand::TakeIntoHandNow(L"pickaxe", L"prop_pickaxe_C");
        UE_LOGI("%sclient 1: a pickaxe in the hand (%d)", kHead, taken ? 1 : 0);
        g_stage = 1;
        g_nextTryAt = Now() + kTryEveryMs;
        return;
    }
    if (Now() < g_nextTryAt) return;
    g_nextTryAt = Now() + kTryEveryMs;
    ++g_tries;
    ue_wrap::FVector at{};
    void* const crystal = E::TryGetActorLocation(me, at)
        ? ue_wrap::item_spawn::Spawn(L"prop_radCrystal_C", {at.X + 120.f, at.Y, at.Z}) : nullptr;
    const SR::Counts before = SR::GetCounts();
    bool ran = false;
    if (crystal) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(crystal), L"damageByPlayer"));   // `hit` stays zeroed
        ran = f.valid() && f.Set<void*>(L"player", me) && f.Set<float>(L"damage", 1.f) && ue_wrap::Call(crystal, f);
    }
    const SR::Counts after = SR::GetCounts();
    if (crystal) E::DestroyActor(crystal);
    UE_LOGI("%sclient 1: blow %d (crystal=%d, ran=%d)", kHead, g_tries, crystal ? 1 : 0, ran ? 1 : 0);
    if (after.notCatalogued > before.notCatalogued)
        Decide(RV::Outcome::Fail, "client 1's blow played a sound the table does not hold for a device");
    else if (after.playedHere > before.playedHere && after.sent == before.sent)
        Decide(RV::Outcome::Fail, "client 1's blow played index %u here and sent nothing for it", static_cast<unsigned>(after.lastPlayedHere));
    else if (after.playedHere > before.playedHere) {
        g_stage = 2;
        Enter("the other peers playing the blow");
    } else if (g_tries >= kMaxTries)
        Decide(RV::Outcome::Invalid, "client 1 struck %d times and the game played no sound of the table for it", g_tries);
}

void DeviceHost() {
    const SR::Counts c = SR::GetCounts();
    SR::Refusal why{};
    if (const char* const refused = RefusalOtherThan(SR::Refusal::kCount, why)) {
        const bool blind = why == SR::Refusal::NotReady || why == SR::Refusal::NoBody;
        Decide(blind ? RV::Outcome::Invalid : RV::Outcome::Fail, "the host refused client 1's blow as '%s'", refused);
        return;
    }
    std::string heard;
    if (c.played < 1 || !PeekOf("heard", 2, heard)) return;
    const unsigned struck = SC::IndexOf(kStruckPath);
    const bool same = struck && c.lastPlayed == struck && heard == "index " + std::to_string(struck);
    Decide(same ? RV::Outcome::Pass : RV::Outcome::Fail, "client 1's blow is index %u; the host played index %u and client 2 %s", struck,
           static_cast<unsigned>(c.lastPlayed), heard.c_str());
}

// ---- far, hostworld, index -------------------------------------------------------------------

// Client 1 sends the host the arm's sound once: a raw SoundAt as an honest client would not.
void RawSender(N::Session& s) {
    if (g_stage != 0) return;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at) || !SC::Ready()) return;   // the table is tried again on the next tick
    N::SoundAtPayload p{};
    const Arm arm = TheArm();
    p.sound = arm == Arm::HostWorld ? SC::FirstFor(SC::kBell) : SC::FirstFor(SC::kAttack);
    if (arm == Arm::Index) p.sound = static_cast<uint16_t>(p.sound + SC::Size());
    p.loc[0] = at.X + (arm == Arm::Far ? kFarCm : 0.f);
    p.loc[1] = at.Y;
    p.loc[2] = at.Z;
    p.volume = 1.f;
    p.pitch = 1.f;
    p.catalogue = SC::Digest();
    if (!p.sound) return;
    if (!s.SendReliable(N::ReliableKind::SoundAt, &p, sizeof(p))) {
        Decide(RV::Outcome::Invalid, "the session refused client 1's raw sound");
        return;
    }
    UE_LOGI("%sclient 1: sent index %u at (%.0f,%.0f,%.0f) as the %s arm", kHead, static_cast<unsigned>(p.sound), p.loc[0],
            p.loc[1], p.loc[2], Tag());
    g_stage = 1;
    Enter("the host's refusal");
}

SR::Refusal WantedRefusal() {
    switch (TheArm()) {
    case Arm::HostWorld: return SR::Refusal::Caller;
    case Arm::Index: return SR::Refusal::Index;
    default: return SR::Refusal::Reach;
    }
}

// A raw sound the host should refuse: its refusal for the arm's reason is the verdict, and nothing is sent after it. Any
// play of it, on the host or on a client, is the failure.
void RawHost() {
    const SR::Counts c = SR::GetCounts();
    if (c.played > 0) {
        Decide(RV::Outcome::Fail, "the host played client 1's raw sound (index %u) instead of refusing it",
               static_cast<unsigned>(c.lastPlayed));
        return;
    }
    const SR::Refusal want = WantedRefusal();
    if (c.refused[static_cast<int>(want)] > 0) {
        Decide(RV::Outcome::Pass, "the host refused client 1's raw sound as '%s' and played and sent nothing", SR::RefusalName(want));
        return;
    }
    SR::Refusal got{};
    if (RefusalOtherThan(want, got) == nullptr) return;
    if (got == SR::Refusal::NoBody || got == SR::Refusal::NotReady)
        Decide(RV::Outcome::Invalid, "the host could not judge it: '%s' (wanted '%s')", SR::RefusalName(got), SR::RefusalName(want));
    else
        Decide(RV::Outcome::Fail, "the host refused client 1's raw sound as '%s', not as '%s'", SR::RefusalName(got),
               SR::RefusalName(want));
}

void RawListener() {
    const SR::Counts c = SR::GetCounts();
    if (c.played > 0)
        Decide(RV::Outcome::Fail, "client 2 played client 1's raw sound (index %u) that the host should have refused",
               static_cast<unsigned>(c.lastPlayed));
}

}  // namespace

void Tick(coop::net::Session* session) {
    const Arm arm = TheArm();
    if (arm == Arm::Off || g_ended || !session || !session->running() || !session->connected()) return;
    if (!Arrive(*session)) return;
    const bool host = IsHost();
    const int slot = MySlot();
    switch (arm) {
    case Arm::Hit:
        if (host) HitHost();
        else if (slot == 1) HitActor();
        else SayHeard();
        break;
    case Arm::Knock:
        if (host) KnockHost();
        else SayHeard();
        break;
    case Arm::Tool:
        if (host) ToolHost();
        else if (slot == 1) ToolActor();
        else SayHeard();
        break;
    case Arm::Body:
        if (host) BodyHost();
        else if (slot == 1) BodyActor();
        else SayHeard();
        break;
    case Arm::Device:
        if (host) DeviceHost();
        else if (slot == 1) DeviceActor();
        else SayHeard();
        break;
    case Arm::Grime:
        if (host) GrimeHost();
        else SayHeard();
        break;
    default:
        if (host) RawHost();
        else if (slot == 1) RawSender(*session);
        else RawListener();
        break;
    }
}

}  // namespace coop::dev::sound_drill
