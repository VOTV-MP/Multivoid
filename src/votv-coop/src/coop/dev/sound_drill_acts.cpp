// coop/dev/sound_drill_acts.cpp -- the sound drill's acts: what each peer does in a part, and how it is judged. The part
// protocol and the verdict are coop/dev/sound_drill.cpp's. Every count here is the part's own. Game thread.

#include "coop/dev/drill_hand.h"
#include "coop/dev/event_trigger.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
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
#include "sound_drill_detail.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <iterator>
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
using detail::Arm;
using detail::Clients;
using detail::Decide;
using detail::Enter;
using detail::kHead;
using detail::PartCounts;
using detail::PartMark;

constexpr uint64_t kTryEveryMs = 500;   // the pace of a swing, or of a look for the knocker
constexpr int kMaxTries = 6;
constexpr float kFarCm = 8000.f;        // the far part's place, from the sender's body: far past any swing's reach

// The table's sounds of each caller, as this drill knows them: one gone or added is a FAIL, once that caller's own play
// has been judged.
constexpr int kHandSounds = 39;
constexpr int kBodySounds = 6;
constexpr int kDeviceSounds = 15;

int g_stage = 0;
int g_tries = 0;
uint64_t g_nextTryAt = 0;
bool g_heardSaid = false;

uint64_t Now() { return ::GetTickCount64(); }

// What client `slot` said it played in this part. True also for a client the run does not have.
bool Heard(int slot, std::string& text) {
    if (slot > Clients()) {
        text = "not in this run";
        return true;
    }
    return PS::Peek(PartMark("heard", slot).c_str(), text);
}

// A refusal the part did not ask for, read at the host: the first one decides.
const char* RefusalOtherThan(SR::Refusal want, SR::Refusal& got) {
    const SR::Counts c = PartCounts();
    for (int i = 0; i < static_cast<int>(SR::Refusal::kCount); ++i) {
        if (c.refused[i] == 0 || i == static_cast<int>(want)) continue;
        got = static_cast<SR::Refusal>(i);
        return SR::RefusalName(got);
    }
    return nullptr;
}

// A listener's half: the first sound a peer played here in the part is said to the host, once. One this peer refused
// ends the part.
void SayHeard(int slot) {
    if (g_heardSaid) return;
    SR::Refusal why{};
    if (const char* const refused = RefusalOtherThan(SR::Refusal::kCount, why)) {
        Decide(why == SR::Refusal::NotReady ? RV::Outcome::Invalid : RV::Outcome::Fail, "client %d refused the part's sound as '%s'",
               slot, refused);
        return;
    }
    const SR::Counts c = PartCounts();
    if (c.played == 0) return;
    g_heardSaid = true;
    PS::Mark(PartMark("heard", slot).c_str(), "index " + std::to_string(c.lastPlayed));
    UE_LOGI("%sclient %d played index %u from the relay", kHead, slot, static_cast<unsigned>(c.lastPlayed));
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
        PS::Mark(PartMark("swung").c_str(), "index " + std::to_string(after.lastPlayedHere));
        g_stage = 2;
        Enter("the other peers playing the hit");
        return;
    }
    if (g_tries >= kMaxTries)
        Decide(RV::Outcome::Invalid, "client 1 swung %d times and the game played no catalogued sound for it", g_tries);
}

void HitHost() {
    const SR::Counts c = PartCounts();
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
    if (c.played >= 1 && Heard(2, heard))
        Decide(RV::Outcome::Pass, "client 1's melee hit played on the host (index %u) and on client 2 (%s)",
               static_cast<unsigned>(c.lastPlayed), heard.c_str());
}

// What a host's own call did at the relay's hook, judged once the call returns: the sound did not play for the table
// (INVALID or FAIL), played and sent nothing (FAIL), or played and was sent (the part moves on to wait for the
// listeners). False while the call played no catalogued sound.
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
    if (Heard(1, a) && Heard(2, b))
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
    if (Heard(1, a) && Heard(2, b))
        Decide(RV::Outcome::Pass, "the scrubbed decal's squelch played on client 1 (%s) and on client 2 (%s)", a.c_str(), b.c_str());
}

// ---- the players' sounds: tool, body, device -------------------------------------------------

