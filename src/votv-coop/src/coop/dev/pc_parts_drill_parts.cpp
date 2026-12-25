// coop/dev/pc_parts_drill_parts.cpp -- the five parts as the drill reads them, on this peer and in the host's view; see
// coop/dev/pc_parts_drill.h. Everything is read from the live actors.

#include "pc_parts_drill_detail.h"

#include "coop/element/element.h"
#include "coop/element/portable_identity.h"  // IdentityHash, a key's short form on the wire
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/constraint_ties.h"
#include "coop/props/named_child.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_syncer.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_skel_physics.h"  // GetCollisionResponseToChannel

#include <cmath>
#include <cstdio>

namespace coop::dev::pc_parts_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace L  = ue_wrap::laptop;
namespace R  = ue_wrap::reflection;
namespace DG = coop::dev::drill_ground;

constexpr float kSameCm = 15.f;      // the two copies of a part are the same within this
constexpr int   kStillTicks = 90;    // a part rests once it stood still this many ticks
constexpr int   kSayTicks = 600;     // a wait for the rest says every so many ticks what it waits for

struct View {
    uint32_t key[kParts] = {};
    uint32_t eid[kParts] = {};
    int32_t  mm[kParts][3] = {};
    uint32_t speakers = 0;
};
View g_view;

int32_t Mm(float cm) { return static_cast<int32_t>(std::lround(cm * 10.f)); }
int32_t Signed24(uint32_t v) { return static_cast<int32_t>(v << 8) >> 8; }

}  // namespace

bool ReadPart(int i, Part& out) {
    void* const computer = L::EnsureResolved() ? L::Instance() : nullptr;
    out.actor = computer ? L::PartOf(computer, i) : nullptr;
    if (!out.actor || !E::TryGetActorLocation(out.actor, out.at)) return false;
    out.key = ue_wrap::prop::GetKeyString(out.actor);
    out.eid = static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(out.actor));
    return true;
}

uint32_t AnyKeyTag(const std::wstring& key) {
    return static_cast<uint32_t>(coop::element::IdentityHash(key)) & 0xFFFFFF;
}

uint32_t KeyTag(const std::wstring& key) { return coop::named_child::IsNamedKey(key) ? AnyKeyTag(key) : 0; }

bool PartEnded(int i) {
    void* const computer = L::EnsureResolved() ? L::Instance() : nullptr;
    return computer && !L::PartOf(computer, i);
}

float Cm(const ue_wrap::FVector& a, const ue_wrap::FVector& b) { return DG::Dist(a, b); }

void SayMeasure(const char* who) {
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) {
            UE_LOGI("pc-parts-drill: %s MEASURE %ls: not there", who, L::PartComponent(i));
            continue;
        }
        ue_wrap::FRotator rot{};
        E::TryGetActorRotation(p.actor, rot);
        void* tied[32];
        UE_LOGI("pc-parts-drill: %s MEASURE %ls: key=%ls eid=%u class=%ls simulating=%d frozen=%d ties=%zu at (%.1f,%.1f,%.1f) "
                "rot (%.0f,%.0f,%.0f)", who, L::PartComponent(i), p.key.c_str(), p.eid,
                R::ClassNameOf(p.actor).c_str(), E::IsActorRootSimulatingPhysics(p.actor) ? 1 : 0,
                ue_wrap::prop::IsFrozen(p.actor) ? 1 : 0, coop::constraint_ties::TiesOf(p.actor, tied, 32), p.at.X, p.at.Y,
                p.at.Z, rot.Pitch, rot.Yaw, rot.Roll);
    }
}

uint32_t SpeakerCount() {
    Part p;
    if (!ReadPart(kSpeaker, p)) return 0;
    const std::wstring cls = R::ClassNameOf(p.actor);
    const std::wstring row = ue_wrap::prop::GetPropNameString(p.actor);
    uint32_t n = 0;
    for (void* const o : R::FindObjectsByClass(cls.c_str()))
        if (o && R::IsLive(o) && ue_wrap::prop::GetPropNameString(o) == row) ++n;
    return n;
}

