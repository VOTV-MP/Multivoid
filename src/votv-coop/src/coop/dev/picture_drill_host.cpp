// coop/dev/picture_drill_host.cpp -- the host's steps of the picture drill: its picture files (picture_drill_fixtures.cpp), the pieces
// spawned in front of its player (or 25 m behind it, the forged arm's) and painted with them, its names, and the judgements of a
// client's ask at the lane's own counts. See coop/dev/picture_drill.h.

#include "picture_drill_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/object_content/kinds/custom_picture_dev.h"
#include "coop/object_content/kinds/custom_picture_names.h"
#include "coop/props/prop_save_data.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <string>
#include <vector>

namespace coop::dev::picture_drill::detail {

namespace DM  = coop::dev::drill_marker;
namespace CP  = coop::object_content::custom_picture;
namespace CPD = coop::object_content::custom_picture::dev;
namespace CR  = ue_wrap::class_resolve;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;

namespace {

enum class HSt { Begin, FixtureWatch, FixtureImport, WaitReady, Spawned, Painted, JoinWait, WaitPick, WaitServe, WaitForge, WaitForgeServe, WaitRecord, Finished };
HSt g_h = HSt::Begin;
uint64_t g_stepAt = 0;
CP::Counts g_base;
uint32_t g_republishBase = 0;  // the record arm: the host's re-publishes of a kept record before the forged one
uint32_t g_importBase = 0;     // the fixtures' import: the POSTs before the call

struct Piece {
    Arm arm = Arm::Off;
    ue_wrap::CachedObjRef ref;
    uint32_t eid = 0;
};
std::vector<Piece> g_pieces;

void Go(HSt s) {
    g_h = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

uint8_t ListByte() { return static_cast<uint8_t>(ListOfArm(CurrentArm())); }

// A custom piece: its `custom` flag set before its begin play, where it has one.
void SetCustom(void*, void* actor) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (R::FindBoolProperty(R::ClassOf(actor), L"custom", off, mask) && off >= 0) *(static_cast<uint8_t*>(actor) + off) |= mask;
}

void* Spawn(const PieceKind& k, const ue_wrap::FVector& at) {
    const CR::Resolved rc = CR::ResolveClass(k.cls, CR::AnyFamily(), CR::Load::Immediate);
    return rc.cls ? E::SpawnActor(rc.cls, at, false, &SetCustom, nullptr) : nullptr;
}

// The pieces of the arm, `dist` cm along the host player's facing, side by side.
bool SpawnPieces(float dist) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    std::vector<Arm> arms;
    const Arm cur = CurrentArm();
    if (cur == Arm::Join) arms.assign(std::begin(kJoinPieces), std::end(kJoinPieces));
    else if (IsPickArm()) arms = {cur, cur};
    else arms.push_back(cur == Arm::Forged || cur == Arm::Record || cur == Arm::Ownpick ? Arm::Frame : cur);
    float side = -60.f * static_cast<float>(arms.size() - 1);
    for (const Arm a : arms) {
        const ue_wrap::FVector to{at.X + fwd.X * dist - fwd.Y * side, at.Y + fwd.Y * dist + fwd.X * side,
                                  at.Z};
        side += 120.f;
        void* const p = Spawn(KindOf(a), to);
        if (!p) return false;
        Piece pc;
        pc.arm = a;
        pc.ref.Set(p);
        g_pieces.push_back(std::move(pc));
        Fact("spawned %ls at (%.0f, %.0f, %.0f)", KindOf(a).cls, to.X, to.Y, to.Z);
    }
    return true;
}

// Every piece has its element id. The host's own pick on each, in the arms that name them first.
bool PiecesNamed() {
    for (Piece& p : g_pieces) {
        void* const a = p.ref.Get();
        if (!a) return false;
        if (!p.eid) p.eid = EidOf(a);
        if (!p.eid) return false;
    }
    return true;
}

// The first `count` pieces' words (their element ids and the hash of the names they hold), in order.
void SendWords(coop::net::Session& s, size_t count) {
    for (size_t i = 0; i < count && i < g_pieces.size(); ++i) {
        const Piece& p = g_pieces[i];
        std::wstring name;
        ReadName(p.ref.Get(), name);
        DM::Send(s, DM::Tag::kPicture, PieceWord(p.eid, name));
        Fact("%ls eid %u holds '%ls' -- told the client", KindOf(p.arm).cls, p.eid, name.c_str());
    }
}

}  // namespace

