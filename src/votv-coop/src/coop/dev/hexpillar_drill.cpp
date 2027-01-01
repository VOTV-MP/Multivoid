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
#include "coop/dev/hexpillar_red.h"
#include "coop/element/class_load_wait.h"
#include "coop/element/registry.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/world/hexpillar_sync.h"
#include "coop/world/shared_births.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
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
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::hexpillar_drill {
namespace {

namespace CF = coop::config;
namespace DM = coop::dev::drill_marker;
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
constexpr float kOwnGrowth = 0.003f;  // what the pillar is waited for to grow by itself: some 15 s of its steps
constexpr float kExact = 0.0002f;  // the wire carries the growth whole, so its own steps are compared this closely
constexpr float kMeshCm = 2000.f;  // the mesh's height at a growth of 1
constexpr DWORD kSettleMs = 500;
constexpr float kHigh = 0.50f;          // the growth of the high step: a mesh 10 m up
constexpr float kHighLeast = 320.f;     // the struck point stands this far over the foot at least,
constexpr float kHighMost = 380.f;      // and no farther than this
constexpr float kStandCm = 130.f;       // the guest's stand from the pillar's axis, its side some 60 cm off
constexpr float kStandReachCm = 20.f;
constexpr int   kWalkS = 60;
constexpr float kAimCos = 0.99619f;     // the host's newest aim of the guest is within 5 degrees of the asked one
constexpr uint32_t kSwings = 30;        // applied swings that leave the pillar standing are a FAIL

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
bool SetTall(void* pillar, float growth, bool grows) {
    static R::BoolOffset s_ticking(L"ticking");
    int32_t at = -1;
    uint8_t mask = 0;
    if (!pillar || !s_ticking.Of(pillar, at, mask)) return false;
    uint8_t& byte = static_cast<uint8_t*>(pillar)[at];
    byte = static_cast<uint8_t>(grows ? byte | mask : byte & ~mask);
    return HP::WriteGrowth(pillar, growth) && HP::Draw(pillar);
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

// The guest's view behind the host's marker `mark`. A spawn that waits for its class is still on its way.
std::string ReadBehind(uint32_t eid, uint32_t mark) {
    if (!TU::AwaitMark(DM::Tag::kHexPillar, mark)) return "INVALID the host's marker never came";
    if (!TU::Poll("the pillar's class", 30, [&] {
            return PillarOf(eid) != nullptr || !coop::element::class_load_wait::IsParked("WorldActorSpawn", eid);
        }))
        return "INVALID the pillar's class never loaded on the guest";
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

// A point on the pillar's mesh this player's camera sees: the first hit on the Visibility channel, the one the swing's own
// line traces, toward the axis `aboveCm` over the foot. False when that line does not strike this pillar. Game thread.
bool SeenPoint(void* pillar, float aboveCm, FVector& out) {
    void* const me = PL::Registry::Get().Local();
    FVector foot{};
    if (!me || !pillar || !E::TryGetActorLocation(pillar, foot)) return false;
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitChannel(me, E::GetCameraLocation(), {foot.X, foot.Y, foot.Z + aboveCm}, 0, nullptr, 0,
                                        &hit) ||
        !hit.blocked || hit.actor != pillar)
        return false;
    out = hit.point;
    return true;
}

// The guest walks to a stand beside the pillar and looks up at a point of its side more than 3.2 m over the foot and within
// the axe's reach of its eye; the answer is the point, then the camera's place.
std::string LookUp(uint32_t eid) {
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    TU::OnGT([&] {
        void* const pillar = PillarOf(eid);
        void* const me = PL::Registry::Get().Local();
        FVector foot{}, mine{};
        if (!pillar || !me || !E::TryGetActorLocation(pillar, foot) || !E::TryGetActorLocation(me, mine)) return;
        const float dx = mine.X - foot.X, dy = mine.Y - foot.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (!(len > 1.f)) return;
        const FVector stand{foot.X + dx / len * kStandCm, foot.Y + dy / len * kStandCm, mine.Z};
        walk = coop::director::StartBackgroundWalk(stand, kStandReachCm, kWalkS, /*carry=*/true, pillar);
    });
    if (!walk) return "INVALID the stand beside the pillar could not be read";
    if (!TU::Poll("the walk to the pillar", kWalkS + 10, [&] { return walk->state.load() != 0; }) ||
        walk->state.load() != 1) {
        coop::director::CancelBackgroundWalk(*walk);
        return "INVALID the director's walk to the pillar did not arrive";
    }
    bool found = false;
    FVector point{}, cam{};
    TU::OnGT([&] {
        void* const pillar = PillarOf(eid);
        void* const me = PL::Registry::Get().Local();
        void* const ctrl = me ? E::GetController(me) : nullptr;
        FVector foot{};
        ue_wrap::weapon_catalog::Swing sw;
        if (!pillar || !ctrl || !E::TryGetActorLocation(pillar, foot) ||
            !ue_wrap::weapon_catalog::Lookup(DS::kAxeItem, sw) || !sw.canSwing)
            return;
        cam = E::GetCameraLocation();
        // Up the axis until the line's hit on the side stands high enough, and no farther than the swing's own line goes.
        for (float above = kHighLeast; above <= 900.f && !found; above += 10.f) {
            FVector at{};
            if (!SeenPoint(pillar, above, at)) continue;
            const float dx = at.X - cam.X, dy = at.Y - cam.Y, dz = at.Z - cam.Z;
            if (at.Z - foot.Z < kHighLeast || at.Z - foot.Z > kHighMost || !(std::sqrt(dx * dx + dy * dy + dz * dz) <= sw.length))
                continue;
            point = at;
            found = true;
        }
        if (found) E::SetControlRotation(ctrl, coop::director::LookAt(cam, point));
    });
    if (!found) return "INVALID no point of the pillar's side stands high over the foot within the axe's reach";
    return TU::Text("ok %.2f %.2f %.2f %.2f %.2f %.2f", point.X, point.Y, point.Z, cam.X, cam.Y, cam.Z);
}

// One swing of the guest's axe at `point` on its copy of the pillar, the look there: `sent` when it asked the host, `unsent`
// when it did not, `gone` when the guest holds no copy.
std::string SwingAt(uint32_t eid, const FVector& point) {
    bool gone = false, struck = false, sent = false;
    TU::OnGT([&] {
        void* const pillar = PillarOf(eid);
        void* const me = PL::Registry::Get().Local();
        void* const ctrl = me ? E::GetController(me) : nullptr;
        ue_wrap::weapon_catalog::Swing sw;
        gone = !pillar;
        if (!pillar || !ctrl || !ue_wrap::weapon_catalog::Lookup(DS::kAxeItem, sw) || !sw.canSwing) return;
        E::SetControlRotation(ctrl, coop::director::LookAt(E::GetCameraLocation(), point));
        const uint32_t before = coop::hit_intent::dev::SentCount();
        struck = ue_wrap::int_objects::InvokeAddDamage(pillar, me, sw.maxDamage, point, FVector{});
        sent = coop::hit_intent::dev::SentCount() > before;
    });
    if (gone) return "ok gone";
    if (!struck) return "INVALID the swing did not run";
    return sent ? "ok sent" : "ok unsent";
}

std::string RunCommand(int, const std::string& command) {
    const size_t gap = command.find(' ');
    const std::string verb = command.substr(0, gap);
    const uint32_t eid = gap == std::string::npos ? 0u : static_cast<uint32_t>(std::strtoul(command.c_str() + gap, nullptr, 10));
    if (verb == "read") {
        uint32_t id = 0, mark = 0;
        if (sscanf_s(command.c_str() + gap, "%u %u", &id, &mark) != 2) return "INVALID the read's marker did not read";
        return ReadBehind(id, mark);
    }
    if (verb == "blast") return Blast(eid);
    if (verb == "lookup") return LookUp(eid);
    if (verb == "swingat") {
        uint32_t id = 0;
        FVector p{};
        if (sscanf_s(command.c_str() + gap, "%u %f %f %f", &id, &p.X, &p.Y, &p.Z) != 4)
            return "INVALID the swing's point did not read";
        return SwingAt(id, p);
    }
    if (verb == "refused") {
        uint32_t n = 0;
        TU::OnGT([&] { n = coop::shared_births::RefusalsOf(HP::kClass); });
        return TU::Text("ok %u", n);
    }
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

// ---- the host ----

// The guest's view of the pillar, read behind a marker the host sends now. False with the verdict said; `there` false when
// it holds no copy.
bool AskSeen(uint32_t eid, Seen& out, bool& there) {
    const uint32_t mark = TU::Mark(DM::Tag::kHexPillar);
    std::string text;
    if (!mark || TU::Ask(TU::Text("read %u %u", eid, mark), 150, text) != TU::Answer::Ok) return false;
    there = sscanf_s(text.c_str(), "%f %f %d", &out.growth, &out.meshZ, &out.count) == 3;
    return true;
}

// Until the host's growth rounds have reached `due`, as GrowDue gave it when the growth was read.
bool Sent(uint32_t due) {
    if (TU::Poll("the host to send the growth", 30, [&] { return HS::dev::GrowRounds() >= due; })) return true;
    TU::Invalid("the host never sent its growth");
    return false;
}

// The guest's copy, read behind the host's marker, stands at `least` or higher: a growth the host had sent ahead of it.
bool Matches(uint32_t eid, float least, const char* when, float slack = kNear) {
    Seen host, guest;
    bool mine = false, there = false;
    TU::OnGT([&] { mine = Look(PillarOf(eid), host); });
    if (!mine) return TU::Invalid("the host's own pillar is gone %s", when), false;
    if (!AskSeen(eid, guest, there)) return false;
    if (!there || !(guest.growth >= least - slack) || !(std::fabs(guest.meshZ - kMeshCm * guest.growth) <= 2.f)) {
        TU::Fail("%s the host had sent %.4f and the guest's copy stands at %.4f (mesh %.0f cm)", when, least, guest.growth,
                 guest.meshZ);
        return false;
    }
    UE_LOGI("hexpillar: %hs the host's pillar is at %.4f, the guest's at %.4f with its mesh at %.0f cm; pillars %d and %d", when,
            host.growth, guest.growth, guest.meshZ, host.count, guest.count);
    return true;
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
    TU::OnGT([&] {
        coop::npc_world_enum::DrainPendingExSpawns();  // the birth catch has what stands: with no id now it is not shared
        void* found = nullptr;
        after = ue_wrap::world_instances::ForEach(
            HP::kClass, [](void* ctx, void* pillar) { *static_cast<void**>(ctx) = pillar; }, &found);
        eid = EidOf(found);
    });
    if (after != 1) return TU::Invalid("the dug stone left %d pillar(s) on the host, not one", after), 0;
    if (!eid) return TU::Fail("the pillar the host dug up is not shared: no guest sees it"), 0;
    Seen guest;
    bool there = false;
    if (!AskSeen(eid, guest, there)) return 0;
    if (!there) return TU::Fail("the host's pillar %u is not on the guest behind the host's marker", eid), 0;
    if (guest.count != 1) return TU::Fail("the guest has %d pillar(s) after one dig", guest.count), 0;
    TU::StepPassed();
    return eid;
}

bool Grow(uint32_t eid) {
    TU::StepIs("grow");
    bool set = false;
    uint32_t due = 0;
    TU::OnGT([&] {
        set = SetTall(PillarOf(eid), kTall, true);
        due = HS::dev::GrowDue(eid);
    });
    if (!set) return TU::Invalid("the host's pillar could not be set tall"), false;
    if (!Sent(due) || !Matches(eid, kTall, "set tall")) return false;
    float grown = 0.f;
    if (!TU::Poll("the pillar's own steps", 120, [&] {
            if (!HP::ReadGrowth(PillarOf(eid), grown) || grown < kTall + kOwnGrowth) return false;
            due = HS::dev::GrowDue(eid);
            return true;
        }))
        return TU::Invalid("the host's pillar never grew by itself"), false;
    if (!Sent(due) || !Matches(eid, grown, "grown by itself", kExact)) return false;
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

// The guest holds the axe, and the host's copy of its hand shows it.
bool AxeInHand() {
    bool held = false;
    TU::OnGT([&] { held = coop::hand_item::HeldItem(1) == DS::kAxeItem; });
    if (held) return true;
    if (!TU::Asked("axe", 90)) return false;
    if (!TU::Poll("the host to see the guest's axe", 60, [] { return coop::hand_item::HeldItem(1) == DS::kAxeItem; }))
        return TU::Invalid("the host never saw the axe in the guest's hand"), false;
    return true;
}

// The host's word on a swing of the guest's at the pillar: applied, or refused with `g_why`. Game thread.
uint32_t    g_struckEid = 0;
int         g_served = 0;  // 0 none yet, 1 applied, 2 refused
const char* g_why = "";

void OnServed(uint32_t eid, bool served, const char* reason) {
    if (eid != g_struckEid || g_served) return;
    g_served = served ? 1 : 2;
    if (reason) g_why = reason;
}

// The guest walks beside its copy and looks up at a point of it, and the host's newest aim of it follows: a swing is judged
// by the aim held as it arrives. False with the verdict said.
bool AskLook(uint32_t eid, FVector& point) {
    std::string reply;
    if (TU::Ask(TU::Text("lookup %u", eid), 120, reply) != TU::Answer::Ok) return false;
    FVector cam{};
    if (sscanf_s(reply.c_str(), "%f %f %f %f %f %f", &point.X, &point.Y, &point.Z, &cam.X, &cam.Y, &cam.Z) != 6)
        return TU::Invalid("the guest's point did not read: '%hs'", reply.c_str()), false;
    const float dx = point.X - cam.X, dy = point.Y - cam.Y, dz = point.Z - cam.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!TU::Poll("the host to see the guest look at the pillar", 10, [&] {
            coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(1);
            if (!rp || !rp->valid()) return false;
            const FVector aim = rp->GetLatestAimDirection();
            return len > 0.f && (aim.X * dx + aim.Y * dy + aim.Z * dz) / len >= kAimCos;
        }))
        return TU::Invalid("the host never saw the guest look at the point"), false;
    return true;
}

enum class Swung { Applied, Gone, Said };

// One swing of the guest's at `point` and the host's word on it. Gone: the guest held no copy to swing at. Said: the
// verdict is said, FAIL for a swing that asked the host nothing and for one the host refused.
Swung SwingOnce(uint32_t eid, const FVector& point) {
    TU::OnGT([&] {
        g_struckEid = eid;
        g_served = 0;
        g_why = "";
        coop::hit_intent::dev::SetServedObserver(&OnServed);
    });
    std::string reply;
    const bool answered =
        TU::Ask(TU::Text("swingat %u %.2f %.2f %.2f", eid, point.X, point.Y, point.Z), 60, reply) == TU::Answer::Ok;
    const bool judged =
        answered && reply == "sent" && TU::Poll("the host's word on the swing", 30, [] { return g_served != 0; });
    int served = 0;
    const char* why = "";
    TU::OnGT([&] {
        coop::hit_intent::dev::SetServedObserver(nullptr);
        served = g_served;
        why = g_why;
    });
    if (!answered) return Swung::Said;
    if (reply == "gone") return Swung::Gone;
    if (reply != "sent") return TU::Fail("the guest's swing asked the host nothing"), Swung::Said;
    if (!judged) return TU::Invalid("the host never judged the guest's swing"), Swung::Said;
    if (served != 1) return TU::Fail("the host refused the guest's swing: %hs", why), Swung::Said;
    return Swung::Applied;
}

// The pillar set 10 m high on both games, and the guest, the axe in its hand, at a stand beside it looking at a point of
// its side high over the foot. False with the verdict said.
bool StandHigh(uint32_t eid, FVector& point) {
    bool set = false;
    uint32_t due = 0;
    TU::OnGT([&] {
        set = SetTall(PillarOf(eid), kHigh, false);
        due = HS::dev::GrowDue(eid);
    });
    if (!set) return TU::Invalid("the host's pillar could not be set tall"), false;
    return Sent(due) && Matches(eid, kHigh, "set high") && AxeInHand() && AskLook(eid, point);
}

// One swing of the guest's at a point of the tall pillar's side high over the foot, from a stand the director walked it to,
// is applied by the host.
bool High(uint32_t eid) {
    TU::StepIs("high");
    FVector point{};
    if (!StandHigh(eid, point)) return false;
    float over = 0.f;
    TU::OnGT([&] {
        FVector foot{};
        if (E::TryGetActorLocation(PillarOf(eid), foot)) over = point.Z - foot.Z;
    });
    UE_LOGI("hexpillar: the guest swings %.0f cm over the pillar's foot", over);
    const Swung swung = SwingOnce(eid, point);
    if (swung == Swung::Gone) TU::Invalid("the guest held no copy to swing at");
    if (swung != Swung::Applied) return false;
    bool stands = false;
    TU::OnGT([&] { stands = PillarOf(eid) != nullptr; });
    UE_LOGI("hexpillar: the swing was applied, the pillar %hs", stands ? "still stands" : "broke by it");
    TU::StepPassed();
    return true;
}

// The guest's axe breaks the pillar for both. A pillar the high step's swing left standing, or that no swing has met yet,
// is swung at from the high stand until it breaks; one that swing broke is not there to swing at. Then the copy is gone.
bool Hit(uint32_t eid) {
    TU::StepIs("hit");
    bool standing = false;
    TU::OnGT([&] { standing = PillarOf(eid) != nullptr; });
    FVector point{};
    if (standing && !StandHigh(eid, point)) return false;
    uint32_t swings = 0;
    bool gone = !standing;
    // The host's element is retired and its end sent in one call: once it is gone the marker is behind the end.
    const auto ended = [&] { return EL::Registry::Get().Get(static_cast<EL::ElementId>(eid)) == nullptr; };
    while (!gone && swings < kSwings) {
        const Swung swung = SwingOnce(eid, point);
        if (swung == Swung::Said) return false;
        if (swung == Swung::Gone) {
            bool stands = false;
            TU::OnGT([&] { stands = !ended(); });
            if (stands) return TU::Fail("the guest's copy is gone while the host's pillar stands"), false;
            break;
        }
        ++swings;
        gone = TU::Poll("the host's pillar to break", 1, [&] { return PillarOf(eid) == nullptr; });
    }
    if (!TU::Poll("the host's pillar element to end", 10, ended)) {
        if (swings >= kSwings) TU::Fail("%u applied swings of the guest's left the host's pillar standing", swings);
        else TU::Invalid("the host's pillar did not end after %u applied swing(s)", swings);
        return false;
    }
    uint32_t applied = 0;
    TU::OnGT([&] { applied = coop::hit_intent::AppliedCount(); });  // the run's, the high step's swing among them
    if (!applied) return TU::Invalid("the host's pillar ended with no swing of the guest's applied"), false;
    Seen guest;
    bool there = true;
    if (!AskSeen(eid, guest, there)) return false;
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
    namespace RED = coop::dev::hexpillar_red;
    const bool blast = RED::Is("gate"), hit = RED::Is("claim"), foot = RED::Is("foot");
    if (!blast && !hit && !foot && !Grow(eid)) return;
    if (!hit && !foot && !Blasted(eid)) return;
    if (!blast && !hit && !High(eid)) return;
    if (!blast && !foot && !Hit(eid)) return;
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
        set = SetTall(pillar.Get(), kTall, false);
        coop::npc_world_enum::DrainPendingExSpawns();
        shared = EidOf(pillar.Get()) != 0;
    });
    if (!early) return TU::Invalid("a guest or a pillar was there before the drill's");
    if (!set) return TU::Invalid("the standing pillar did not spawn");
    if (shared) return TU::Invalid("the birth catch took the pillar: births_red=host is not set on the host");
    if (!TU::Poll("the standing pillar in the index", 10, [] { return Standing() > 0; }))
        return TU::Invalid("the standing pillar is not in the object index");
    TU::OnGT([] { coop::world_actor_sync::dev::WalkStandingAgain(); });
    if (!TU::Poll("the walk over what stands", 30, [] { return coop::world_actor_sync::dev::StandingWalked(); }))
        return TU::Invalid("the walk over the standing pillars never ran");
    uint32_t eid = 0;
    TU::OnGT([&] { eid = EidOf(pillar.Get()); });
    if (!eid) return TU::Fail("the pillar that stood before the session is not shared");
    if (!DS::GuestAlive()) return;
    Seen guest;
    bool there = false;
    if (!AskSeen(eid, guest, there)) return;
    if (!there) return TU::Fail("the host's pillar %u is not on the guest behind the host's marker", eid);
    if (guest.count != 1) return TU::Fail("the guest came to %d pillar(s) where the host has one", guest.count);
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