constexpr const wchar_t* kSawPath = L"/Game/audio/effects/sawSaw_Cue.sawSaw_Cue";
constexpr const wchar_t* kDrownPath = L"/Game/audio/effects/player_drowning_Cue.player_drowning_Cue";
constexpr const wchar_t* kStruckPath = L"/Game/audio/effects/physics/impact/glass_impact_Cue.glass_impact_Cue";

// Client 1: every sound of the table with `bit` loads, and the path its object has here leads back to its own entry.
// False once it has decided.
bool PathsHold(uint8_t bit, const char* what) {
    int checked = 0, respelt = 0;
    for (uint16_t i = 1; i <= SC::Size(); ++i) {
        const SC::Entry* const e = SC::Find(i);
        if (!e || !(e->callers & bit)) continue;
        ++checked;
        void* const sound = ue_wrap::asset_load::LoadObjectByPath(e->path.c_str());
        const std::wstring path = ue_wrap::object_path::Of(sound);
        if (path != e->path) ++respelt;
        if (sound && SC::IndexOf(path) == i) continue;
        Decide(RV::Outcome::Fail, "the table's '%ls' %s '%ls'", e->path.c_str(), sound ? "is not found by its object's path" : "did not load",
               path.c_str());
        return false;
    }
    UE_LOGI("%sclient 1: %d %s sounds load and are found (%d spelt in another case)", kHead, checked, what, respelt);
    return true;
}

// Client 1: the table holds `known` sounds with `bit`. False once it has decided.
bool CountHolds(uint8_t bit, int known, const char* what) {
    int held = 0;
    for (uint16_t i = 1; i <= SC::Size(); ++i) {
        const SC::Entry* const e = SC::Find(i);
        if (e && (e->callers & bit)) ++held;
    }
    if (held == known) return true;
    Decide(RV::Outcome::Fail, "client 1's table holds %d %s sounds, not %d", held, what, known);
    return false;
}

R::InstanceOffset g_sawPlayer{L"player"}, g_sawTarget{L"sawingprop"};

// Client 1: a hacksaw in the hand, a look at the floor, then the saw's own sound for a cut of what the look strikes.
void ToolActor() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (g_stage == 0) {
        if (!ue_wrap::asset_load::Available()) {
            Decide(RV::Outcome::Invalid, "client 1 has no asset loader: the table's sounds cannot be checked");
            return;
        }
        if (!SC::Ready() || !PathsHold(SC::kHand, "held items'")) return;   // the table is tried again on the next tick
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
        if (!CountHolds(SC::kHand, kHandSounds, "held items'")) return;
        g_stage = 2;
        Enter("the other peers playing the saw");
    } else if (g_tries >= kMaxTries)
        Decide(RV::Outcome::Invalid, "client 1 sawed %d times and the game played no sound for it", g_tries);
}

// Client 1: no air for one run of the game's own breath timer, which hurts the player and plays the drowning breath.
void BodyActor() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || g_stage != 0) return;
    if (!ue_wrap::asset_load::Available()) {
        Decide(RV::Outcome::Invalid, "client 1 has no asset loader: the table's sounds cannot be checked");
        return;
    }
    if (!SC::Ready() || !PathsHold(SC::kBody, "body")) return;   // the table is tried again on the next tick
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
    else if (CountHolds(SC::kBody, kBodySounds, "body")) {
        g_stage = 1;
        Enter("the other peers playing the drowning");
    }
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
        if (!SC::Ready() || !PathsHold(SC::kDevice, "device")) return;   // the table is tried again on the next tick
        const bool taken = coop::dev::drill_hand::TakeIntoHandNow(L"pickaxe", L"prop_pickaxe_C");
        UE_LOGI("%sclient 1: a pickaxe in the hand (%d)", kHead, taken ? 1 : 0);
        if (!taken) {   // another item's blow plays another sound
            Decide(RV::Outcome::Invalid, "client 1's hand did not take the pickaxe");
            return;
        }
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
        if (!CountHolds(SC::kDevice, kDeviceSounds, "device")) return;
        g_stage = 2;
        Enter("the other peers playing the blow");
    } else if (g_tries >= kMaxTries)
        Decide(RV::Outcome::Invalid, "client 1 struck %d times and the game played no sound of the table for it", g_tries);
}

