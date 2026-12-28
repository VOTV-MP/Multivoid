// coop/dev/hexpillar_drill.cpp -- see coop/dev/hexpillar_drill.h.

#include "coop/dev/hexpillar_drill.h"

#include "drill_creature_stage.h"  // the players stood ready, the guest's axe (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_world_enum.h"  // DrainPendingExSpawns
#include "coop/dev/births_red.h"
#include "coop/dev/director/director.h"
#include "coop/element/registry.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "coop/world/hexpillar_sync.h"
#include "coop/world/shared_births.h"

#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/dirthole_item.h"
#include "ue_wrap/world/hexpillar.h"
#include "ue_wrap/world/weapon_catalog.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::hexpillar_drill {
namespace {

namespace CF = coop::config;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HP = ue_wrap::hexpillar;
namespace HS = coop::hexpillar_sync;
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

constexpr float kTall = 0.30f;     // the growth the host sets: a mesh 600 cm up
constexpr float kNear = 0.012f;    // two growths this close are one: a few of the pillar's own steps
constexpr float kMeshCm = 2000.f;  // the mesh's height at a growth of 1
constexpr DWORD kSettleMs = 500;

// What one machine sees of a pillar.
struct Seen {
    float growth = -1.f;
    float meshZ = 0.f;
    int   count = 0;  // the pillars standing on this machine
};

// By the object index, which learns of a birth at its next drain: a count in the birth's own task misses it.
int Standing() {
    return ue_wrap::world_instances::ForEach(HP::kClass, [](void*, void*) {}, nullptr);
}

void* PillarOf(uint32_t eid) {
    void* const actor = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor);
    return actor && HP::IsClass(R::ClassOf(actor)) ? actor : nullptr;
}

bool Look(void* pillar, Seen& out) {
    static R::InstanceOffset s_mesh(L"hexPillar");
    static R::InstanceOffset s_place(L"RelativeLocation");
    const int32_t meshAt = pillar ? s_mesh.Of(pillar) : -1;
    void* mesh = nullptr;
    if (meshAt >= 0) std::memcpy(&mesh, static_cast<const uint8_t*>(pillar) + meshAt, sizeof(mesh));
    const int32_t placeAt = mesh ? s_place.Of(mesh) : -1;
    if (placeAt < 0 || !HP::ReadGrowth(pillar, out.growth)) return false;
    FVector at{};
    std::memcpy(&at, static_cast<const uint8_t*>(mesh) + placeAt, sizeof(at));
    out.meshZ = at.Z;
    out.count = Standing();
    return true;
}

// The pillar set at a growth, as its own steps would leave it; `ticking` off, it grows no more.
bool SetTall(void* pillar, bool grows) {
    static R::BoolOffset s_ticking(L"ticking");
    int32_t at = -1;
    uint8_t mask = 0;
    if (!pillar || !s_ticking.Of(pillar, at, mask)) return false;
    uint8_t& byte = static_cast<uint8_t*>(pillar)[at];
    byte = static_cast<uint8_t>(grows ? byte | mask : byte & ~mask);
    return HP::WriteGrowth(pillar, kTall) && HP::Draw(pillar);
}

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// ---- the guest ----

std::string Read(uint32_t eid) {
    Seen seen;
    bool there = false;
    TU::OnGT([&] { there = Look(PillarOf(eid), seen); });
    return there ? TU::Text("ok %.4f %.1f %d", seen.growth, seen.meshZ, seen.count) : "ok none";
}

std::string See(uint32_t eid) {
    if (!TU::Poll("the pillar's copy", 30, [&] { return PillarOf(eid) != nullptr; }))
        return TU::Text("FAIL the host's pillar %u never stood on the guest", eid);
    ::Sleep(kSettleMs);  // a second copy, and the index, have come by then
    return Read(eid);
}

