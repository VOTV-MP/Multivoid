// coop/dev/photo_tape_drill_host.cpp -- the host's steps of the photo/tape drill: it drops the bottle or the camera, says
// what the clients read, watches its lanes' counts for the judged asks, makes its own repair and print, and says PASS. See
// coop/dev/photo_tape_drill.h. The log, chat and verdict are photo_tape_drill.cpp.

#include "photo_tape_drill_detail.h"

#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/photo_sync.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/tape_sync.h"
#include "coop/save/join_window_baseline.h"
#include "coop/save/save_transfer.h"

#include "ue_wrap/actors/photo_store.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <string>

namespace coop::dev::photo_tape_drill::detail {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace CR = ue_wrap::class_resolve;
namespace TS = coop::tape_sync::dev;
namespace PH = coop::photo_sync::dev;

namespace {

enum class HS {
    Start, WaitEid, WaitReady, WaitJudged, WaitOk1, WaitDiverged, WaitOwnHand, WaitOwn, WaitOk2,  // tape, tape-forged
    WaitRefused, WaitFiled, WaitOks,                                                              // photo
    WaitForged,                                                                                   // photo-forged
    WaitTaken, WaitPrint, WaitJoiner, WaitJoinOk                                                           // photo-join
};
HS g_h = HS::Start;
uint32_t g_eid = 0;           // the bottle or the camera dropped
void* g_spawned = nullptr;
float g_full = 0.f, g_half = 0.f;
TS::Counts g_tape;            // the tape lane's counts at the step's start
PH::Counts g_photo;           // and the photo lane's
int32_t g_physBefore = 0;

void HGo(HS s) {
    g_h = s;
    Go();
}

bool SlotSettled(coop::net::Session& s, int slot) {
    return s.IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) &&
           !coop::join_window_baseline::IsLateWindowOpen(slot);
}

// A prop of `cls` dropped before the host's player, or `up` metres above it, frozen there (no physics: it stays).
void* Drop(const wchar_t* cls, bool up) {
    void* const me = coop::players::Registry::Get().Local();
    const CR::Resolved rc = CR::ResolveClass(cls, CR::AnyFamily(), CR::Load::Immediate);
    ue_wrap::FVector at{};
    if (!me || !rc.cls || !E::TryGetActorLocation(me, at)) return nullptr;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    const ue_wrap::FVector to = up ? ue_wrap::FVector{at.X, at.Y, at.Z + kFarUpCm}
                                   : ue_wrap::FVector{at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z};
    void* const a = E::SpawnActor(rc.cls, to);
    if (a && up) ue_wrap::prop::CallSetPropProps(a, false, true, false, false);
    Fact("dropped %ls %s (ok %d)", cls, up ? "20 m above the host, frozen" : "before the host", a ? 1 : 0);
    return a;
}

// The tape arms: the bottle dropped, at half once it holds an element id.
void TapeDropped() {
    g_eid = EidOf(g_spawned);
    if (!g_eid) {
        Late("the dropped bottle never took an element id");
        return;
    }
    g_full = Health(g_spawned);
    if (g_full <= 1.f) {  // its physics impact component is set up by the prop's own init, a tick or more after its birth
        Late("the bottle's health never read");
        return;
    }
    g_half = g_full * 0.5f;
    SetHealth(g_spawned, g_half);
    char buf[96];
    std::snprintf(buf, sizeof(buf), "t %u %.2f %.2f", g_eid, g_half, g_full);
    Say(buf);
    Fact("bottle eid=%u at %.1f of %.1f: said %s", g_eid, g_half, g_full, buf);
    HGo(HS::WaitReady);
}

// The judged ask: the tape lane's mended or refused count moved.
void TapeJudged(bool forged) {
    const TS::Counts c = TS::Read();
    if (c.mended > g_tape.mended) {
        if (forged) return Fail("the host mended a bottle 20 m from the sender (now %.1f)", Health(g_spawned));
        if (!Near(Health(g_spawned), g_full)) return Fail("the host counted a repair, its bottle reads %.1f", Health(g_spawned));
        Say("m1");
        Fact("slot 1's repair mended the host's bottle to %.1f", g_full);
        HGo(HS::WaitOk1);
        return;
    }
    if (c.refused > g_tape.refused) {
        if (!forged) return Fail("the host refused slot 1's repair (reason %u)", static_cast<unsigned>(c.lastWhy));
        if (c.lastWhy != coop::tape_sync::dev::kWhyOutOfReach || c.lastRefusedProp != g_eid)
            return Invalid("the forged ask was refused for another reason than its reach");
        if (!Near(Health(g_spawned), g_half)) return Fail("the refused ask left the host's bottle at %.1f", Health(g_spawned));
        Say("r1");
        Fact("the forged ask was refused out of reach; the bottle stays at %.1f", g_half);
        HGo(HS::WaitOk1);
        return;
    }
    Late("the host never judged slot 1's tape ask");
}

void TapeOwnRepair() {
    void* const hand = coop::hand_item::LocalHandActor();
    if (!hand || !R::NameEquals(R::NameOf(R::ClassOf(hand)), kTapeCls)) {
        Late("the host's hand never held the tape");
        return;
    }
    static R::InstanceOffset s_prop(L"prop");
    const int32_t off = s_prop.Of(hand);
    if (off < 0) return Invalid("the tape's prop does not resolve");
    *reinterpret_cast<void**>(static_cast<char*>(hand) + off) = g_spawned;
    g_tape = TS::Read();
    if (!Click(hand)) return Invalid("the host's tape click did not run");
    if (TS::Read().ownMended == g_tape.ownMended) return Fail("the host's own repair was not sent on (bottle %.1f)", Health(g_spawned));
    Say("m2");
    Fact("the host's own tape mended its bottle to %.1f", Health(g_spawned));
    HGo(HS::WaitOk2);
}

void TapeStep(coop::net::Session& s) {
    const bool forged = ArmOf() == Arm::TapeForged;
    switch (g_h) {
    case HS::WaitEid:
        return TapeDropped();
    case HS::WaitReady:
        if (!Seen("c1-ready") || (!forged && !Seen("c2-ready"))) {
            Late("the clients never said they were ready", kWalkBoundMs);
            return;
        }
        g_tape = TS::Read();
        Say("go1");
        HGo(HS::WaitJudged);
        return;
    case HS::WaitJudged:
        return TapeJudged(forged);
    case HS::WaitOk1:
        if (!Seen("c1-ok1") || (!forged && !Seen("c2-ok1"))) {
            Late("the clients never read the first repair");
            return;
        }
        if (forged) return Pass("the forged ask from 20 m was refused, the host's bottle stayed at half, the asker's copy was put back");
        SetHealth(g_spawned, g_half);
        Say("d2");
        HGo(HS::WaitDiverged);
        return;
    case HS::WaitDiverged:
        if (!Seen("c1-d2") || !Seen("c2-d2")) {
            Late("the clients never set their copies to half");
            return;
        }
        if (!coop::dev::drill_hand::TakeIntoHandNow(kTapeRow, kTapeCls)) return Invalid("the host could not take a tape into its hand");
        HGo(HS::WaitOwnHand);
        return;
    case HS::WaitOwnHand:
        return TapeOwnRepair();
    case HS::WaitOk2:
        if (!Seen("c1-ok2") || !Seen("c2-ok2")) {
            Late("the clients never read the host's own repair");
            return;
        }
        coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        return Pass("slot 1's asked repair and the host's own each mended the host's bottle, and both clients' copies took it");
    default:
        (void)s;
        return;
    }
}

void PhotoStep(coop::net::Session& s) {
    const PH::Counts c = PH::Read();
    switch (g_h) {
    case HS::WaitEid:
        g_eid = EidOf(g_spawned);
        if (!g_eid) {
            Late("the dropped camera never took an element id");
            return;
        }
        g_photo = c;
        Say("p " + std::to_string(g_eid));
        HGo(HS::WaitRefused);
        return;
    case HS::WaitRefused:
        if (c.granted > g_photo.granted) return Fail("the host granted a print to a hand with no printer camera");
        if (c.refused == g_photo.refused) {
            Late("the host never judged the first print");
            return;
        }
        if (c.lastWhy != coop::photo_sync::dev::kWhyNotHeld) return Invalid("the first print was refused for another reason");
        Fact("the empty hand's print was refused");
        g_photo = c;
        HGo(HS::WaitFiled);
        return;
    case HS::WaitFiled: {
        if (c.filed == g_photo.filed) {
            Late("the host never filed slot 1's print", kWalkBoundMs);
            return;
        }
        if (c.lastFiledSlot != 1) return Fail("the print filed was slot %u's", static_cast<unsigned>(c.lastFiledSlot));
        char buf[64];
        std::snprintf(buf, sizeof(buf), "f %d %u", c.lastFiled, PictureHash(true, c.lastFiled));
        Say(buf);
        Fact("slot 1's print filed: said %s", buf);
        HGo(HS::WaitOks);
        return;
    }
    case HS::WaitOks:
        if (!Seen("c1-ok") || !Seen("c2-ok")) {
            Late("the clients never read the filed print");
            return;
        }
        return Pass("the empty hand's print was refused with its paper kept, the granted one filed for slot 1, pocketed there, "
                    "and slot 2 holds the same picture");
    case HS::WaitForged:
        if (c.filed > g_photo.filed) return Fail("the host filed a capture it never granted, as photo %d", c.lastFiled);
        if (c.unasked == g_photo.unasked) {
            Late("the forged capture never reached the host's lane");
            return;
        }
        return Pass("a capture the host never granted was dropped, nothing filed");
    default:
        (void)s;
        return;
    }
}

// The join arm: slot 1 prints inside slot 2's join, after the host took the world it streams and before its world-ready,
// so the joiner's streamed world lacks the picture and only the lane's join replay carries it. Slot 1's print is the
// lane's granted one, whose capture is read once in the gallery; the host's own print would race its own capture in the
// frame the world's capture stalls (the game prints the gallery's last entry 0.2 s on, whatever has landed).
void JoinStep(coop::net::Session& s) {
    const PH::Counts c = PH::Read();
    switch (g_h) {
    case HS::WaitTaken:
        if (!Seen("c1-staged")) {
            Late("slot 1 never staged its print");
            return;
        }
        if (!coop::save_transfer::WorldTakenFor(2)) {
            Late("slot 2's world was never taken", kJoinBoundMs);
            return;
        }
        if (s.IsSlotWorldReady(2)) return Invalid("slot 2 was world-ready before slot 1 could print inside its join");
        g_photo = c;
        Say("print");
        Fact("slot 2's world is taken: slot 1 prints");
        HGo(HS::WaitPrint);
        return;
    case HS::WaitPrint:
        if (c.filed == g_photo.filed) {
            Late("slot 1's print inside the join was never filed");
            return;
        }
        if (c.lastFiledSlot != 1) return Fail("the print filed was slot %u's", static_cast<unsigned>(c.lastFiledSlot));
        if (s.IsSlotWorldReady(2)) return Invalid("slot 1's print was filed after slot 2's world-ready");
        g_physBefore = c.lastFiled;
        Fact("slot 1's print is photo %d, filed inside slot 2's join", g_physBefore);
        HGo(HS::WaitJoiner);
        return;
    case HS::WaitJoiner: {
        if (!SlotSettled(s, 2)) {
            Late("slot 2 never joined", kJoinBoundMs);
            return;
        }
        char buf[64];
        std::snprintf(buf, sizeof(buf), "j %d %u", g_physBefore, PictureHash(true, g_physBefore));
        Say(buf);
        HGo(HS::WaitJoinOk);
        return;
    }
    case HS::WaitJoinOk:
        if (!Seen("c2-ok")) {
            Late("the joiner never read the picture");
            return;
        }
        return Pass("a picture filed inside slot 2's join, after its world was taken, is the joiner's at its index");
    default:
        return;
    }
}

void HostStart(coop::net::Session& s) {
    const Arm arm = ArmOf();
    if (!SlotSettled(s, 1)) {
        Late("slot 1 never joined", kJoinBoundMs);
        return;
    }
    if (arm == Arm::PhotoJoin) {
        if (s.IsSlotConnected(2)) return Invalid("slot 2 was already in when slot 1's print was to be staged");
        Say("stage");
        HGo(HS::WaitTaken);
        return;
    }
    if (arm != Arm::TapeForged && arm != Arm::PhotoForged && !SlotSettled(s, 2)) {
        Late("slot 2 never joined", kJoinBoundMs);
        return;
    }
    g_photo = PH::Read();
    if (arm == Arm::PhotoForged) {
        Say("go");
        HGo(HS::WaitForged);
        return;
    }
    g_spawned = Drop(arm == Arm::Photo ? kCamCls : kBottleCls, arm == Arm::TapeForged);
    if (!g_spawned) return Invalid("the host's drop did not spawn");
    HGo(HS::WaitEid);
}

}  // namespace

void HostStep(coop::net::Session& s) {
    if (g_h != HS::Start && PeerFailed()) {
        Fact("a client said FAIL: the host's steps end");
        return;
    }
    if (g_h == HS::Start) return HostStart(s);
    switch (ArmOf()) {
    case Arm::Tape:
    case Arm::TapeForged:
        return TapeStep(s);
    case Arm::Photo:
    case Arm::PhotoForged:
        return PhotoStep(s);
    case Arm::PhotoJoin:
        return JoinStep(s);
    default:
        return;
    }
}

void ResetHost() {
    g_h = HS::Start;
    g_eid = 0;
    g_spawned = nullptr;
    g_full = g_half = 0.f;
    g_physBefore = 0;
}

}  // namespace coop::dev::photo_tape_drill::detail