void SaySpeeds(const char* when) {
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) continue;
        const ue_wrap::prop::VelocityState v = ue_wrap::prop::GetPhysicsVelocity(p.actor);
        UE_LOGI("pc-parts-drill: %s: %ls at (%.1f,%.1f,%.1f) lin=(%.1f,%.1f,%.1f) ang=(%.1f,%.1f,%.1f)", when, L::PartComponent(i),
                p.at.X, p.at.Y, p.at.Z, v.linearCmS.X, v.linearCmS.Y, v.linearCmS.Z, v.angularDegS.X, v.angularDegS.Y,
                v.angularDegS.Z);
    }
}

bool Home(const ue_wrap::FVector (&home)[kParts], uint32_t skip, char* why, size_t n, int* part, float* cm) {
    for (int i = 0; i < kParts; ++i) {
        if (skip & Bit(i)) continue;
        Part p;
        if (!ReadPart(i, p)) {
            std::snprintf(why, n, "%ls is not there", L::PartComponent(i));
            return false;
        }
        const float off = Cm(p.at, home[i]);
        if (off > kHomeCm) {
            std::snprintf(why, n, "%ls stands %.0f cm from home, at (%.0f,%.0f,%.0f)", L::PartComponent(i), off, p.at.X,
                          p.at.Y, p.at.Z);
            if (part) *part = i;
            if (cm) *cm = off;
            return false;
        }
    }
    return true;
}

void Rest::Restart() {
    for (auto& s : s_) DG::Restart(s);
    ticks_ = 0;
}

bool Rest::Tick() {
    const bool say = ++ticks_ % kSayTicks == 0;
    bool all = true;
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) {
            if (say) UE_LOGI("pc-parts-drill: the rest waits: %ls does not read", L::PartComponent(i));
            return false;
        }
        if (DG::Stable(s_[i], p.at, /*bodyAtRest=*/true, kStillTicks)) continue;
        all = false;  // every part's own count goes on
        if (say)
            UE_LOGI("pc-parts-drill: the rest waits: %ls at (%.1f,%.1f,%.1f) parked=%d authored=%d driven=%d quiet=%d "
                    "simulating=%d", L::PartComponent(i), p.at.X, p.at.Y, p.at.Z,
                    coop::prop_drive_stream::IsParked(p.actor), coop::prop_syncer::AuthorsActorHere(p.actor),
                    coop::prop_drive_host::ContextOf(p.actor, p.eid).open, DG::Quiet(p.actor),
                    E::IsActorRootSimulatingPhysics(p.actor));
    }
    return all;
}

