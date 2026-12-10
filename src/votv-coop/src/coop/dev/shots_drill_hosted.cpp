// coop/dev/shots_drill_hosted.cpp -- see coop/dev/shots_drill.h. The hosted arms' own pieces (coop/shots/shot_hosted.h): the
// item's hand row, the sonic gun's and the Erie hold's use, what the reds let through on the shooter, the sonic arm's box and
// the host's count of what it made. The arms: kavotia, igetis, doohickey (a fun gun whose body is cancelled), sonic (the
// sonic gun's blast, a box staged ahead of the shooter) and erie (the evil Erie hold's drag-off): the host must make each
// judged shot. hosted_forged reports the Erie hold's row from an empty hand: refused as no item held, and nothing made.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "explosion_drill_source.h"  // ReadInt, WriteInt, CallHandVerb, Count (co-located private header)

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::shots_drill::detail {

namespace XD = coop::dev::explosion_drill::detail;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
using Vec = ue_wrap::FVector;

namespace {

unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

// The Erie hold drags off at its 100th hit (its count reaching 100): the arm sets it one short.
constexpr int kBonksBefore = 99;

// The sonic arm's box: 2 m ahead of the shooter's puppet at its height, inside the gun's own radius.
constexpr float kBoxAheadCm = 200.f;
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";

}  // namespace

const wchar_t* HandRowOf(const Spec& sp) {
    if (sp.handRow) return sp.handRow;
    static std::wstring s_row;
    static const Spec*  s_of = nullptr;
    if (s_of == &sp) return s_row.empty() ? nullptr : s_row.c_str();
    s_of = &sp;
    s_row.clear();
    void* cdo = sp.cls ? R::FindClassDefaultObject(sp.cls) : nullptr;
    static R::InstanceOffset s_name(L"name");
    const int32_t off = cdo ? s_name.Of(cdo) : -1;
    if (off >= 0) s_row = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(cdo) + off));
    if (s_row == L"None") s_row.clear();
    Info("hand row of %ls: '%ls'", sp.cls ? sp.cls : L"?", s_row.c_str());
    return s_row.empty() ? nullptr : s_row.c_str();
}

bool UseItem(const Spec& sp, void* player, void* held) {
    if (sp.use == Use::Hand) return XD::CallHandVerb(held, player, L"playerHandUse_LMB");
    if (sp.use == Use::Throw) return XD::CallHandVerb(held, player, L"playerHandUse_RMB");
    // The hold's own hit verb, at its own player, as a swing that lands on him calls it.
    if (!XD::WriteInt(held, L"bonks", kBonksBefore)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(held), L"playerHitWith");
    ue_wrap::ParamFrame f(fn);
    Vec at{};
    E::TryGetActorLocation(player, at);
    return fn && f.valid() && ue_wrap::hit_result::Write(f, L"hit", player, E::RootComponentOf(player), at) &&
           f.Set<void*>(L"player", player) && ue_wrap::Call(held, f);
}

const char* HostedShooterFault(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text,
                               size_t n) {
    // A shot the shooter fires with its READY off plays here: that it was made here is the arm.
    if (!sp.localOnly && now.hostedOwnMade > base.hostedOwnMade) {
        std::snprintf(text, n, "a hosted shot was made on this client (%llu)", U(now.hostedOwnMade - base.hostedOwnMade));
        return text;
    }
    if (now.hostedDissolvedEarly > base.hostedDissolvedEarly) {
        std::snprintf(text, n, "a shot's local body was dissolved before the host's cue (%llu)",
                      U(now.hostedDissolvedEarly - base.hostedDissolvedEarly));
        return text;
    }
    if (now.hostedOwnRan > base.hostedOwnRan) {
        std::snprintf(text, n, "a hosted body ran on this client (%llu)", U(now.hostedOwnRan - base.hostedOwnRan));
        return text;
    }
    if (now.hostedReachRan > base.hostedReachRan) {
        std::snprintf(text, n, "the blast's overlap ran on this client (%llu)", U(now.hostedReachRan - base.hostedReachRan));
        return text;
    }
    return nullptr;
}