// The explosion's own call on this machine's copy, at a strength no pillar survives.
std::string Blast(uint32_t eid) {
    bool ran = false;
    TU::OnGT([&] {
        void* const pillar = PillarOf(eid);
        void* const fn = pillar ? R::FindDispatchFunction(R::ClassOf(pillar), L"exploded", nullptr) : nullptr;
        ue_wrap::ParamFrame f(fn);
        if (!fn || !f.valid()) return;
        f.Set<float>(L"damage", 100000.f);
        ran = ue_wrap::Call(pillar, f);
    });
    if (!ran) return "INVALID the copy's exploded did not run";
    ::Sleep(kSettleMs);
    bool stands = false;
    TU::OnGT([&] { stands = PillarOf(eid) != nullptr; });
    return stands ? "ok" : "FAIL an explosion on the guest's screen alone broke its copy";
}

std::string Strike(uint32_t eid) {
    bool gone = false, struck = false;
    const auto aim = [&](FVector& at) {
        void* const pillar = PillarOf(eid);
        void* const me = PL::Registry::Get().Local();
        void* const ctrl = me ? E::GetController(me) : nullptr;
        gone = !pillar;
        if (!pillar || !ctrl || !E::TryGetActorLocation(pillar, at)) return false;
        at.Z += 40.f;
        E::SetControlRotation(ctrl, coop::director::LookAt(E::GetCameraLocation(), at));
        return true;
    };
    TU::OnGT([&] { FVector at{}; aim(at); });
    ::Sleep(kSettleMs);  // the pose stream carries the aim the host judges by
    TU::OnGT([&] {
        FVector at{};
        ue_wrap::weapon_catalog::Swing sw;
        if (aim(at) && ue_wrap::weapon_catalog::Lookup(DS::kAxeItem, sw) && sw.canSwing)
            struck = ue_wrap::int_objects::InvokeAddDamage(PillarOf(eid), PL::Registry::Get().Local(), sw.maxDamage, at,
                                                           FVector{});
    });
    if (gone) return "ok gone";
    return struck ? "ok" : "INVALID the swing did not run";
}