namespace {

// One part's shape as its collision has it, and the slot's support: what a line down from the slot's middle strikes first, of
// the level and of the physics bodies, the slot aside.
void SayShape(const char* name, const Part& p) {
    ue_wrap::FVector origin{}, extent{};
    const bool bounds = E::GetActorBounds(p.actor, /*onlyColliding=*/true, origin, extent);
    ue_wrap::FRotator rot{};
    const bool turned = E::TryGetActorRotation(p.actor, rot);
    const ue_wrap::FVector scale = E::GetActorScale3D(p.actor);
    UE_LOGI("pc-parts-drill: SHAPE %s rot (%.2f,%.2f,%.2f) scale (%.3f,%.3f,%.3f) collides z %.2f..%.2f%s", name, rot.Pitch,
            rot.Yaw, rot.Roll, scale.X, scale.Y, scale.Z, origin.Z - extent.Z, origin.Z + extent.Z,
            bounds && turned ? "" : " (unread)");
    // Whether the part's body may meet another part's at all, as the engine answers it now: enabled 3 is query and physics,
    // channel 5 is PhysicsBody, a response of 2 blocks.
    void* const mesh = ue_wrap::prop::GetStaticMesh(p.actor);
    UE_LOGI("pc-parts-drill: COLLISION %s enabled=%d channel=%d to PhysicsBody=%d, WorldDynamic=%d, WorldStatic=%d", name,
            E::GetComponentCollisionEnabled(mesh), E::GetComponentCollisionObjectType(mesh),
            E::GetCollisionResponseToChannel(mesh, 5), E::GetCollisionResponseToChannel(mesh, 1),
            E::GetCollisionResponseToChannel(mesh, 0));
}

void SaySupport(const Part& slot) {
    constexpr uint8_t kTypes[] = {0, 1, 3};   // the level, what moves in it, the physics bodies
    void* const ignore[] = {slot.actor};
    constexpr float kOut = 8.f;               // the slot's middle and four points of its underside
    const float at[5][2] = {{0.f, 0.f}, {kOut, kOut}, {kOut, -kOut}, {-kOut, kOut}, {-kOut, -kOut}};
    for (const auto& o : at) {
        ue_wrap::trace::Hit hit;
        const ue_wrap::FVector from{slot.at.X + o[0], slot.at.Y + o[1], slot.at.Z + 3.f};
        const bool ran = ue_wrap::trace::LineHitForObjects(slot.actor, from, {from.X, from.Y, from.Z - 70.f}, kTypes, 3,
                                                           ignore, 1, &hit);
        UE_LOGI("pc-parts-drill: SUPPORT at (%+.0f,%+.0f): %s z %.2f, %.2f cm below the slot, %ls of %ls '%ls'", o[0], o[1],
                !ran ? "unread" : hit.blocked ? "struck" : "nothing", hit.blocked ? hit.point.Z : 0.f,
                hit.blocked ? slot.at.Z - hit.point.Z : 0.f,
                hit.component ? R::ToString(R::NameOf(hit.component)).c_str() : L"none",
                hit.actor ? R::ClassNameOf(hit.actor).c_str() : L"none",
                hit.actor && ue_wrap::prop::IsDescendantOfProp(hit.actor)
                    ? ue_wrap::prop::GetInteractableKeyString(hit.actor).c_str() : L"");
    }
}

}  // namespace

void WatchStack() {
    constexpr int kMaxLines = 400;
    static int s_tick = 0, s_lines = 0;
    static int s_state = -1, s_shapes = 0;
    static ue_wrap::FVector s_on{};
    ++s_tick;
    Part slot, box;
    if (s_lines >= kMaxLines || !ReadPart(kZip, slot) || !ReadPart(kCase, box)) return;
    const auto stateOf = [](const Part& p) {
        return (coop::prop_drive_stream::IsParked(p.actor) ? 2 : 0) + (E::IsActorRootBodyAtRest(p.actor) ? 0 : 1);
    };
    const int slotState = stateOf(slot), boxState = stateOf(box);
    const ue_wrap::FVector on{slot.at.X - box.at.X, slot.at.Y - box.at.Y, slot.at.Z - box.at.Z};
    if (s_state == slotState * 4 + boxState && Cm(on, s_on) < 1.f) return;
    if (s_state != slotState * 4 + boxState && s_shapes < 60) {
        ++s_shapes;
        SayShape("slot", slot);
        SayShape("case", box);
        SaySupport(slot);
    }
    s_state = slotState * 4 + boxState;
    s_on = on;
    ++s_lines;
    UE_LOGI("pc-parts-drill: STACK tick %d: slot (%.1f,%.1f,%.1f) driven=%d awake=%d, case (%.1f,%.1f,%.1f) driven=%d awake=%d, "
            "slot on case (%.1f,%.1f,%.1f)", s_tick, slot.at.X, slot.at.Y, slot.at.Z, slotState / 2, slotState % 2, box.at.X,
            box.at.Y, box.at.Z, boxState / 2, boxState % 2, on.X, on.Y, on.Z);
}

