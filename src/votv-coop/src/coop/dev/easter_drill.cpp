// coop/dev/easter_drill.cpp -- see coop/dev/easter_drill.h.

#include "coop/dev/easter_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/ominous_bunny.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::easter_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace B  = ue_wrap::ominous_bunny;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;
using ue_wrap::component_calls::CallParamlessNamed;

UE_FACT_FN(kRowAchievement, "easter_drill", L"lib_C", L"progressAchievement", Declared);
constexpr int kTagAchievement = 0x45535444;   // 'ESTD'
constexpr const char* kVerdict = "easter";
constexpr const char* kHead    = "[EASTER-DRILL] ";
constexpr uint64_t kSettleMs   = 4000;     // an act on one machine to the other's read
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID
constexpr uint64_t kLookMs     = 500;
constexpr float kNearCm        = 250.f;    // the host's bunny, from slot 1
constexpr float kFarCm         = 4000.f;   // the bunny that turns angry, from the host

constexpr uint8_t kJoiner      = 2;        // join: the slot that comes in after the talk

enum class Arm : uint8_t { Off, Run, Join, Rocket };
Arm Mode() {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::easter_drill);
    static const Arm arm = v == "run" ? Arm::Run : v == "join" ? Arm::Join : v == "rocket" ? Arm::Rocket : Arm::Off;
    return arm;
}

int g_step = 0;             // the step within the arm; kDone ends it
constexpr int kDone = 99;
uint64_t g_stepMs = 0;
bool g_watchTried = false, g_watched = false;
int g_eggs = 0;             // the eggs in this world after the talk: HOST its own, CLIENT its copies
bool g_taken = false;       // HOST, run: after slot 1's egg
int g_own = 0;              // CLIENT, run: what its own egg place and bunny laid
uint64_t g_lookMs = 0;
int g_layRead[2] = {};      // HOST, run: slot 1's line of eggs, read
std::wstring g_egg;         // CLIENT, run: the name of the last egg

void Next(int s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
bool Settled() { return InStep() >= kSettleMs; }
bool LookDue() {
    const uint64_t now = ::GetTickCount64();
    if (now - g_lookMs < kLookMs) return false;
    g_lookMs = now;
    return true;
}
std::string W(const std::string& s) { return kHead + s; }
bool Heard(const char* s) { return DC::SeenHas(W(s)); }

void Tell(const std::string& s) {
    UE_LOGI("%ssays: %s", kHead, s.c_str());
    DC::Say(W(s));
}

sg::Verdict OnAchievement(const sg::Call&) {
    UE_LOGI("%sthe game's achievement call was cancelled", kHead);
    return sg::Verdict::Cancel;
}

void* Spawn(const wchar_t* name, const ue_wrap::FVector& at) {
    void* const cls = ue_wrap::object_index::ClassByName(name);
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    return a && E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{}) ? a : nullptr;
}

void* SpawnBeside(void* body, const wchar_t* name, float dx, float dy) {
    ue_wrap::FVector at{};
    return body && E::TryGetActorLocation(body, at) ? Spawn(name, {at.X + dx, at.Y + dy, at.Z}) : nullptr;
}

