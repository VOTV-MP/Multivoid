// coop/dev/dropper_drill.cpp -- see coop/dev/dropper_drill.h.

#include "coop/dev/dropper_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/alien_dropper.h"
#include "ue_wrap/actors/effects.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/field_io.h"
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
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::dropper_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace D  = ue_wrap::alien_dropper;
namespace V  = ue_wrap::vitals;
namespace DC = coop::dev::drill_chat;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowMissiles, "dropper_drill", L"ufoAlienDropper_C", L"tickerMortar", Declared);
UE_FACT_FN(kRowPyramid, "dropper_drill", L"piramidSpawner_C", L"runTrigger", Declared);
UE_FACT_FN(kRowHint, "dropper_drill", L"lib_C", L"addHint", Declared);
constexpr int kTag = 0x44524F00;           // 'DRO' and the watch's index
constexpr const char* kVerdict = "dropper";
constexpr const char* kHead    = "[DROPPER-DRILL] ";
constexpr const wchar_t* kSummoner     = L"npc_zombie_alienSummoner_C";
constexpr const wchar_t* kSummonerPath = L"/Game/objects/npc/npc_zombie_alienSummoner.npc_zombie_alienSummoner_C";
constexpr const wchar_t* kBleeding     = L"bloodloss";
constexpr uint64_t kLookMs    = 500;
constexpr uint64_t kSettleMs  = 90000;     // a copy's settling or healing; past it the run says INVALID
constexpr uint64_t kBoundMs   = 240000;    // any wait; past it the run says INVALID
constexpr float kHurt = 40.f, kHealed = 95.f;
constexpr int kSameCm = 50, kMovedCm = 100;
constexpr int kStillLooks = 6;             // looks at one offset that say the saucer has stopped
constexpr int kHealStep = 6;               // CLIENT: the copy's facts said, its player not yet healed

enum class Arm : uint8_t { Off, Run, Join, Return };
Arm Mode() {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::dropper_drill);
    static const Arm arm = v == "run" ? Arm::Run : v == "join" ? Arm::Join : v == "return" ? Arm::Return : Arm::Off;
    return arm;
}
int Slot() { return Mode() == Arm::Join ? 2 : 1; }   // the client that reports
// return: the guest's process that came back, which the rig marks with this variable.
bool CameBack() {
    static const bool v = !coop::config::ReadEnv("VOTVCOOP_DROPPER_REJOIN").empty();
    return v;
}

int g_step = 0;             // the step within the arm; kDone ends it
constexpr int kDone = 99;
uint64_t g_stepMs = 0, g_lookMs = 0, g_sweepMs = 0;
int g_watched = -1;         // the watches taken, -1 untried
int g_hints = 0;            // hints said here for a dropper
int g_height = 0;           // HOST: its saucer's offset once down. CLIENT: its copy's, as last seen
int g_top = 0;              // the farthest from its hover this machine's saucer was seen
coop::net::Session* g_session = nullptr;
bool g_left = false;        // HOST, return: slot 1 went before the power
bool g_marked = false;      // HOST: the mark went behind what the reporting client is told
int g_hinted = 0;           // HOST: ticks since all its hints were said, to 2
uint32_t g_eid = 0;         // HOST: its dropper's element
int g_stillAt = 0;          // HOST: its saucer's offset at the last look, and the looks it has held it
int g_stillN = 0;