void WatchWakes() {
    constexpr int kMaxLines = 600;
    static int s_tick = 0, s_lines = 0;
    static int s_state[kParts] = {-1, -1, -1, -1, -1};
    ++s_tick;
    for (int i = 0; i < kParts && s_lines < kMaxLines; ++i) {
        Part p;
        if (!ReadPart(i, p)) continue;
        const int parked = coop::prop_drive_stream::IsParked(p.actor) ? 1 : 0;
        const int awake = E::IsActorRootBodyAtRest(p.actor) ? 0 : 1;
        if (s_state[i] == parked * 2 + awake) continue;
        s_state[i] = parked * 2 + awake;
        ++s_lines;
        UE_LOGI("pc-parts-drill: WAKE tick %d: %ls awake=%d parked=%d at (%.1f,%.1f,%.1f)", s_tick, L::PartComponent(i), awake,
                parked, p.at.X, p.at.Y, p.at.Z);
    }
}

bool SendView(coop::net::Session& s) {
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) return false;
        SendWord(s, static_cast<uint32_t>(Word::Key0) + i, KeyTag(p.key));
        SendWord(s, static_cast<uint32_t>(Word::Eid0) + i, p.eid);
        const float axis[3] = {p.at.X, p.at.Y, p.at.Z};
        for (int a = 0; a < 3; ++a)
            SendWord(s, static_cast<uint32_t>(Word::Pose0) + i * 3 + a, static_cast<uint32_t>(Mm(axis[a])));
    }
    SendWord(s, Word::Speakers, SpeakerCount());
    return true;
}

void TakeView(uint32_t word, uint32_t arg) {
    const uint32_t key0 = static_cast<uint32_t>(Word::Key0), eid0 = static_cast<uint32_t>(Word::Eid0);
    const uint32_t pose0 = static_cast<uint32_t>(Word::Pose0);
    if (word == static_cast<uint32_t>(Word::Speakers)) g_view.speakers = arg;
    else if (word >= key0 && word < key0 + kParts) g_view.key[word - key0] = arg;
    else if (word >= eid0 && word < eid0 + kParts) g_view.eid[word - eid0] = arg;
    else if (word >= pose0 && word < pose0 + kParts * 3) g_view.mm[(word - pose0) / 3][(word - pose0) % 3] = Signed24(arg);
}

void ForgetView() { g_view = View{}; }

void SayDrift() {
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) continue;
        const ue_wrap::FVector host{g_view.mm[i][0] / 10.f, g_view.mm[i][1] / 10.f, g_view.mm[i][2] / 10.f};
        UE_LOGI("pc-parts-drill: DRIFT %ls %.1f", L::PartComponent(i), Cm(p.at, host));
    }
}

uint32_t ViewEid(int i) { return g_view.eid[i]; }
uint32_t ViewKey(int i) { return g_view.key[i]; }
uint32_t ViewSpeakers() { return g_view.speakers; }

bool SameAsView(uint32_t skipMask, char* why, size_t n) {
    for (int i = 0; i < kParts; ++i) {
        if (skipMask & Bit(i)) continue;
        Part p;
        if (!ReadPart(i, p)) {
            std::snprintf(why, n, "%ls is not there", L::PartComponent(i));
            return false;
        }
        const uint32_t tag = KeyTag(p.key);
        if (tag == 0 || tag != g_view.key[i] || p.eid == coop::element::kInvalidId || (p.eid & 0xFFFFFF) != g_view.eid[i]) {
            std::snprintf(why, n, "%ls: key '%ls' (hash %06x, host %06x) eid %u (host %u)", L::PartComponent(i),
                          p.key.c_str(), tag, g_view.key[i], p.eid, g_view.eid[i]);
            return false;
        }
        const ue_wrap::FVector host{g_view.mm[i][0] / 10.f, g_view.mm[i][1] / 10.f, g_view.mm[i][2] / 10.f};
        const float off = Cm(p.at, host);
        if (off > kSameCm) {
            std::snprintf(why, n, "%ls stands %.0f cm from the host's: (%.0f,%.0f,%.0f) here, (%.0f,%.0f,%.0f) there",
                          L::PartComponent(i), off, p.at.X, p.at.Y, p.at.Z, host.X, host.Y, host.Z);
            return false;
        }
    }
    std::snprintf(why, n, "the copies are the host's");
    return true;
}

}  // namespace coop::dev::pc_parts_drill::detail
