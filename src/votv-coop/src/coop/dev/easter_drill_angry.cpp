// coop/dev/easter_drill_angry.cpp -- see coop/dev/easter_drill.h. The legs of what hurts a guest: the Thunder Wisp's zap,
// the angry bunny (whom it goes for, and its lasers) and the guest that comes again to it. A hit is judged by the hits
// the guest's machine applied; for the angry bunny's lasers the guest's own hold is let go, so that its health can fall.

#include "drill_creature_stage.h"   // the puppet and the guest's arrival (src-local)
#include "drill_turns.h"            // the turns and the verdict (src-local)
#include "easter_drill_internal.h"  // what the parts share (src-local)

#include "coop/creatures/creature_hit.h"
#include "coop/creatures/served_player.h"
#include "coop/net/session.h"
#include "coop/player/player_damage.h"
#include "coop/player/player_hit.h"
#include "coop/world/easter_laser_show.h"
#include "harness/session_runtime.h"

#include "ue_wrap/actors/ominous_bunny.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

namespace coop::dev::easter_drill::angry {
namespace {

namespace B  = ue_wrap::ominous_bunny;
namespace CH = coop::creature_hit;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace LS = coop::easter_laser_show;
namespace PD = coop::player_damage;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace TU = coop::dev::drill_turns;
namespace V  = ue_wrap::vitals;
namespace sg = ue_wrap::script_gate;
using ue_wrap::component_calls::CallParamlessNamed;
using ue_wrap::FVector;

UE_FACT_FN(kRowAngryTick, "easter_drill", L"superHolyShitAngryBunny_C", L"ReceiveTick", Declared);
constexpr int kTagTick = 0x45445202;  // 'EDR' and the watch's index
constexpr float kZapAboveCm = 200.f;  // the zap over the guest's puppet, with nothing between them

// HOST: the first pick of the angry bunny after the drill moved it. All on the game thread.
void* g_latchActor = nullptr;  // compared, never read
uint32_t g_latchBase = 0;
bool g_latchArmed = false, g_latched = false, g_tickWatched = false;
int g_latchSlot = -1;

uint32_t g_eid = 0;  // HOST: the bunny of the angry one

uint32_t g_hitBase = 0, g_beamBase = 0;  // GUEST
float g_healthBase = 0.f;

// A tick of the moved bunny has read its player: the read was served, or it answered player 0 with no record (-1).
void OnAngryTick(const sg::Call& c) {
    if (!g_latchArmed || c.object != g_latchActor) return;
    const SP::Pick pick = SP::DevLastPick(c.object);
    if (pick.count > 0 && pick.count == g_latchBase) return;
    g_latchSlot = pick.count > g_latchBase ? pick.slot : -1;
    g_latchArmed = false;
    g_latched = true;
}

void* TheAngry() {
    const std::vector<void*> all = B::AngryBunnies();
    return all.empty() ? nullptr : all.front();
}

bool ReadBool(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return false;
    out = (*(static_cast<const uint8_t*>(obj) + off) & mask) != 0;
    return true;
}

// ---- the guest ----

// Its hold let go for one read, with nothing else keeping damage off it, and what it counts from.
std::string LazerBase() {
    std::string out = "ok";
    TU::OnGT([&] {
        bool immortal = true;
        float dead = 1.f, dreaming = 1.f;
        if (!ReadBool(ue_wrap::world_singleton::Gamemode(), L"immortal", immortal) || !V::Read(V::Field::Dead, &dead) ||
            !V::Read(V::Field::Dreaming, &dreaming) || immortal || dead != 0.f || dreaming != 0.f) {
            out = "INVALID the guest is immortal, dead or dreaming, or it did not read";
            return;
        }
        DS::GuardSelf(false);
        g_hitBase = coop::player_hit::AppliedCount();
        g_beamBase = LS::DevShown();
        if (!V::Read(V::Field::Health, &g_healthBase)) out = "INVALID the guest's health did not read";
    });
    return out;
}

// `verdict` read on the game thread, then the health put back and the hold taken again.
template <class Fn>
std::string LazerRead(Fn verdict) {
    std::string out = "ok";
    TU::OnGT([&] {
        out = verdict();
        V::Write(V::Field::Health, g_healthBase);
        if (!DS::GuardSelf(true) && out == "ok") out = "INVALID startInvinc would not hold again";
    });
    return out;
}

// The joiner's or the first guest's copy: waiting for its eggs, hidden, and one angry bunny.
std::string AngrySeen(uint32_t eid) {
    if (!TU::Poll("the host's angry bunny here", kBound, [eid] { return CopyOf(eid) && !B::AngryBunnies().empty(); }))
        return "INVALID the host's angry bunny never came";
    bool looked = false;  // one more look of the poll: a step told before the copy stood is shown by now
    TU::Poll("the host's steps on the copy", kBound, [&] {
        const bool again = looked;
        looked = true;
        return again;
    });
    std::string out = "ok";
    TU::OnGT([&] {
        void* const bunny = CopyOf(eid);
        const size_t angry = B::AngryBunnies().size();
        if (!bunny) out = "FAIL the host's bunny went here";
        else if (!B::SpawnedEggs(bunny) || B::CollectedEggs(bunny) || B::TalkActive(bunny, B::Talk::Start))
            out = "FAIL this bunny does not stand as one waiting for its eggs";
        else if (!B::Hidden(bunny)) out = "FAIL this bunny was not hidden";
        else if (angry != 1) out = TU::Text("FAIL %zu angry bunnies here", angry);
    });
    return out;
}

// ---- the host ----

bool SpawnZap() {
    bool made = false;
    TU::OnGT([&] {
        void* cls = ue_wrap::object_index::ClassByName(L"hoelUfoAttack_C");
        if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/misc/hoelUfoAttack.hoelUfoAttack_C");
        void* const puppet = DS::Puppet();
        const int32_t off = cls ? R::FindPropertyOffset(cls, L"target") : -1;
        FVector at{};
        if (off < 0 || !puppet || !E::TryGetActorLocation(puppet, at)) return;
        at.Z += kZapAboveCm;
        void* const zap = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
        if (!zap) return;
        *reinterpret_cast<void**>(static_cast<uint8_t*>(zap) + off) = puppet;
        made = E::FinishDeferredSpawn(zap, at, ue_wrap::FRotator{});
    });
    if (!made) TU::Invalid("no zap could be spawned over the guest");
    return made;
}

// HOST: a hit delivered to the guest past the count `before`.
bool AwaitDelivered(uint32_t before, const char* what) {
    if (TU::Poll("a hit delivered to the guest", kBound, [before] { return PD::DeliveredCount() > before; })) return true;
    TU::Invalid("%s", what);
    return false;
}

bool ZapOnce(const char* judged) {
    if (!Tell("z-base")) return false;
    uint32_t before = 0;
    TU::OnGT([&] { before = PD::DeliveredCount(); });
    return SpawnZap() && AwaitDelivered(before, "the zap delivered no hit") && Tell(judged) && Tell("heal");
}

bool Zap() {
    TU::StepIs("zap");
    bool angry = false;
    TU::OnGT([&] { angry = TheAngry() != nullptr; });
    if (angry) return TU::Invalid("an angry bunny stands before the zap's leg"), false;
    TU::OnGT([] { CH::DevNameAll(true); });
    if (!ZapOnce("z-unhit")) return false;
    TU::OnGT([] { CH::DevNameAll(false); });
    if (!ZapOnce("z-hit")) return false;
    TU::StepPassed();
    return true;
}

// HOST: the angry bunny moved beside one player, and whom its next tick reads.
bool Pick(bool byGuest) {
    bool armed = false;
    TU::OnGT([&] {
        void* const angry = TheAngry();
        if (!angry || !g_tickWatched) return;
        g_latchActor = angry;
        g_latchBase = SP::DevLastPick(angry).count;
        g_latched = false;
        g_latchArmed = armed = PlaceNear(angry, byGuest);
    });
    if (!armed) return TU::Invalid("the angry bunny could not be moved or watched"), false;
    if (!TU::Poll("the angry bunny's next tick", kBound, [] { return g_latched; }))
        return TU::Invalid("the angry bunny never ticked after the move"), false;
    const int want = byGuest ? kGuest : 0;
    int slot = -1;
    TU::OnGT([&] { slot = g_latchSlot; });
    if (slot != want)
        return TU::Fail("placed beside slot %d, the angry bunny's next tick read slot %d (-1 is no serving)", want, slot),
               false;
    return true;
}

bool Angry() {
    TU::StepIs("angry");
    if (!NewBunny(g_eid)) return false;
    bool ran = false;
    TU::OnGT([&] { ran = CallParamlessNamed(Bunny(), L"fin") && B::SpawnedEggs(Bunny()); });
    if (!ran) return TU::Invalid("the host's third bunny laid nothing"), false;
    TU::OnGT([&] {
        void* cls = ue_wrap::object_index::ClassByName(L"bunnySpawner_C");
        if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/bunnySpawner.bunnySpawner_C");
        FVector at{};
        ran = cls && Bunny() && E::TryGetActorLocation(Bunny(), at) && E::SpawnActor(cls, at) != nullptr;
    });
    if (!ran) return TU::Invalid("no eaten egg's spawner could be made"), false;
    if (!TU::Poll("the angry bunny", kBound,
                  [] { return !B::AngryBunnies().empty() && Bunny() && B::Hidden(Bunny()); }))
        return TU::Invalid("the spawner brought no angry bunny"), false;
    size_t angry = 0;
    TU::OnGT([&] { angry = B::AngryBunnies().size(); });
    if (angry != 1) return TU::Fail("%zu angry bunnies on the host", angry), false;
    if (!Tell("angry-saw " + std::to_string(g_eid)) || !Pick(true) || !Pick(false)) return false;
    TU::StepPassed();
    return true;
}

// HOST: a laser of the angry bunny drawn, or a hit of one delivered, after the guest took its base.
bool HostShot() {
    uint32_t before = 0;
    TU::OnGT([&] {
        PlaceNear(TheAngry(), true);
        before = LS::DevFired();
    });
    if (TU::Poll("a laser of the angry bunny's", kBound, [&] { return LS::DevFired() > before; })) return true;
    TU::Invalid("the angry bunny fired no laser");
    return false;
}

bool HostHit() {
    uint32_t before = 0;
    TU::OnGT([&] {
        PlaceNear(TheAngry(), true);
        before = PD::DeliveredCount();
    });
    return AwaitDelivered(before, "no laser struck the guest's puppet");
}

bool Laser() {
    TU::StepIs("laser");
    TU::OnGT([] { LS::DevHold(true); });
    if (!Tell("lz-base") || !HostShot() || !Tell("lz-nobeam")) return false;
    TU::OnGT([] { LS::DevHold(false); });
    if (!Tell("lz-base") || !HostShot() || !Tell("lz-beam")) return false;
    TU::OnGT([] { CH::DevNameAll(true); });
    if (!Tell("lz-base") || !HostHit() || !Tell("lz-unhit")) return false;
    TU::OnGT([] { CH::DevNameAll(false); });
    if (!Tell("lz-base") || !HostHit() || !Tell("lz-hit")) return false;
    TU::StepPassed();
    return true;
}

bool Join() {
    TU::StepIs("join");
    std::string answer;
    if (TU::Ask("rejoin", kBound, answer) != TU::Answer::Ok) return false;
    if (!TU::Poll("the guest to leave", 600,
                  [] { return !harness::session_runtime::Session().IsSlotWorldReady(kGuest); }))
        return TU::Invalid("the guest never left"), false;
    if (!DS::GuestAlive() || !Tell("guard") || !Tell("angry-saw " + std::to_string(g_eid)) || !Pick(true)) return false;
    TU::StepPassed();
    return true;
}

}  // namespace

void Register() { g_tickWatched = sg::WatchName(kRowAngryTick, kTagTick, nullptr, &OnAngryTick); }

std::string Command(const std::string& verb, std::istringstream& in) {
    if (verb == "heal") {
        TU::OnGT([] { TU::Heal(); });
        return "ok";
    }
    if (verb == "z-base") {
        TU::OnGT([] { g_hitBase = coop::player_hit::AppliedCount(); });
        return "ok";
    }
    if (verb == "z-unhit" || verb == "z-hit") {
        uint32_t got = 0;
        TU::OnGT([&] { got = coop::player_hit::AppliedCount() - g_hitBase; });
        if (verb == "z-unhit") return got ? "FAIL the zap's hit was applied with its hitter named" : "ok";
        return got ? "ok" : "FAIL the zap's delivered hit was not applied";
    }
    if (verb == "angry-saw") {
        uint32_t eid = 0;
        in >> eid;
        return AngrySeen(eid);
    }
    if (verb == "lz-base") return LazerBase();
    if (verb == "lz-nobeam")
        return LazerRead([] { return LS::DevShown() != g_beamBase ? "FAIL a beam drawn with the send held" : "ok"; });
    if (verb == "lz-beam")
        return LazerRead([] { return LS::DevShown() > g_beamBase ? "ok" : "FAIL no beam drawn for the shot sent"; });
    if (verb == "lz-unhit")
        return LazerRead([] {
            return coop::player_hit::AppliedCount() != g_hitBase ? "FAIL a laser's hit applied with its hitter named"
                                                                 : "ok";
        });
    if (verb == "lz-hit")
        return LazerRead([] {
            float health = 0.f;
            if (coop::player_hit::AppliedCount() <= g_hitBase) return "FAIL the laser's delivered hit was not applied";
            if (!V::Read(V::Field::Health, &health)) return "INVALID the guest's health did not read";
            return health < g_healthBase ? "ok" : "FAIL the laser's hit took no health";
        });
    return {};
}

bool Legs() { return Zap() && Angry() && Laser() && Join(); }

}  // namespace coop::dev::easter_drill::angry