void Next(int s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
bool Due(uint64_t& last) {
    const uint64_t now = ::GetTickCount64();
    if (now - last < kLookMs) return false;
    last = now;
    return true;
}
bool LookDue() { return Due(g_lookMs); }
std::string W(const std::string& s) { return kHead + s; }
std::string Line(const char* s) { return "c" + std::to_string(Slot()) + " " + s; }
bool Heard(const std::string& s) { return DC::SeenHas(W(s)); }
void Tell(const std::string& s) {
    UE_LOGI("%ssays: %s", kHead, s.c_str());
    DC::Say(W(s));
}

sg::Verdict Refuse(const sg::Call&) { return sg::Verdict::Cancel; }
sg::Verdict OnHint(const sg::Call& c) {
    static R::ParamOffset context{L"__WorldContext"};
    const int32_t off = c.locals ? context.Of(c.function) : -1;
    void* o = nullptr;
    if (off >= 0) std::memcpy(&o, c.locals + off, sizeof(o));
    if (D::IsDropper(o)) ++g_hints;
    return sg::Verdict::Run;
}

struct Held { int copies = 0, own = 0; void* one = nullptr; };   // `one`: a copy before this machine's own
Held Look() {
    Held h;
    for (void* d : D::Droppers()) {
        const bool copy = coop::world_actor_sync::IsMirroredActor(d);
        ++(copy ? h.copies : h.own);
        if (copy || !h.one) h.one = d;
    }
    return h;
}
int OffsetOf(void* dropper) { return static_cast<int>(D::SaucerOffset(dropper)); }
// HOST: true once its saucer has held one place for kStillLooks looks; g_height is then that place.
bool Still(const Held& h) {
    if (!h.one) {
        g_stillN = 0;
        return false;
    }
    g_height = OffsetOf(h.one);
    g_stillN = g_height == g_stillAt ? g_stillN + 1 : 0;
    g_stillAt = g_height;
    return g_stillN >= kStillLooks;
}
void Watch() {
    const int at = OffsetOf(Look().one);
    if (at > g_top) g_top = at;
}
void* Me() { return coop::players::Registry::Get().Local(); }

bool Bleeding() {
    std::vector<ue_wrap::effects::Entry> all;
    ue_wrap::effects::List(&all);
    for (const auto& e : all)
        if (e.live && _wcsicmp(e.name.c_str(), kBleeding) == 0) return true;
    return false;
}

bool SpawnSummoner() {
    void* cls = ue_wrap::object_index::ClassByName(kSummoner);
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kSummonerPath);
    ue_wrap::FVector at{};
    if (!cls || !Me() || !E::TryGetActorLocation(Me(), at)) return false;
    at.X += 800.f;
    at.Z += 200.f;
    void* const a = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
    return a && E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{});
}

// HOST: the dropper's zombies are ended as they come, so none reaches its player.
void EndZombies() {
    std::vector<void*> found;
    void* const cls = ue_wrap::object_index::ClassByName(L"npc_zombie_alien_C");
    if (!cls) return;
    ue_wrap::object_index::ForEachInstanceOfKind(
        cls, [](void* ctx, void* o, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(o); }, &found);
    for (void* z : found)
        if (R::IsLive(z) && !R::NameStartsWith(R::NameOf(z), L"Default__")) E::DestroyActor(z);
}

// HOST: the dropper is out of zombies, and its last errand is done where `errands`: its own loop then waits 60 s and leaves.
bool Spend(void* dropper, int zombies, bool errands) {
    static R::BoolOffset prop{L"spawnArir"};
    int32_t off = -1;
    uint8_t mask = 0;
    if (!dropper || !ue_wrap::field_io::WriteIntProperty(dropper, L"aliens", zombies)) return false;
    if (!errands) return true;
    if (!prop.Of(dropper, off, mask)) return false;
    static_cast<uint8_t*>(dropper)[off] |= mask;
    return true;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(kDone);
}
void Invalid(const char* why) { HostEnds(RV::Outcome::Invalid, why); }