void HostTick(coop::net::Session& s) {
    switch (g_h) {
    case HSt::Begin:
        if (!IsPickArm()) return Go(HSt::WaitReady);
        // The host's world is up and settled before its gamemode is asked to import.
        if (!coop::players::Registry::Get().Local() || !coop::host_world_settle::Settled()) return;
        fixture::ArmWatch();
        return Go(HSt::FixtureWatch);
    case HSt::FixtureWatch:
        if (!fixture::WatchReady()) {
            Late("the watch on importAssets never settled", kBoundMs);
            return;
        }
        if (!fixture::Write({ListOfArm(CurrentArm())})) return Invalid("the picture files could not be written");
        g_importBase = fixture::Posts();
        if (!fixture::Import()) return Invalid("the game's importAssets did not run");
        return Go(HSt::FixtureImport);
    case HSt::FixtureImport:
        // The call is synchronous: the POST is in the count by this tick.
        if (fixture::Posts() == g_importBase) {
            Late("importAssets never posted", kBoundMs);
            return;
        }
        for (int n = 0; n < fixture::kPerList; ++n)
            if (!fixture::Listed(ListOfArm(CurrentArm()), n)) return Invalid("the game's list does not hold picture %d after the import", n);
        Fact("the game imported the drill's %d pictures into list %u", fixture::kPerList, static_cast<unsigned>(ListByte()));
        return Go(HSt::WaitReady);
    case HSt::WaitReady:
        // The join arm's pieces stand and are named before the client joins; the others wait for its join to end.
        if (CurrentArm() == Arm::Join ? coop::players::Registry::Get().Local() == nullptr : !PeerSaid(kReady)) return;
        if (!SpawnPieces(CurrentArm() == Arm::Forged ? -kForgedAwayCm : kSpawnAheadCm)) return Invalid("the pieces did not spawn");
        Go(HSt::Spawned);
        return;
    case HSt::Spawned:
        if (!PiecesNamed()) {
            Late("a spawned piece took no element id", kBoundMs);
            return;
        }
        if (IsPickArm()) {
            for (size_t i = 0; i < g_pieces.size(); ++i)
                if (!CallPick(g_pieces[i].ref.Get(), fixture::Name(static_cast<int>(i)))) return Invalid("the host's own pick did not run");
            return Go(HSt::Painted);
        }
        if (CurrentArm() == Arm::Ownpick) {
            SendWords(s, 1);
            return Go(HSt::Finished);
        }
        if (CurrentArm() == Arm::Join || CurrentArm() == Arm::Forged || CurrentArm() == Arm::Record)
            for (const Piece& p : g_pieces)
                if (!CallPick(p.ref.Get(), KindOf(p.arm).host)) return Invalid("the host's own pick did not run");
        if (CurrentArm() == Arm::Join) return Go(HSt::JoinWait);
        SendWords(s, g_pieces.size());
        g_base = CP::Read();
        g_republishBase = coop::prop_save_data::dev::RepublishedOwn();
        return Go(CurrentArm() == Arm::Forged ? HSt::WaitForge : CurrentArm() == Arm::Record ? HSt::WaitRecord : HSt::WaitPick);
    case HSt::Painted:
        // Both pictures are encoded and announced: the client's table can hold them before it is told which piece to pick on.
        for (size_t i = 0; i < g_pieces.size(); ++i)
            if (!CPD::Announced(ListByte(), fixture::Name(static_cast<int>(i)))) {
                Late("a picture the host painted was never announced", kBoundMs);
                return;
            }
        SendWords(s, 1);
        g_base = CP::Read();
        return Go(HSt::WaitPick);
    case HSt::JoinWait:
        if (!PeerSaid(kReady)) return;  // the joiner's snapshot is applied by its ready word: no bound, the join is the rig's
        SendWords(s, g_pieces.size());
        DM::Send(s, DM::Tag::kPicture, kAllSent);
        return Go(HSt::Finished);
    case HSt::WaitPick:
        if (!PeerSaid(kPicked)) {
            Late("the client's pick word never came", kWalkBoundMs);
            return;
        }
        // The ask goes before the word on the one ordered stream: none taken off the wire by now was never sent.
        if (CP::Read().received == g_base.received) return Fail("the pick never reached the host (no ask before the client's word)");
        return Go(HSt::WaitServe);
    case HSt::WaitServe: {
        const CP::Counts c = CP::Read();
        if (c.refused > g_base.refused) return Fail("the host refused the client's pick (%u refusal(s))", c.refused - g_base.refused);
        if (c.taken == g_base.taken) {
            Late("the client's ask was never served", kBoundMs);
            return;
        }
        std::wstring name;
        ReadName(g_pieces[0].ref.Get(), name);
        if (name != fixture::Name(1)) return Fail("the host's piece holds '%ls', not the picked picture", name.c_str());
        SendWords(s, 1);
        return Go(HSt::Finished);
    }
    case HSt::WaitForge:
        if (!PeerSaid(kForged)) {
            Late("the client's forged word never came", kBoundMs);
            return;
        }
        if (CP::Read().received == g_base.received) return Invalid("the forged ask never reached the host");
        return Go(HSt::WaitForgeServe);
    case HSt::WaitForgeServe: {
        const CP::Counts c = CP::Read();
        std::wstring name;
        ReadName(g_pieces[0].ref.Get(), name);
        if (c.taken > g_base.taken) return Fail("a forged out-of-reach pick landed: the host's frame holds '%ls'", name.c_str());
        if (c.refused == g_base.refused) {
            Late("the forged ask was never served", kBoundMs);
            return;
        }
        if (name != KindOf(Arm::Frame).host) return Fail("the host's frame holds '%ls' after the refusal", name.c_str());
        Fact("the forged ask was refused and answered; the frame keeps '%ls'", name.c_str());
        SendWords(s, g_pieces.size());
        return Go(HSt::Finished);
    }
    case HSt::WaitRecord: {
        // The forged record went before the client's word on the one ordered stream: it has landed, and the field keep has
        // re-published the host's own record if it took it.
        if (!PeerSaid(kForged)) {
            Late("the client's forged record word never came", kBoundMs);
            return;
        }
        std::wstring name;
        ReadName(g_pieces[0].ref.Get(), name);
        const uint32_t kept = coop::prop_save_data::dev::RepublishedOwn() - g_republishBase;
        Fact("the forged record landed: the host's frame holds '%ls', %u kept record(s) re-published", name.c_str(), kept);
        if (name != KindOf(Arm::Frame).host) return Fail("a client's forged record wrote the frame's picture: it holds '%ls'", name.c_str());
        if (kept < 1) return Invalid("no forged record reached the field keep (see the host's record lane lines)");
        SendWords(s, g_pieces.size());
        return Go(HSt::Finished);
    }
    case HSt::Finished:
        return;
    }
}

void HostOnDisconnect() { fixture::End(); }

}  // namespace coop::dev::picture_drill::detail