Held HeldCheck(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text, size_t n) {
    const coop::shots::Row* row = coop::shots::FindRow(sp.rowId);
    if (!row || row->hosted != coop::shots::HostedMode::Dissolve || sp.shots <= 0 || sp.refuses || sp.localOnly) return Held::Ok;
    const uint64_t held = now.hostedHeld - base.hostedHeld;
    const uint64_t prepared = now.hostedHeldPrepared - base.hostedHeldPrepared;
    if (prepared < held) return Held::Pending;   // the body's post is a few lines on
    const uint64_t hidden = now.hostedHeldHidden - base.hostedHeldHidden;
    const uint64_t off    = now.hostedHeldTickOff - base.hostedHeldTickOff;
    if (hidden < held || off < held) {
        std::snprintf(text, n, "%llu of %llu held bodies were hidden and %llu tickless", U(hidden), U(held), U(off));
        return Held::Fail;
    }
    if (now.hostedHeldTicked > base.hostedHeldTicked) {
        std::snprintf(text, n, "a held body's own tick ran (%llu, refused)", U(now.hostedHeldTicked - base.hostedHeldTicked));
        return Held::Fail;
    }
    // The body ends by the host's confirm: one that ended at its row's lifetime bound was never confirmed, an honest judged shot's
    // confirm having failed to arrive or to match its seq.
    const uint64_t expired = now.hostedHeldExpired - base.hostedHeldExpired;
    if (expired) {
        std::snprintf(text, n, "a held body expired for want of the host's confirm (%llu)", U(expired));
        return Held::Fail;
    }
    return now.hostedDissolved - base.hostedDissolved >= held ? Held::Ok : Held::Pending;
}

bool StageBox(const Spec& sp) {
    coop::RemotePlayer* rp     = coop::players::Registry::Get().Puppet(kShooterSlot);
    void*               puppet = rp ? rp->GetActor() : nullptr;
    Vec                 at{};
    ue_wrap::FRotator   facing{};
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
    if (!cls || !puppet || !E::TryGetActorLocation(puppet, at) || !E::TryGetActorRotation(puppet, facing)) {
        Invalid("host", sp, "the box's class or the shooter's puppet pose could not be read");
        return false;
    }
    const float yaw = facing.Yaw * 0.01745329252f;
    at.X += std::cos(yaw) * kBoxAheadCm;
    at.Y += std::sin(yaw) * kBoxAheadCm;
    if (!E::SpawnActor(cls, at)) {
        Invalid("host", sp, "the box was not made");
        return false;
    }
    Info("host staged the sonic arm's box at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
    return true;
}

const char* HostedHostFault(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base,
                            uint64_t judged, char* text, size_t n) {
    const uint64_t made = now.hostedMade - base.hostedMade;
    if (made != judged) {
        std::snprintf(text, n, "judged %llu hosted shot(s) and made %llu", U(judged), U(made));
        return text;
    }
    // A shot that leaves a world actor: the world-actor lane holds each one the host made, or no mirror reaches a watcher.
    const uint64_t enrolled = now.hostedEnrolled - base.hostedEnrolled;
    if (sp.show == Show::Made && sp.copyClass && enrolled != made) {
        std::snprintf(text, n, "made %llu hosted shot(s) and enrolled %llu on the world-actor lane", U(made), U(enrolled));
        return text;
    }
    if (sp.arm == Arm::Sonic && now.hostedPushed == base.hostedPushed) {
        std::snprintf(text, n, "the sonic blast pushed no prop");
        return text;
    }
    return nullptr;
}

// Only the world's own: an element (a prop or a world actor, the host's or its mirror), never a hand mirror of the class.
int MadeHere(const Spec& sp) {
    if (!sp.copyClass) return 0;
    std::vector<void*> found;
    XD::Count(sp.copyClass, false, &found);
    int n = 0;
    for (void* a : found) n += coop::element::Registry::Get().EidForActor(a) != coop::element::kInvalidId;
    return n;
}

}  // namespace coop::dev::shots_drill::detail
