// coop/dev/building_laid_drill_host.cpp -- the host's steps of the laid pieces drill: the pieces made in front of its player (a
// string of lights laid by its own load from a record of three points), named by their element ids, and the gone arm's destroy.
// See coop/dev/building_laid_drill.h.

#include "building_laid_drill_detail.h"

#include "coop/building/building_birth.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <vector>

namespace coop::dev::building_laid_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace CR = ue_wrap::class_resolve;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace SR = ue_wrap::save_record;

namespace {

enum class HSt { Start, Named, WaitSeen, WaitDestroyOp, Finished };
HSt g_h = HSt::Start;
uint64_t g_stepAt = 0;

struct Piece {
    Arm arm = Arm::Off;
    ue_wrap::CachedObjRef ref;
    uint32_t eid = 0;
};
std::vector<Piece> g_pieces;
uint32_t g_destroyedEid = 0;  // the gone arm: the eid whose destroy op the lane has sent

// The lane's own word that an op went: the gone arm's verdict word follows the destroy op, which the death seam sends after
// the destroy call returns.
void OnSent(uint8_t op, uint32_t eid, bool sent) {
    if (op == coop::net::kBuildingStateDestroy && sent) g_destroyedEid = eid;
}

void Go(HSt s) {
    g_h = s;
    g_stepAt = Now();
}

bool Late(const char* why) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    Invalid("%s", why);
    return true;
}

// A string of lights laid as a spool lays one: three points ahead of its place, handed to its own load, which adds each and
// finishes the string.
bool LayLights(void* lights, const ue_wrap::FVector& at) {
    void* const getFn = R::FindDispatchFunctionCached(R::ClassOf(lights), L"getData");
    void* const loadFn = R::FindDispatchFunctionCached(R::ClassOf(lights), L"loadData");
    SR::SaveRecord rec;
    if (!getFn || !loadFn || !SR::CaptureRecordVia(lights, getFn, rec)) return false;
    rec.vectors.assign(1, {});
    for (int i = 0; i < kLightPoints; ++i)
        rec.vectors[0].push_back({at.X + 60.f * static_cast<float>(i), at.Y, at.Z + 120.f});
    return SR::ApplyRecordVia(lights, loadFn, rec, SR::ClassLoad::Immediate, CR::AnyFamily());
}

// The spawn goes through its deferred finish, as the game's own puts spawn, which is where the lane takes a piece's birth.
void NoFields(void*, void*) {}

bool Make(Arm arm, const ue_wrap::FVector& at) {
    void* const p = MakeActor(ClassOf(arm), at);
    if (!p) return false;
    if (arm == Arm::Lights && !LayLights(p, at)) return false;
    Piece pc;
    pc.arm = arm;
    pc.ref.Set(p);
    g_pieces.push_back(std::move(pc));
    Fact("made %ls at (%.0f, %.0f, %.0f)", ClassOf(arm), at.X, at.Y, at.Z);
    return true;
}

bool MakePieces() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    std::vector<Arm> arms;
    if (CurrentArm() == Arm::Join) arms.assign(std::begin(kJoinPieces), std::end(kJoinPieces));
    else arms.push_back(CurrentArm() == Arm::Gone ? Arm::Rug : CurrentArm());
    float side = -60.f * static_cast<float>(arms.size() - 1);
    for (const Arm a : arms) {
        const ue_wrap::FVector to{at.X + fwd.X * kAheadCm - fwd.Y * side, at.Y + fwd.Y * kAheadCm + fwd.X * side, at.Z - 60.f};
        side += 120.f;
        if (!Make(a, to)) return false;
    }
    return true;
}

// Every piece has its building row's element id: the lane's drain enrols a piece at its birth while a client is ready, and
// the join's replay enrols the rest.
bool Enrolled() {
    for (Piece& p : g_pieces) {
        void* const a = p.ref.Get();
        if (!a) return false;
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(a);
        if (eid == coop::element::kInvalidId) return false;
        p.eid = static_cast<uint32_t>(eid);
    }
    return true;
}

void SendWords(coop::net::Session& s) {
    for (const Piece& p : g_pieces) {
        const int points = p.arm == Arm::Lights ? LightPoints(p.ref.Get()) : 0;
        DM::Send(s, DM::Tag::kLaid, PieceWord(p.eid, p.arm, points < 0 ? 0u : static_cast<uint32_t>(points)));
        Fact("%ls eid %u (%d points) -- told the client", ClassOf(p.arm), p.eid, points);
    }
    DM::Send(s, DM::Tag::kLaid, kAllSent);
}

}  // namespace

void* MakeActor(const wchar_t* cls, const ue_wrap::FVector& at) {
    const CR::Resolved rc = CR::ResolveClass(cls, CR::AnyFamily(), CR::Load::Immediate);
    return rc.cls ? E::SpawnActor(rc.cls, at, false, &NoFields, nullptr) : nullptr;
}

void HostTick(coop::net::Session& s) {
    switch (g_h) {
    case HSt::Start:
        // The join arm's pieces stand before the client joins; the others wait for its join to end.
        if (CurrentArm() == Arm::Join ? coop::players::Registry::Get().Local() == nullptr : !PeerSaid(kReady)) return;
        if (!MakePieces()) return Invalid("the pieces were not made");
        return Go(HSt::Named);
    case HSt::Named:
        if (!PeerSaid(kReady) || !Enrolled()) {
            if (PeerSaid(kReady)) Late("a piece took no building row");
            return;
        }
        SendWords(s);
        return Go(CurrentArm() == Arm::Gone ? HSt::WaitSeen : HSt::Finished);
    case HSt::WaitSeen: {
        if (!PeerSaid(kSeen)) {
            Late("the client never said it holds the copy");
            return;
        }
        void* const a = g_pieces[0].ref.Get();
        if (!a) return Invalid("the rug left the host's world");
        coop::building_birth::dev::SentHook() = &OnSent;
        E::DestroyActor(a);
        Fact("destroyed the rug eid %u", g_pieces[0].eid);
        return Go(HSt::WaitDestroyOp);
    }
    case HSt::WaitDestroyOp:
        if (g_destroyedEid != g_pieces[0].eid) {
            Late("the lane never sent the rug's destroy");
            return;
        }
        DM::Send(s, DM::Tag::kLaid, kGone);
        Fact("the rug's destroy op went -- told the client");
        return Go(HSt::Finished);
    case HSt::Finished:
        return;
    }
}

}  // namespace coop::dev::building_laid_drill::detail
