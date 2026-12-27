// coop/dev/poo_drill.cpp -- see coop/dev/poo_drill.h.

#include "coop/dev/poo_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/prop_birth_key_probe.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/effects.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/game_rules.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::poo_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace PR = ue_wrap::prop;
namespace V  = ue_wrap::vitals;
namespace GR = ue_wrap::game_rules;
namespace PK = coop::dev::prop_birth_key_probe;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;

constexpr const char* kHead = "[POO-DRILL] ";
constexpr const wchar_t* kPoo = L"prop_poo_Child_C";
constexpr const wchar_t* kStone = L"kidneystone";   // the toilet's other birth, a props-table row
constexpr uint64_t kBoundMs = 180000;               // INVALID bound of a phase: an event that did not come
constexpr uint8_t kBucketUse = 4;                   // the action a bucket offers a tired player
constexpr float kRested = 50.f;

enum class Arm : uint8_t { Off, Effect, Toilet, Bucket };

Arm TheArm() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::poo_drill);
        return v == "effect" ? Arm::Effect : v == "toilet" ? Arm::Toilet : v == "bucket" ? Arm::Bucket : Arm::Off;
    }();
    return a;
}

const char* Tag() {
    return TheArm() == Arm::Effect ? "poo-effect" : TheArm() == Arm::Toilet ? "poo-toilet" : "poo-bucket";
}

bool g_begun = false;
bool g_ended = false;
bool g_go = false;
bool g_staged = false;
bool g_told = false;
bool g_heard = false;
uint64_t g_phaseAt = 0;
uint64_t g_mark = 0;                 // client 1: the probe's enqueue count before the first act
unsigned g_uses = 0;
std::string g_poo, g_stone;          // client 1: "key|class|name" of each prop its drain sent
ue_wrap::CachedObjRef g_bucket;

uint64_t Now() { return ::GetTickCount64(); }
bool IsHost() { return coop::roster::LocalIsHost(); }
int MySlot() { return static_cast<int>(coop::players::Registry::Get().LocalPeerId()); }

// Ends this peer's drill with a verdict, and tells the others, who end without one.
void Decide(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    g_ended = true;
    PS::Mark("end", text);
    RV::Say(Tag(), o, "%s", text);
}

bool WorldUp(coop::net::Session& s) {
    if (!coop::players::Registry::Get().Local()) return false;
    if (IsHost()) return s.IsSlotWorldReady(1) && s.IsSlotWorldReady(2);
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// True once every peer is in and the host has said go. A client marks itself in until the go is read: a peer whose drill
// began later reads only a mark written after its own start.
bool Arrive(coop::net::Session& s) {
    std::string text;
    if (!g_begun) {
        if (!WorldUp(s)) return false;
        if (!PS::Begin(Tag())) {   // says its own INVALID line
            g_ended = true;
            return false;
        }
        g_begun = true;
        g_phaseAt = Now();
        UE_LOGI("%sarmed on slot %d, arm %s", kHead, MySlot(), Tag());
    }
    if (PS::Peek("end", text) && !text.empty()) {
        g_ended = true;
        UE_LOGI("%sthe run was ended by another peer: %s", kHead, text.c_str());
        return false;
    }
    if (Now() - g_phaseAt > kBoundMs) {
        Decide(RV::Outcome::Invalid, "%s: no event within %llu s on slot %d (%u use(s))",
               g_go ? "the arm's own event" : "the arrival of the other peers",
               static_cast<unsigned long long>(kBoundMs / 1000), MySlot(), g_uses);
        return false;
    }
    if (g_go) return true;
    if (IsHost()) {
        if (!PS::Peek("up_1", text) || !PS::Peek("up_2", text)) return false;
        PS::Mark("go");
    } else {
        PS::Mark(("up_" + std::to_string(MySlot())).c_str(), "up");
        if (!PS::Peek("go", text)) return false;
    }
    g_go = true;
    g_phaseAt = Now();
    UE_LOGI("%sall three peers are in: go", kHead);
    return true;
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (const wchar_t c : w) s.push_back(static_cast<char>(c));
    return s;
}

std::string LineOf(void* prop) {
    return Narrow(PR::GetInteractableKeyString(prop)) + "|" + Narrow(R::ClassNameOf(prop)) + "|" +
           Narrow(PR::GetPropNameString(prop));
}

// ---- client 1 --------------------------------------------------------------------------------

// The drain sent a prop of this client's.
void OnAuthored(void* actor) {
    if (R::ClassNameOf(actor) == kPoo) {
        if (g_poo.empty()) g_poo = LineOf(actor);
    } else if (_wcsicmp(PR::GetPropNameString(actor).c_str(), kStone) == 0 && g_stone.empty()) {
        g_stone = LineOf(actor);
    }
}

// The world rule both uses ask for, on in this process.
bool FunnyRuleOn() {
    void* const save = ue_wrap::economy::SaveSlotPtr();
    return save && GR::WriteSavedRule(save, "funnySetting", "1") == GR::WriteResult::Written &&
           GR::ApplySavedToProcess(ue_wrap::world_singleton::GameInstance(), save) >= 0;
}

bool Use(void* target, uint8_t action) {
    void* const me = coop::players::Registry::Get().Local();
    void* const fn = me && target ? R::FindDispatchFunctionCached(R::ClassOf(target), L"actionOptionIndex") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<void*>(L"player", me) || !f.Set<uint8_t>(L"action", action)) return false;
    ++g_uses;
    return ue_wrap::Call(target, f);
}