std::vector<void*> LiveOf(const wchar_t* name) {
    std::vector<void*> out;
    ue_wrap::object_index::DrainAll();
    if (void* const cls = ue_wrap::object_index::ClassByName(name))
        ue_wrap::object_index::ForEachInstanceOfKind(
            cls, [](void* ctx, void* o, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(o); }, &out);
    std::erase_if(out, [](void* o) { return !o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__"); });
    return out;
}
int Eggs() { return static_cast<int>(LiveOf(B::kEggClass).size()); }
std::vector<void*> Angry() { return LiveOf(L"superHolyShitAngryBunny_C"); }

struct Held { int copies = 0, own = 0; void* bunny = nullptr; };   // `bunny`: a copy before this machine's own
Held Look() {
    Held h;
    for (void* b : B::Bunnies()) {
        const bool copy = coop::world_actor_sync::IsMirroredActor(b);
        ++(copy ? h.copies : h.own);
        if (copy || !h.bunny) h.bunny = b;
    }
    return h;
}

void* Me() { return coop::players::Registry::Get().Local(); }
void* Slot1Body() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

// HOST: the bunny asks for one egg only, whose name is returned; empty when its list did not read.
std::wstring LeaveOneEgg(void* bunny) {
    const int32_t off = bunny ? R::FindPropertyOffset(R::ClassOf(bunny), L"requiredEggs") : -1;
    struct Names { R::FName* data; int32_t num, max; };
    if (off < 0) return {};
    Names& names = *reinterpret_cast<Names*>(static_cast<uint8_t*>(bunny) + off);
    if (!names.data || names.num < 1) return {};
    names.num = 1;
    return R::ToString(names.data[0]);
}

// CLIENT: what one of its egg places and its copy of the bunny lay when they are run here with nothing of the host's to be
// taken for: a copy born beside the host's own is merged with it, and would not be counted.
int LayHere(void* bunny) {
    const std::vector<void*> places = LiveOf(L"easterEggSpawn_C");
    const auto count = [] { return Eggs() + static_cast<int>(LiveOf(L"prop_equipment_bunnyears_C").size()); };
    const int before = count();
    const bool ran = !places.empty() && CallParamlessNamed(places[0], L"spawnEgg") && bunny && CallParamlessNamed(bunny, L"throwItems");
    return ran ? count() - before : -1;
}

// CLIENT: the egg in its hand, held to the bunny as the use key does it.
bool GiveHeldEgg(void* bunny) {
    void* const held = coop::hand_carry::LocalHeld();
    return bunny && B::IsEgg(held) &&
           ue_wrap::prop_use::CallPlayerUsedOn(bunny, Me(), nullptr, {}, nullptr, held, ue_wrap::fname_utils::StringToFName(g_egg));
}

// CLIENT: the bunny's goodbye heard out: the hint's own end of its last line.
bool HearOut(void* bunny) {
    void* const hint = bunny ? B::TalkOf(bunny, B::Talk::Collected) : nullptr;
    void* const fn = hint ? R::FindDispatchFunctionCached(R::ClassOf(hint), L"textFinished") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<uint8_t>(L"forceFinish", 1) && ue_wrap::Call(hint, f);
}

bool BrokeThrough() {
    void* const zone = B::Zone();
    int32_t off = -1;
    uint8_t mask = 0;
    static R::BoolOffset prop{L"brokethrough"};
    return zone && prop.Of(zone, off, mask) && (static_cast<const uint8_t*>(zone)[off] & mask) != 0;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(kDone);
}
void Invalid(const char* why) { HostEnds(RV::Outcome::Invalid, why); }
void Judge(bool good, const char* why) { HostEnds(good ? RV::Outcome::Pass : RV::Outcome::Fail, why); }

// The ints of a line slot 1 said after `head`; false when it did not come whole.
bool Said(const char* head, int* v, int n) {
    std::string s;
    if (!DC::SeenRestOf(W(head), &s)) return false;
    const char* p = s.c_str();
    for (int i = 0; i < n; ++i) {
        int used = 0;
        if (std::sscanf(p, "%d%n", &v[i], &used) != 1) return false;
        p += used;
    }
    return true;
}

void HostRun() {
    if (g_step == 6 && Said("c1 gave ", g_layRead, 2) && g_layRead[1] < 0) return Invalid("slot 1 has no egg place or bunny to run");
    char why[460];
    switch (g_step) {
    case 0:
        if (!Slot1Body() || !Heard("c1 ready")) return;
        if (!SpawnBeside(Slot1Body(), L"ominousBunny_C", kNearCm, 0.f)) return Invalid("the host's bunny could not be made");
        return Next(1);
    case 1:
        if (!Settled()) return;
        Tell("host bunny");
        return Next(2);
    case 2:
        if (Heard("c1 talked")) Next(3);
        return;
    case 3: {
        if (!Settled()) return;
        g_eggs = B::SpawnedEggs(Look().bunny) ? Eggs() : 0;
        const std::wstring last = LeaveOneEgg(Look().bunny);
        if (last.empty()) return Invalid("the bunny's list of eggs did not read");
        Tell("host egg " + std::string(last.begin(), last.end()));   // a row's name: ASCII
        return Next(4);
    }
    case 4:
        if (Heard("c1 gave")) Next(5);
        return;
    case 5:
        if (!Settled()) return;
        g_taken = B::CollectedEggs(Look().bunny);
        Tell("host took");
        return Next(6);
    case 6: {
        int a[2], e[2], b[2], c[3];
        if (!Heard("c1 end ")) return;
        if (!Said("c1 talked ", a, 2) || !Said("c1 gave ", e, 2) || !Said("c1 bye ", b, 2) || !Said("c1 end ", c, 3))
            return Invalid("slot 1's lines did not come whole");
        const int places = static_cast<int>(LiveOf(L"easterEggSpawn_C").size());
        if (places < 1) return Invalid("this world has no egg places");
        const int bunnies = static_cast<int>(B::Bunnies().size()), angry = static_cast<int>(Angry().size());
        std::snprintf(why, sizeof(why), "slot 1 held %d of the host's bunny and %d of its own; its talk laid %d eggs on the host and %d "
                      "at slot 1 from %d places, whose own laid %d; the egg in its hand was the host's last %d and its copy's %d, and left the hand %d; "
                      "after its goodbye host %d bunnies %d angry, slot 1 %d and %d with %d angry",
                      a[0], a[1], g_eggs, e[0], places, e[1], g_taken, b[0], b[1], bunnies, angry, c[0], c[1], c[2]);
        return Judge(a[0] == 1 && a[1] == 0 && g_eggs == places && e[0] == places && e[1] == 0 && g_taken && b[0] == 1 && b[1] == 1 &&
                     !bunnies && !angry && !c[0] && !c[1] && !c[2], why);
    }
    default: return;
    }
}

void HostJoin(coop::net::Session* s) {
    char why[260];
    switch (g_step) {
    case 0:
        if (!Me()) return;
        if (!SpawnBeside(Me(), L"ominousBunny_C", kFarCm, 0.f)) return Invalid("the host's bunny could not be made");
        return Next(1);
    case 1:
        if (!Settled()) return;
        if (s->IsSlotWorldReady(kJoiner)) return Invalid("the joiner was in before the host was done");
        if (!CallParamlessNamed(Look().bunny, L"fin") || !B::SpawnedEggs(Look().bunny)) return Invalid("the host's talk did not end");
        return Next(2);
    case 2:
        if (!Heard("c2 holds ")) return;
        if (!SpawnBeside(Me(), L"bunnySpawner_C", 0.f, 0.f)) return Invalid("the eaten egg's spawner could not be made");
        return Next(3);
    case 3: {
        int a[4], b[2];
        if (!Heard("c2 angry ")) return;
        for (void* o : Angry()) E::DestroyActor(o);
        if (!Said("c2 holds ", a, 4) || !Said("c2 angry ", b, 2)) return Invalid("the joiner's lines did not come whole");
        std::snprintf(why, sizeof(why), "the joiner came to %d of the host's bunny and %d of its own, its first talk on %d and its second on "
                      "%d; the eaten egg hid the copy %d and brought %d angry", a[0], a[1], a[2], a[3], b[0], b[1]);
        return Judge(a[0] == 1 && a[1] == 0 && a[2] == 0 && a[3] == 1 && b[0] == 1 && b[1] == 1, why);
    }
    default: return;
    }
}

void HostRocket(coop::net::Session* s) {
    char why[200];
    switch (g_step) {
    case 0:
        if (!s->IsSlotWorldReady(1) || !Heard("c1 ready")) return;
        if (!B::Zone() || !CallParamlessNamed(B::Zone(), L"PlayAnimation")) return Invalid("the zone's animation did not start");
        return Next(1);
    case 1:
        if (LookDue() && !B::Bunnies().empty()) Next(2);
        return;
    case 2:
        if (!Settled()) return;
        Tell("host launched");
        return Next(3);
    case 3: {
        int a[3];
        if (!Heard("c1 saw ")) return;
        if (!Said("c1 saw ", a, 3)) return Invalid("slot 1's line did not come whole");
        std::snprintf(why, sizeof(why), "the host's rocket: slot 1's zone broke through %d, and it holds %d of the host's bunny and %d of its own",
                      a[2], a[0], a[1]);
        return Judge(a[0] == 1 && a[1] == 0 && a[2] == 1, why);
    }
    default: return;
    }
}

void ClientRun() {
    switch (g_step) {
    case 0:
        Tell("c1 ready");
        return Next(1);
    case 1: {
        if (!Heard("host bunny")) return;
        const Held h = Look();
        const bool ran = h.bunny && CallParamlessNamed(h.bunny, L"fin");
        UE_LOGI("%sclient: the bunny's talk ended here (ran=%d)", kHead, ran ? 1 : 0);
        Tell("c1 talked " + std::to_string(h.copies) + " " + std::to_string(h.own));
        return Next(2);
    }
    case 2: {
        std::string name;
        if (!DC::SeenRestOf(W("host egg "), &name)) return;
        while (!name.empty() && (name.back() == ' ' || name.back() == '\r' || name.back() == '\n')) name.pop_back();
        g_eggs = Eggs();
        g_own = LayHere(Look().bunny);
        g_egg.assign(name.begin(), name.end());
        if (!coop::dev::drill_hand::TakeIntoHandNow(g_egg.c_str(), B::kEggClass)) UE_LOGW("%sclient: the egg was not put into the hand", kHead);
        return Next(3);
    }
    case 3: {
        if (!Settled()) return;
        const bool ran = GiveHeldEgg(Look().bunny);
        UE_LOGI("%sclient: the egg %ls held to the bunny (ran=%d)", kHead, g_egg.c_str(), ran ? 1 : 0);
        if (!ran) return;   // no egg came into the hand: the host's bound says INVALID
        Tell("c1 gave " + std::to_string(g_eggs) + " " + std::to_string(g_own));
        return Next(4);
    }
    case 4: {
        if (!Heard("host took")) return;
        void* const bunny = Look().bunny;
        const bool collected = B::CollectedEggs(bunny), empty = !coop::hand_carry::LocalHeld();
        UE_LOGI("%sclient: the goodbye heard out (ran=%d)", kHead, HearOut(bunny) ? 1 : 0);
        Tell("c1 bye " + std::to_string(collected ? 1 : 0) + " " + std::to_string(empty ? 1 : 0));
        return Next(5);
    }
    case 5: {
        if (!Settled()) return;
        const Held h = Look();
        Tell("c1 end " + std::to_string(h.copies) + " " + std::to_string(h.own) + " " + std::to_string(Angry().size()));
        return Next(kDone);
    }
    default: return;
    }
}

void ClientJoin() {
    switch (g_step) {
    case 0:
        return Next(1);   // the wait counts from this machine's ready world
    case 1: {
        if (!Settled()) return;
        const Held h = Look();
        Tell("c2 holds " + std::to_string(h.copies) + " " + std::to_string(h.own) + " " +
             std::to_string(B::TalkActive(h.bunny, B::Talk::Start) ? 1 : 0) + " " +
             std::to_string(B::TalkActive(h.bunny, B::Talk::Repeat) ? 1 : 0));
        return Next(2);
    }
    case 2: {
        if (InStep() < 7500) return;   // the spawner's two Delays of 2 s, and the birth's way here
        Tell("c2 angry " + std::to_string(B::Hidden(Look().bunny) ? 1 : 0) + " " + std::to_string(Angry().size()));
        return Next(kDone);
    }
    default: return;
    }
}

void ClientRocket() {
    if (g_step == 0) {
        Tell("c1 ready");
        return Next(1);
    }
    if (!Heard("host launched") || !Settled()) return;
    const Held h = Look();
    Tell("c1 saw " + std::to_string(h.copies) + " " + std::to_string(h.own) + " " + std::to_string(BrokeThrough() ? 1 : 0));
    Next(kDone);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == Arm::Off || !s || !s->running() || g_step == kDone) return;
    if (!g_watchTried) {
        g_watchTried = true;
        g_watched = sg::WatchName(kRowAchievement, kTagAchievement, &OnAchievement, nullptr);
    }
    if (!g_watched) return;   // no run may give the achievement: the rig's own bound ends it
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    if (s->role() == coop::net::Role::Host) {
        if (InStep() > kBoundMs) return Invalid("a wait ran past its bound");
        if (!coop::host_world_settle::Settled()) return;
        if (Mode() == Arm::Run) HostRun();
        else if (Mode() == Arm::Join) HostJoin(s);
        else HostRocket(s);
    } else if (s->connected() && coop::players::Registry::Get().LocalPeerId() == (Mode() == Arm::Join ? kJoiner : 1) && coop::net_pump::HasAnnouncedWorldReady()) {
        if (g_step == 0 && !Me()) return;
        if (Mode() == Arm::Run) ClientRun();
        else if (Mode() == Arm::Join) ClientJoin();
        else ClientRocket();
    }
}

void OnDisconnect() {
    if (g_step == kDone) return;
    g_step = 0;
    g_stepMs = 0;
    g_taken = false;
    g_eggs = 0;
    g_own = 0;
}

}  // namespace coop::dev::easter_drill