// The ints of a line the client said after `head`; false when it did not come whole.
bool Said(const std::string& head, int* v, int n) {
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

// The copy's facts as the client said them, in words.
std::string DownText(const int (&a)[6]) {
    char why[256];
    std::snprintf(why, sizeof(why), "slot %d held %d of the host's dropper and %d of its own, its saucer come from %d to %d where the "
                  "host's is at %d; it was told %d hints, its health %d after %d", Slot(), a[0], a[1], a[5], a[2], g_height, a[3],
                  a[4], static_cast<int>(kHurt));
    return why;
}

// The host's part of the client's words, judged as they come: a copy that is wrong fails the run at once. False while the
// client's health is still to come back, or the verdict is said.
bool DownHolds(int (&a)[6]) {
    if (!Said(Line("down "), a, 6)) {
        Invalid("the client's lines did not come whole");
        return false;
    }
    const bool run = Mode() == Arm::Run;
    if (!(a[0] == 1 && a[1] == 0 && std::abs(a[2] - g_height) <= kSameCm && a[3] == (run ? 3 : 1))) {
        HostEnds(RV::Outcome::Fail, DownText(a));
        return false;
    }
    if (a[4] >= static_cast<int>(kHealed) || Heard(Line("healed"))) return true;
    if (Heard(Line("unhealed"))) Invalid("the client's health never came back");
    return false;
}

// The run arm's last part: the copy gone, having left, and the bleeding taken.
void JudgeEnd() {
    int a[6], b[3] = {0, 0, 0};
    if (!Said(Line("down "), a, 6) || !Said(Line("end "), b, 3)) return Invalid("the client's lines did not come whole");
    const bool left = b[0] == 0 && std::abs(b[1] - a[2]) >= kMovedCm && b[2] == 0;
    char end[128];
    std::snprintf(end, sizeof(end), "; it was last seen at %d, %d stayed, and slot 1 still bled %d", b[1], b[0], b[2]);
    HostEnds(left ? RV::Outcome::Pass : RV::Outcome::Fail, DownText(a) + end);
}

void HostTick(coop::net::Session* s) {
    if (g_step > 1 && Due(g_sweepMs)) EndZombies();
    switch (g_step) {
    case 0:
        if (!Me() || !s->IsSlotWorldReady(1) || (Mode() != Arm::Join && !Heard("c1 ready"))) return;
        if (!SpawnSummoner()) return Invalid("the host's alien summoner could not be made");
        return Next(1);
    case 1:
        if (!LookDue() || !Look().one) return;
        if (!Spend(Look().one, 2, false)) return Invalid("the dropper's zombies could not be counted down");
        return Next(2);
    case 2: {
        void* const d = Look().one;
        if (!d) return Invalid("the host's dropper went before its power");
        if (LookDue()) Watch();
        if (Mode() == Arm::Return && !s->IsSlotWorldReady(1)) g_left = true;
        if (!D::Powered(d)) return;
        if (Mode() == Arm::Join && s->IsSlotWorldReady(2)) return Invalid("slot 2 was in before the power");
        if (Mode() == Arm::Return && (!g_left || s->IsSlotWorldReady(1))) return Invalid("slot 1 was not away at the power");
        g_height = OffsetOf(d);
        UE_LOGI("%shost: its saucer came from %d to %d", kHead, g_top, g_height);
        Tell("host power");
        return Next(3);
    }
    case 3: {
        // The mark the client judges behind: once the host has said all its hints and a further tick has passed, so the
        // lane has sent the power, for a client that joins or returns once its join has closed, and then once the
        // host's saucer has stood at one height. The mark carries that height.
        const int slot = Slot();
        if (g_hints >= 3 && g_hinted < 2) ++g_hinted;
        if (!g_marked && g_hinted >= 2 &&
            (Mode() == Arm::Run || (s->IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) &&
                                    !coop::join_window_baseline::IsLateWindowOpen(slot))) &&
            LookDue() && Still(Look())) {
            g_marked = DM::SendToSlot(*s, slot, DM::Tag::kDropper, static_cast<uint32_t>(g_height));
            UE_LOGI("%shost: its saucer stands at %d -- marked (sent=%d)", kHead, g_height, g_marked ? 1 : 0);
        }
        if (Heard(Line("uncopied"))) return Invalid("the client never held a copy of the saucer");
        if (Heard(Line("unbled"))) return Invalid("the client's bleeding could not be staged");
        int a[6];
        if (!Heard(Line("down ")) || !DownHolds(a)) return;
        if (Mode() != Arm::Run) {
            HostEnds(RV::Outcome::Pass, DownText(a));
            if (void* const d = Look().one) E::DestroyActor(d);
            return;
        }
        g_eid = static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(Look().one));
        if (g_eid == static_cast<uint32_t>(coop::element::kInvalidId)) return Invalid("the host's dropper has no element id");
        if (!Spend(Look().one, 0, true)) return Invalid("the dropper could not be spent");
        return Next(4);
    }
    case 4:
        // Its end has been sent once its element is gone, so the mark goes behind that.
        if (!LookDue() || Look().one || coop::element::Registry::Get().Get(static_cast<coop::element::ElementId>(g_eid))) return;
        Tell("host gone");
        if (!DM::SendToSlot(*s, 1, DM::Tag::kDropper, 2)) return Invalid("the host's mark was not sent");
        return Next(5);
    case 5:
        if (Heard(Line("end "))) JudgeEnd();
        return;
    default: return;
    }
}

int Health() {
    float health = 0.f;
    V::Read(V::Field::Health, &health);
    return static_cast<int>(health);
}