// The host: client 1's sound of `path` played here, and on client 2 where the run has one.
void PlayedHost(const wchar_t* path, const char* what) {
    const SR::Counts c = PartCounts();
    SR::Refusal why{};
    if (const char* const refused = RefusalOtherThan(SR::Refusal::kCount, why)) {
        const bool blind = why == SR::Refusal::NotReady || why == SR::Refusal::NoBody;
        Decide(blind ? RV::Outcome::Invalid : RV::Outcome::Fail, "the host refused client 1's %s as '%s'", what, refused);
        return;
    }
    std::string heard;
    if (c.played < 1 || !Heard(2, heard)) return;
    const unsigned index = SC::IndexOf(path);
    const bool same = index && c.lastPlayed == index && (Clients() < 2 || heard == "index " + std::to_string(index));
    Decide(same ? RV::Outcome::Pass : RV::Outcome::Fail, "client 1's %s is index %u; the host played index %u and client 2 %s",
           what, index, static_cast<unsigned>(c.lastPlayed), heard.c_str());
}

// ---- far, hostworld, index, near -------------------------------------------------------------

// The table's small sounds, which take the near falloff, as this drill knows them.
constexpr const wchar_t* kTickPath = L"/Game/audio/effects/tick1.tick1";
constexpr const wchar_t* kNearPaths[] = {
    kTickPath,
    L"/Game/audio/ui/crankFlashlight.crankFlashlight",
    L"/Game/audio/effects/fleshlightReload.fleshlightReload",
    L"/Game/audio/sort/buttonshort12.buttonshort12",
    L"/Game/audio/sort/buttonlong6.buttonlong6",
    L"/Game/audio/sort/buttonlong7.buttonlong7",
    L"/Game/audio/ui/eat_drink_Cue.eat_drink_Cue",
    L"/Game/audio/effects/eat.eat",
    L"/Game/audio/effects/rpgMode.rpgMode",
    L"/Game/audio/sort/mechanicalssmaller1.mechanicalssmaller1",
    L"/Game/audio/sort/mechanicalssmaller2.mechanicalssmaller2",
    L"/Game/audio/sort/mechanicalssmaller4.mechanicalssmaller4",
};

// Client 1 sends the host sound `index` once, `offX` cm along x from its body: a raw SoundAt, which no play of the game
// makes. `phase` is the wait that follows.
void SendRaw(N::Session& s, Arm arm, uint16_t index, float offX, const char* phase) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !index || !E::TryGetActorLocation(me, at)) return;   // tried again on the next tick
    N::SoundAtPayload p{};
    p.sound = index;
    p.loc[0] = at.X + offX;
    p.loc[1] = at.Y;
    p.loc[2] = at.Z;
    p.volume = 1.f;
    p.pitch = 1.f;
    p.catalogue = SC::Digest();
    if (!s.SendReliable(N::ReliableKind::SoundAt, &p, sizeof(p))) {
        Decide(RV::Outcome::Invalid, "the session refused client 1's raw sound");
        return;
    }
    UE_LOGI("%sclient 1: sent index %u at (%.0f,%.0f,%.0f) as the %s part", kHead, static_cast<unsigned>(p.sound), p.loc[0],
            p.loc[1], p.loc[2], detail::PartName(arm));
    g_stage = 1;
    Enter(phase);
}

void RawSender(N::Session& s, Arm arm) {
    if (g_stage != 0 || !SC::Ready()) return;   // the table is tried again on the next tick
    uint16_t index = arm == Arm::HostWorld ? SC::FirstFor(SC::kBell) : SC::FirstFor(SC::kAttack);
    if (arm == Arm::Index) index = static_cast<uint16_t>(index + SC::Size());
    SendRaw(s, arm, index, arm == Arm::Far ? kFarCm : 0.f, "the host's refusal");
}

// Client 1: the table's near sounds are the ones above and no other; then one tick at its own place.
void NearActor(N::Session& s) {
    if (g_stage != 0 || !SC::Ready()) return;   // the table is tried again on the next tick
    for (const wchar_t* path : kNearPaths) {
        const SC::Entry* const e = SC::Find(SC::IndexOf(path));
        if (e && e->nearOnly) continue;
        Decide(RV::Outcome::Fail, "'%ls' is not a near sound of client 1's table", path);
        return;
    }
    size_t held = 0;
    for (uint16_t i = 1; i <= SC::Size(); ++i) {
        const SC::Entry* const e = SC::Find(i);
        if (e && e->nearOnly) ++held;
    }
    if (held != std::size(kNearPaths)) {
        Decide(RV::Outcome::Fail, "client 1's table has %zu near sounds, not %zu", held, std::size(kNearPaths));
        return;
    }
    SendRaw(s, Arm::Near, SC::IndexOf(kTickPath), 0.f, "the host playing the small sound");
}