std::string RunCommand(int, const std::string& command) {
    const size_t gap = command.find(' ');
    const std::string verb = command.substr(0, gap);
    const uint32_t eid = gap == std::string::npos ? 0u : static_cast<uint32_t>(std::strtoul(command.c_str() + gap, nullptr, 10));
    if (verb == "see") return See(eid);
    if (verb == "read") return Read(eid);
    if (verb == "blast") return Blast(eid);
    if (verb == "strike") return Strike(eid);
    if (verb == "refused") {
        uint32_t n = 0;
        TU::OnGT([&] { n = coop::shared_births::RefusalsOf(HP::kClass); });
        return TU::Text("ok %u", n);
    }
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

// ---- the host ----

// The guest's view of the pillar. False with the verdict said; `there` false when it holds no copy.
bool AskSeen(const char* verb, uint32_t eid, Seen& out, bool& there) {
    std::string text;
    if (TU::Ask(TU::Text("%s %u", verb, eid), 60, text) != TU::Answer::Ok) return false;
    there = std::sscanf(text.c_str(), "%f %f %d", &out.growth, &out.meshZ, &out.count) == 3;
    return true;
}

bool SameHeight(const Seen& host, const Seen& guest) {
    return std::fabs(host.growth - guest.growth) <= kNear && std::fabs(guest.meshZ - kMeshCm * guest.growth) <= 2.f;
}

// Until the guest's copy stands as tall as the host's pillar, which is at least `least`.
bool Matches(uint32_t eid, float least, const char* when) {
    Seen host, guest;
    for (int i = 0; i < 15; ++i) {
        bool mine = false, there = false;
        TU::OnGT([&] { mine = Look(PillarOf(eid), host); });
        if (!mine) return TU::Invalid("the host's own pillar is gone %s", when), false;
        if (!AskSeen("read", eid, guest, there)) return false;
        if (there && host.growth >= least && guest.growth >= least - kNear && SameHeight(host, guest)) {
            UE_LOGI("hexpillar: %hs the host's pillar is at %.4f, the guest's at %.4f with its mesh at %.0f cm; pillars %d and "
                    "%d", when, host.growth, guest.growth, guest.meshZ, host.count, guest.count);
            return true;
        }
        ::Sleep(1000);
    }
    TU::Fail("%s the host's pillar is at %.4f and the guest's stayed at %.4f (mesh %.0f cm)", when, host.growth,
             guest.growth, guest.meshZ);
    return false;
}

// A stone laid before the guest and dug up, as a hole on it does. The pillar's id, or 0 with the verdict said.
uint32_t Dig() {
    TU::StepIs("dig");
    ue_wrap::CachedObjRef stone;
    int before = 0;
    TU::OnGT([&] {
        FVector at{};
        before = Standing();
        if (DS::PlaceAhead(DS::Puppet(), 150.f, at)) stone.Set(ue_wrap::item_spawn::Spawn(L"prop_hexpillar_C", at));
    });
    if (before != 0) return TU::Invalid("the host's world already holds %d pillar(s)", before), 0;
    if (!stone.Get()) return TU::Invalid("the stone did not spawn"), 0;
    ::Sleep(2 * kSettleMs);  // its own birth reaches the guest first
    uint32_t eid = 0;
    int after = 0;
    TU::OnGT([&] {
        {
            const coop::dev::births_red::InStep step;
            if (void* const s = stone.Get()) ue_wrap::dirthole_item::DigUp(s);
        }
        coop::npc_world_enum::DrainPendingExSpawns();
    });
    TU::Poll("the dug pillar", 10, [] { return Standing() > 0; });
    ::Sleep(kSettleMs);
    TU::OnGT([&] {
        void* found = nullptr;
        after = ue_wrap::world_instances::ForEach(
            HP::kClass, [](void* ctx, void* pillar) { *static_cast<void**>(ctx) = pillar; }, &found);
        eid = EidOf(found);
    });
    if (after != 1) return TU::Invalid("the dug stone left %d pillar(s) on the host, not one", after), 0;
    if (!eid) return TU::Fail("the pillar the host dug up is not shared: no guest sees it"), 0;
    Seen guest;
    bool there = false;
    if (!AskSeen("see", eid, guest, there)) return 0;
    if (!there || guest.count != 1) return TU::Fail("the guest has %d pillar(s) after one dig", guest.count), 0;
    TU::StepPassed();
    return eid;
}

bool Grow(uint32_t eid) {
    TU::StepIs("grow");
    bool set = false;
    TU::OnGT([&] { set = SetTall(PillarOf(eid), true); });
    if (!set) return TU::Invalid("the host's pillar could not be set tall"), false;
    if (!Matches(eid, kTall, "set tall")) return false;
    if (!TU::Poll("the pillar's own steps", 120, [&] {
            float a = 0.f;
            return HP::ReadGrowth(PillarOf(eid), a) && a >= kTall + 2.f * kNear;
        }))
        return TU::Invalid("the host's pillar never grew by itself"), false;
    if (!Matches(eid, kTall + 2.f * kNear, "grown by itself")) return false;
    TU::StepPassed();
    return true;
}

bool Blasted(uint32_t eid) {
    TU::StepIs("blast");
    if (!TU::Asked(TU::Text("blast %u", eid), 60)) return false;
    bool stands = false;
    TU::OnGT([&] { stands = PillarOf(eid) != nullptr; });
    if (!stands) return TU::Fail("an explosion on the guest's screen broke the host's pillar"), false;
    TU::StepPassed();
    return true;
}

bool Hit(uint32_t eid) {
    TU::StepIs("hit");
    if (!TU::Asked("axe", 90)) return false;
    ::Sleep(4 * kSettleMs);  // the axe shows in the host's copy of the guest's hand
    uint32_t before = 0, applied = 0;
    TU::OnGT([&] { before = coop::hit_intent::AppliedCount(); });
    bool gone = false;
    for (int i = 0; i < 30 && !gone; ++i) {
        if (!TU::Asked(TU::Text("strike %u", eid), 60)) return false;
        gone = TU::Poll("the host's pillar to break", 1, [&] { return PillarOf(eid) == nullptr; });
    }
    TU::OnGT([&] { applied = coop::hit_intent::AppliedCount() - before; });
    if (!gone) return TU::Fail("30 swings of the guest's left the host's pillar standing (%u applied)", applied), false;
    Seen guest;
    bool there = true;
    for (int i = 0; i < 10 && there; ++i) {
        if (!AskSeen("read", eid, guest, there)) return false;
        if (there) ::Sleep(500);
    }
    if (there) return TU::Fail("the guest's copy outlived the host's broken pillar"), false;
    UE_LOGI("hexpillar: the guest's axe broke the pillar with %u applied hit(s)", applied);
    TU::StepPassed();
    return true;
}

void Play() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    const uint32_t eid = Dig();
    if (!eid) return;
    // A red's arm runs its own step after the dig, so an earlier step cannot say the verdict for it.
    const bool blast = HS::dev::Red("gate"), hit = HS::dev::Red("claim");
    if (!blast && !hit && !Grow(eid)) return;
    if (!hit && !Blasted(eid)) return;
    if (!blast && !Hit(eid)) return;
    TU::PassAll();
}