// CLIENT, once the host's marker is behind what it was told: its copy's facts, read once, then whether its health came
// back. Neither the wait for a copy nor for health decides anything: past its bound the host says INVALID.
void DownTick(int after) {
    if (!LookDue()) return;
    Watch();
    if (g_step == 2) {
        const Held h = Look();
        if (h.one) {
            g_height = OffsetOf(h.one);
            UE_LOGI("%sclient: the host's saucer stands at %d, this copy's at %d", kHead,
                    static_cast<int>(DM::TokenAt(DM::Tag::kDropper, 0)), g_height);
            Tell(Line("down ") + std::to_string(h.copies) + " " + std::to_string(h.own) + " " + std::to_string(g_height) + " " +
                 std::to_string(g_hints) + " " + std::to_string(Health()) + " " + std::to_string(g_top));
            return Next(kHealStep);
        }
        if (InStep() > kSettleMs) {
            Tell(Line("uncopied"));
            Next(kDone);
        }
        return;
    }
    if (Health() >= static_cast<int>(kHealed)) {
        Tell(Line("healed"));
        return Next(after);
    }
    if (InStep() > kSettleMs) {
        Tell(Line("unhealed"));
        Next(kDone);
    }
}

// return, the guest that came back: hurt until the power's hint is said here.
void ReturnedTick() {
    if (g_hints == 0) V::Write(V::Field::Health, kHurt);
    switch (g_step) {
    case 0: return Next(1);
    case 1:
        if (LookDue()) Watch();
        if (DM::Count(DM::Tag::kDropper) == 0) return;
        return Next(2);
    case 2:
    case kHealStep: return DownTick(kDone);
    default: return;
    }
}

void ClientTick() {
    const bool run = Mode() == Arm::Run;
    if (Mode() == Arm::Return) {
        if (!Me()) return;
        if (CameBack()) return ReturnedTick();
        // The first life: ready, then gone after the second hint (the rig ends this process on the line).
        if (g_step == 0) {
            Tell("c1 ready");
            return Next(1);
        }
        if (g_hints >= 2) {
            Tell("c1 leaving");
            Next(kDone);
        }
        return;
    }
    switch (g_step) {
    case 0:
        if (!Me()) return;
        if (run) Tell("c1 ready");
        return Next(1);
    case 1:
        if (LookDue()) Watch();
        if (DM::Count(DM::Tag::kDropper) == 0 || !V::Write(V::Field::Health, kHurt)) return;
        if (run && (!ue_wrap::effects::Add(kBleeding, 0.1f, 600.f) || !Bleeding())) {
            Tell(Line("unbled"));
            return Next(kDone);
        }
        UE_LOGI("%sclient: hurt, bleeding %d", kHead, Bleeding() ? 1 : 0);
        return Next(2);
    case 2:
    case kHealStep: return DownTick(run ? 3 : kDone);
    case 3: {
        if (!LookDue()) return;
        const Held h = Look();
        if (h.one) g_height = OffsetOf(h.one);
        if (DM::Count(DM::Tag::kDropper) < 2) return;
        return Next(4);
    }
    case 4: {
        if (!LookDue()) return;   // one look past the marker: what came ahead of it has been taken
        const Held h = Look();
        Tell("c1 end " + std::to_string(h.copies + h.own) + " " + std::to_string(g_height) + " " + std::to_string(Bleeding() ? 1 : 0));
        return Next(kDone);
    }
    default: return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == Arm::Off || !s || !s->running() || g_step == kDone) return;
    const bool host = s->role() == coop::net::Role::Host;
    g_session = s;
    if (g_watched < 0) {
        DM::Enable();
        g_watched = sg::WatchName(kRowHint, kTag, &OnHint, nullptr) ? 1 : 0;
        if (host) g_watched += (sg::WatchName(kRowMissiles, kTag + 1, &Refuse, nullptr) ? 1 : 0) + (sg::WatchName(kRowPyramid, kTag + 2, &Refuse, nullptr) ? 1 : 0);
    }
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    if (host) {
        if (g_watched != 3) return Invalid("the drill's watches were not taken");
        if (InStep() > kBoundMs) return Invalid("a wait ran past its bound");
        if (coop::host_world_settle::Settled()) HostTick(s);
    } else if (s->connected() && coop::players::Registry::Get().LocalPeerId() == Slot() && coop::net_pump::HasAnnouncedWorldReady()) {
        ClientTick();
    }
}

void OnDisconnect() {
    if (g_step == kDone) return;
    // return: the host's run goes on while its guest leaves and comes back.
    if (Mode() == Arm::Return && g_session && g_session->running() && g_session->role() == coop::net::Role::Host) return;
    g_step = 0;
    g_stepMs = 0;
    g_hints = 0;
    g_top = 0;
    g_left = g_marked = false;
    g_hinted = g_stillN = 0;
}

}  // namespace coop::dev::dropper_drill