// The host: client 1's small sound, played with the near falloff. Client 2's play of it is waited for, or it would come
// into the next part and be taken for that part's sound.
void NearHost() {
    const SR::Counts c = PartCounts();
    if (c.playedNear > 0) {
        std::string heard;
        if (!Heard(2, heard)) return;
        Decide(RV::Outcome::Pass, "the host played client 1's small sound (index %u) with the near falloff",
               static_cast<unsigned>(c.lastPlayed));
        return;
    }
    if (c.played > 0 && c.lastPlayed == SC::IndexOf(kTickPath)) {
        Decide(RV::Outcome::Fail, "the host played client 1's tick (index %u) without the near falloff",
               static_cast<unsigned>(c.lastPlayed));
        return;
    }
    SR::Refusal why{};
    if (const char* const refused = RefusalOtherThan(SR::Refusal::kCount, why))
        Decide(why == SR::Refusal::NoBody ? RV::Outcome::Invalid : RV::Outcome::Fail,
               "the host refused client 1's small sound as '%s'", refused);
}

SR::Refusal WantedRefusal(Arm arm) {
    switch (arm) {
    case Arm::HostWorld: return SR::Refusal::Caller;
    case Arm::Index: return SR::Refusal::Index;
    default: return SR::Refusal::Reach;
    }
}

// A raw sound the host should refuse: its refusal for the part's reason passes it, and nothing is sent after it. Any
// play of it, on the host or on a client, is the failure.
void RawHost(Arm arm) {
    const SR::Counts c = PartCounts();
    if (c.played > 0) {
        Decide(RV::Outcome::Fail, "the host played client 1's raw sound (index %u) instead of refusing it",
               static_cast<unsigned>(c.lastPlayed));
        return;
    }
    const SR::Refusal want = WantedRefusal(arm);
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
    const SR::Counts c = PartCounts();
    if (c.played > 0)
        Decide(RV::Outcome::Fail, "client 2 played client 1's raw sound (index %u) that the host should have refused",
               static_cast<unsigned>(c.lastPlayed));
}

void HostAct(Arm arm) {
    switch (arm) {
    case Arm::Hit: HitHost(); break;
    case Arm::Knock: KnockHost(); break;
    case Arm::Grime: GrimeHost(); break;
    case Arm::Tool: PlayedHost(kSawPath, "saw"); break;
    case Arm::Body: PlayedHost(kDrownPath, "drowning"); break;
    case Arm::Device: PlayedHost(kStruckPath, "blow"); break;
    case Arm::Near: NearHost(); break;
    default: RawHost(arm); break;
    }
}

}  // namespace

namespace detail {

void BeginActs() {
    g_stage = 0;
    g_tries = 0;
    g_nextTryAt = 0;
    g_heardSaid = false;
    BeginDevices();
}

void Act(N::Session& session, Arm arm, bool host, int slot) {
    if ((arm == Arm::Repair || arm == Arm::Grill) && (host || slot == 1)) {
        ActDevice(session, arm, host);
        return;
    }
    if (host) {
        HostAct(arm);
        return;
    }
    const bool raw = arm == Arm::Far || arm == Arm::HostWorld || arm == Arm::Index;
    if (slot != 1) {
        if (raw) RawListener();
        else SayHeard(slot);
        return;
    }
    switch (arm) {
    case Arm::Hit: HitActor(); break;
    case Arm::Tool: ToolActor(); break;
    case Arm::Body: BodyActor(); break;
    case Arm::Device: DeviceActor(); break;
    case Arm::Near: NearActor(session); break;
    case Arm::Knock:
    case Arm::Grime: SayHeard(slot); break;   // the host's own sounds: client 1 listens too
    default: RawSender(session, arm); break;
    }
}

}  // namespace detail

}  // namespace coop::dev::sound_drill