void Join() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp()) return;
    TU::StepIs("join");
    ue_wrap::CachedObjRef pillar;
    bool early = false, set = false, shared = false;
    TU::OnGT([&] {
        early = !DS::Puppet() && Standing() == 0;
        FVector at{};
        if (!early || !DS::PlaceAhead(PL::Registry::Get().Local(), 300.f, at)) return;
        const coop::dev::births_red::InStep step;
        pillar.Set(ue_wrap::item_spawn::Spawn(HP::kClass, at));
        set = SetTall(pillar.Get(), false);
        coop::npc_world_enum::DrainPendingExSpawns();
        shared = EidOf(pillar.Get()) != 0;
    });
    if (!early) return TU::Invalid("a guest or a pillar was there before the drill's");
    if (!set) return TU::Invalid("the standing pillar did not spawn");
    if (shared) return TU::Invalid("the birth catch took the pillar: births_red=host is not set on the host");
    if (!TU::Poll("the standing pillar in the index", 10, [] { return Standing() > 0; }))
        return TU::Invalid("the standing pillar is not in the object index");
    TU::OnGT([] { HS::dev::WalkAgain(); });
    uint32_t eid = 0;
    TU::Poll("the walk to share the standing pillar", 10, [&] { return (eid = EidOf(pillar.Get())) != 0; });
    if (!eid) return TU::Fail("the pillar that stood before the session is not shared");
    if (!DS::GuestAlive()) return;
    Seen guest;
    bool there = false;
    if (!AskSeen("see", eid, guest, there)) return;
    if (!there || guest.count != 1) return TU::Fail("the guest came to %d pillar(s) where the host has one", guest.count);
    std::string refused;
    if (TU::Ask("refused", 30, refused) != TU::Answer::Ok) return;
    if (std::atoi(refused.c_str()) == 0) return TU::Invalid("the guest's save held no pillar to refuse");
    if (!Matches(eid, kTall, "at the join")) return;
    TU::StepPassed();
    TU::PassAll();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = CF::ResolveEnum(coop::config_registry::rows::hexpillar_drill);
    if (arm == "off") return 0;
    TU::Open("hexpillar", "hexpillar");
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, "", [] {}, &RunCommand);
    else if (arm == "play")
        Play();
    else
        Join();
    return 0;
}

}  // namespace coop::dev::hexpillar_drill