void* FirstToilet() {
    for (void* t : R::FindObjectsByClass(L"toilet_C"))
        if (t && R::IsLive(t) && !R::NameStartsWith(R::NameOf(t), L"Default__")) return t;
    return nullptr;
}

// Once: the probe, the drain's observer and what the arm needs. False when the arm cannot run (it said so).
bool Stage() {
    if (!PK::IsEnabled()) {
        Decide(RV::Outcome::Invalid, "prop_birth_key_probe=1 is not set on client 1");
        return false;
    }
    coop::prop_drop_intent::dev::SetAuthoredObserver(&OnAuthored);
    g_mark = PK::EnqueueMark();
    if (TheArm() == Arm::Effect) {
        const bool ran = ue_wrap::effects::Add(L"poo", 1.f, 5.f) && ue_wrap::effects::Remove(L"poo");
        UE_LOGI("%sclient 1: the poo effect added and ended (%d)", kHead, ran ? 1 : 0);
        if (!ran) Decide(RV::Outcome::Invalid, "client 1's poo effect could not be added and ended");
        return ran;
    }
    if (!FunnyRuleOn()) {
        Decide(RV::Outcome::Invalid, "the world rule funnySetting could not be set on client 1");
        return false;
    }
    if (TheArm() == Arm::Toilet) return true;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    at.X += 120.f;
    g_bucket.Set(ue_wrap::item_spawn::Spawn(L"prop_bucket_C", at));
    UE_LOGI("%sclient 1: a bucket beside it (%d)", kHead, g_bucket.Get() ? 1 : 0);
    if (!g_bucket.Get()) Decide(RV::Outcome::Invalid, "the bucket did not spawn on client 1");
    return g_bucket.Get() != nullptr;
}

// One use: the player's own state first, as the game asks for it. The toilet rolls a poo at 5% while the player has no sleep
// left and a stone at 1%, so it is used again, once a frame, until both came.
void Act() {
    if (TheArm() == Arm::Toilet) {
        void* const t = FirstToilet();
        if (!t) {
            Decide(RV::Outcome::Invalid, "client 1's world has no toilet");
            return;
        }
        if (!V::Write(V::Field::Pooped, 0.f) || !V::Write(V::Field::Sleep, g_poo.empty() ? 0.f : kRested) || !Use(t, 0))
            Decide(RV::Outcome::Invalid, "client 1 could not use the toilet");
    } else if (TheArm() == Arm::Bucket && g_uses == 0) {
        if (!V::Write(V::Field::Sleep, 3.f) || !Use(g_bucket.Get(), kBucketUse))
            Decide(RV::Outcome::Invalid, "client 1 could not use the bucket");
    }
}

void Actor() {
    if (g_told) return;
    if (!g_staged) {
        g_staged = true;
        if (!Stage()) g_told = true;
        return;
    }
    const std::string exit = PK::ExitSince(kPoo, g_mark);
    if (exit == "not-a-place-nor-whitelisted-birth") {
        V::Write(V::Field::Sleep, kRested);
        Decide(RV::Outcome::Fail, "client 1's poo was not sent: its drain dropped it as the world's own (%u use(s))", g_uses);
        return;
    }
    if (!exit.empty() && exit.rfind("authored-", 0) != 0) {
        Decide(RV::Outcome::Invalid, "client 1's poo ended '%s', which says nothing of its authorship", exit.c_str());
        return;
    }
    if (g_poo.empty() || (TheArm() == Arm::Toilet && g_stone.empty())) {
        Act();
        return;
    }
    g_told = true;
    V::Write(V::Field::Sleep, kRested);
    UE_LOGI("%sclient 1: %u use(s); its drain sent '%s'%s%s", kHead, g_uses, g_poo.c_str(), g_stone.empty() ? "" : " and ",
            g_stone.c_str());
    if (!g_stone.empty()) PS::Mark("stone", g_stone);
    PS::Mark("poo", g_poo);
}

// ---- the host and client 2 -------------------------------------------------------------------

// Whether this peer holds the prop a line names, by its key, with that class and name.
bool Holds(const std::string& line) {
    const std::string key = line.substr(0, line.find('|'));
    void* const p = coop::prop_key_index::Find(std::wstring(key.begin(), key.end()));
    return p && R::IsLive(p) && LineOf(p) == line;
}

void Listener() {
    std::string poo, stone, text;
    if (!PS::Peek("poo", poo)) return;
    const bool two = PS::Peek("stone", stone);
    if (!g_heard) {
        if (!Holds(poo) || (two && !Holds(stone))) return;
        g_heard = true;
        UE_LOGI("%sslot %d holds '%s'%s%s", kHead, MySlot(), poo.c_str(), two ? " and " : "", stone.c_str());
        if (!IsHost()) PS::Mark("held_2", poo);
    }
    if (IsHost() && PS::Peek("held_2", text))
        Decide(RV::Outcome::Pass, "the host and client 2 hold '%s'%s%s, client 1's own", poo.c_str(), two ? " and " : "",
               stone.c_str());
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (TheArm() == Arm::Off || g_ended || !session || !session->running() || !session->connected()) return;
    if (!Arrive(*session)) return;
    if (!IsHost() && MySlot() == 1) Actor();
    else Listener();
}

}  // namespace coop::dev::poo_drill
