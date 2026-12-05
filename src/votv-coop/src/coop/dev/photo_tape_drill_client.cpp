// coop/dev/photo_tape_drill_client.cpp -- the clients' steps of the photo/tape drill: slot 1 walks to the host's bottle,
// clicks with the tape or the camera in its hand, or forges the lane's message, and reads its copies at the host's lines;
// slot 2 reads its copies and pictures. See coop/dev/photo_tape_drill.h. The log, chat and verdict are photo_tape_drill.cpp.

#include "photo_tape_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/photo_sync.h"
#include "coop/props/tape_sync.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/photo_store.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::photo_tape_drill::detail {

namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace HB = coop::hand_item;
namespace TS = coop::tape_sync::dev;
namespace PH = coop::photo_sync::dev;

namespace {

enum class CS {
    WaitReady, WaitLine, Walk, WaitHand, WaitGo, WaitAsked, WaitM1, WaitD2, WaitM2, WaitR1,  // the tape arms
    WaitRefused, WaitReload, WaitCamHand, WaitPrinted, WaitFiled,                                       // photo
};
CS g_c = CS::WaitReady;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_eid = 0;
float g_half = 0.f, g_full = 0.f;
TS::Counts g_tape;
PH::Counts g_photo;
int32_t g_gallery = -1;  // the gallery's length at the hand camera's click: its capture's index

void CGo(CS s) {
    g_c = s;
    Go();
}

int Slot() { return coop::players::Registry::Get().LocalPeerId(); }

bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

bool HandIs(const wchar_t* cls) {
    void* const hand = HB::LocalHandActor();
    return hand && R::NameEquals(R::NameOf(R::ClassOf(hand)), cls) && HB::OwnAnnounced(cls);
}

// The copy of the bottle against `want`: true when it reads it; else FAIL said.
bool CopyReads(float want, const char* what) {
    const float h = Health(PropOf(g_eid));
    if (Near(h, want)) return true;
    Fail("%s: the copy of the bottle reads %.1f, the host's %.1f", what, h, want);
    return false;
}

// "t <eid> <half> <full>", the bottle's copy bound here.
bool TapeLine() {
    std::string rest;
    double v[3];
    if (!Rest("t ", &rest)) {
        Late("the host never named the bottle", kJoinBoundMs);
        return false;
    }
    if (!Numbers(rest, v, 3)) {
        Invalid("the host's bottle line could not be read");
        return false;
    }
    g_eid = static_cast<uint32_t>(v[0]);
    g_half = static_cast<float>(v[1]);
    g_full = static_cast<float>(v[2]);
    if (!PropOf(g_eid)) {
        Late("the host's bottle never reached this client");
        return false;
    }
    return true;
}

void TapeSlot1(coop::net::Session& s) {
    const bool forged = ArmOf() == Arm::TapeForged;
    void* const me = coop::players::Registry::Get().Local();
    switch (g_c) {
    case CS::WaitLine: {
        if (!TapeLine()) return;
        SetHealth(PropOf(g_eid), forged ? g_full : g_half);  // the copy diverged: what the host's answer must set back
        if (forged) {
            if (!coop::dev::drill_hand::TakeIntoHandNow(kTapeRow, kTapeCls)) return Invalid("a tape could not be taken into the hand");
            CGo(CS::WaitHand);
            return;
        }
        ue_wrap::FVector at{}, from{};
        if (!E::TryGetActorLocation(PropOf(g_eid), at) || !E::TryGetActorLocation(me, from)) return Invalid("the bottle's or the player's place is unread");
        if (!coop::director::RouteInLegs(me, from, at, kStandCm)) return Invalid("no NavMesh route reaches the bottle");
        g_walk = coop::director::StartBackgroundWalk(at, kStandCm, kWalkDeadlineS);
        if (!g_walk) return Invalid("the walk to the bottle did not start");
        Fact("walking to the bottle eid=%u by the director", g_eid);
        CGo(CS::Walk);
        return;
    }
    case CS::Walk: {
        const int st = g_walk ? g_walk->state.load() : 2;
        if (st == 0) {
            Late("the walk to the bottle never ended", kWalkBoundMs);
            return;
        }
        if (st == 2) return Invalid("the walk to the bottle did not arrive");
        if (!coop::dev::drill_hand::TakeIntoHandNow(kTapeRow, kTapeCls)) return Invalid("a tape could not be taken into the hand");
        CGo(CS::WaitHand);
        return;
    }
    case CS::WaitHand:
        if (!HandIs(kTapeCls)) {
            Late("the hand's tape was never announced (is office_tape the tape's row?)");
            return;
        }
        Say("c1-ready");
        CGo(CS::WaitGo);
        return;
    case CS::WaitGo: {
        if (!Seen("go1")) {
            Late("the host never said go");
            return;
        }
        g_tape = TS::Read();
        if (forged) {
            N::TapeAskPayload p{};
            p.prop = g_eid;
            p.seq = 0x7F00;
            if (!s.SendReliable(N::ReliableKind::TapeAsk, &p, sizeof(p))) return Invalid("the forged ask was not sent");
            Fact("a TapeAsk for the bottle 20 m up sent, its copy at %.1f", Health(PropOf(g_eid)));
            CGo(CS::WaitR1);
            return;
        }
        void* const hand = HB::LocalHandActor();
        static R::InstanceOffset s_prop(L"prop");
        const int32_t off = hand ? s_prop.Of(hand) : -1;
        if (off < 0) return Invalid("the hand's tape has no prop field");
        *reinterpret_cast<void**>(static_cast<char*>(hand) + off) = PropOf(g_eid);
        if (!Click(hand)) return Invalid("the tape's click did not run");
        const TS::Counts c = TS::Read();
        if (c.ranLocal > g_tape.ranLocal) return Fail("the tape's click ran on this copy unasked (bottle copy %.1f)", Health(PropOf(g_eid)));
        if (c.asked == g_tape.asked) return Invalid("the tape's click was not asked: the lane's gate is not live here");
        Fact("the click was cancelled and asked");
        CGo(CS::WaitM1);
        return;
    }
    case CS::WaitR1:
        if (!Seen("r1")) {
            Late("the host never said its refusal");
            return;
        }
        if (TS::Read().answered == g_tape.answered) return Fail("the refused ask was never answered");
        if (!CopyReads(g_half, "the refusal's answer")) return;
        Say("c1-ok1");
        return Finish();
    case CS::WaitM1:
        if (!Seen("m1")) {
            Late("the host never said its repair");
            return;
        }
        if (TS::Read().answered == g_tape.answered) return Fail("the host's repair was never answered to the asker");
        if (!CopyReads(g_full, "the asker after the host's repair")) return;
        Say("c1-ok1");
        CGo(CS::WaitD2);
        return;
    default:
        return;
    }
}

// Slot 1 and slot 2 alike: the host's own repair (and for slot 2 the first one too) read on this copy.
void TapeObserver(int slot) {
    const std::string me = "c" + std::to_string(slot) + "-";
    switch (g_c) {
    case CS::WaitLine:
        if (!TapeLine()) return;
        SetHealth(PropOf(g_eid), g_half);
        Say(me + "ready");
        CGo(CS::WaitM1);
        return;
    case CS::WaitM1:
        if (!Seen("m1")) {
            Late("the host never said its repair");
            return;
        }
        if (!CopyReads(g_full, "another client's repair")) return;
        Say(me + "ok1");
        CGo(CS::WaitD2);
        return;
    case CS::WaitD2:
        if (!Seen("d2")) {
            Late("the host never said its second step");
            return;
        }
        SetHealth(PropOf(g_eid), g_half);
        Say(me + "d2");
        CGo(CS::WaitM2);
        return;
    case CS::WaitM2:
        if (!Seen("m2")) {
            Late("the host never said its own repair");
            return;
        }
        if (!CopyReads(g_full, "the host's own repair")) return;
        Say(me + "ok2");
        if (slot == 1) coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        return Finish();
    default:
        return;
    }
}

// A capture the host never granted, as the lane's own op 1 parts carry one: a small run of bytes.
bool SendForgedCapture(coop::net::Session& s) {
    std::vector<uint8_t> pic(2000);
    for (size_t i = 0; i < pic.size(); ++i) pic[i] = static_cast<uint8_t>(i * 7);
    std::vector<uint8_t> blob(16 + pic.size());
    const uint32_t id = 0x4242, cam = 0, total = static_cast<uint32_t>(pic.size());
    blob[0] = 1;
    blob[1] = 0xFF;
    blob[2] = 0;
    blob[3] = 1;
    std::memcpy(blob.data() + 4, &id, 4);
    std::memcpy(blob.data() + 8, &cam, 4);
    std::memcpy(blob.data() + 12, &total, 4);
    std::memcpy(blob.data() + 16, pic.data(), pic.size());
    return coop::blob_chunks::SendBlob(&s, N::ReliableKind::PhotoImage, 0x7F000001u, blob);
}

void PhotoSlot1() {
    const PH::Counts c = PH::Read();
    switch (g_c) {
    case CS::WaitLine: {
        std::string rest;
        if (!Rest("p ", &rest)) {
            Late("the host never named the camera", kJoinBoundMs);
            return;
        }
        g_eid = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
        void* const cam = PropOf(g_eid);
        if (!cam) {
            Late("the host's camera never reached this client");
            return;
        }
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr)) return Invalid("the hand could not be emptied");
        if (!PocketPaper()) return Invalid("the paper did not go into the pocket");
        g_photo = c;
        if (!Click(cam)) return Invalid("the world camera's click did not run");
        Fact("the world camera clicked with an empty hand");
        CGo(CS::WaitAsked);
        return;
    }
    case CS::WaitAsked:  // makePhoto runs two frames after the click
        if (c.ranLocal > g_photo.ranLocal) return Fail("the print ran on this machine unasked");
        if (c.asked == g_photo.asked) {
            Late("the first click never reached makePhoto's gate");
            return;
        }
        CGo(CS::WaitRefused);
        return;
    case CS::WaitRefused:
        if (c.answered == g_photo.answered) {
            Late("the host never answered the first print");
            return;
        }
        if (c.refusedHere == g_photo.refusedHere) return Invalid("the empty hand's print was not refused");
        CGo(CS::WaitReload);
        return;
    case CS::WaitReload: {
        // The game's photo ignores a click inside its 0.5 s reload (the gamemode's protoReload): the next click waits it out.
        static R::InstanceOffset s_gm(L"gamemode");
        void* const cam = PropOf(g_eid);
        const int32_t go = cam ? s_gm.Of(cam) : -1;
        void* const gm = go >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(cam) + go) : nullptr;
        int32_t off = -1;
        uint8_t mask = 0;
        if (!gm || !R::FindBoolProperty(R::ClassOf(gm), L"protoReload", off, mask) || off < 0)
            return Invalid("the gamemode's photo reload does not read");
        if ((*(static_cast<uint8_t*>(gm) + off) & mask) != 0) {
            Late("the gamemode's photo reload never ended");
            return;
        }
        if (!coop::dev::drill_hand::TakeIntoHandNow(kCamRow, kCamCls)) return Invalid("the printer camera could not be taken into the hand");
        CGo(CS::WaitCamHand);
        return;
    }
    case CS::WaitCamHand:
        if (!HandIs(kCamCls)) {
            Late("the hand's printer camera was never announced (is printcam the camera's row?)");
            return;
        }
        g_photo = c;
        g_gallery = ue_wrap::photo_store::Count(false);
        if (!Click(HB::LocalHandActor())) return Invalid("the hand camera's click did not run");
        CGo(CS::WaitPrinted);
        return;
    case CS::WaitPrinted:
        if (c.noPaper > g_photo.noPaper) return Fail("the granted print found no paper: the refused print took it");
        if (c.pocketed == g_photo.pocketed) {
            Late("the print never came back as a pocketed photo");
            return;
        }
        if (c.lastSentIndex != g_gallery) return Fail("the print sent capture %d, the click's is %d", c.lastSentIndex, g_gallery);
        Fact("photo %d pocketed, from capture %d", c.lastPocketIndex, c.lastSentIndex);
        CGo(CS::WaitFiled);
        return;
    case CS::WaitFiled: {
        std::string rest;
        double v[2];
        if (!Rest("f ", &rest)) {
            Late("the host never said its filing");
            return;
        }
        if (!Numbers(rest, v, 2)) return Invalid("the host's filing line could not be read");
        const int32_t idx = static_cast<int32_t>(v[0]);
        const uint32_t hostHash = static_cast<uint32_t>(v[1]), mine = PictureHash(false, c.lastSentIndex);
        if (idx != c.lastPocketIndex) return Fail("the host filed photo %d, this client pocketed %d", idx, c.lastPocketIndex);
        if (hostHash != mine) return Fail("the host's picture %08x is not this client's capture %08x", hostHash, mine);
        if (PictureHash(true, idx) != hostHash) return Fail("this client's picture at %d is not the host's", idx);
        coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        Say("c1-ok");
        return Finish();
    }
    default:
        return;
    }
}

// Slot 2 in the photo arms: the picture the host names, at its index here.
void PictureReader(const char* head) {
    std::string rest;
    double v[2];
    if (!Rest(head, &rest)) {
        Late("the host never named its picture", kJoinBoundMs);
        return;
    }
    if (!Numbers(rest, v, 2)) return Invalid("the host's picture line could not be read");
    const int32_t idx = static_cast<int32_t>(v[0]);
    const uint32_t hostHash = static_cast<uint32_t>(v[1]), here = PictureHash(true, idx);
    if (here != hostHash) return Fail("the picture at %d here is %08x, the host's %08x", idx, here, hostHash);
    Fact("the picture at %d is the host's (%08x)", idx, here);
    Say("c2-ok");
    Finish();
}

// Slot 1 in the join arm: a paper and a printer camera staged, then the print when the host says slot 2's world is taken.
void JoinPrinter() {
    switch (g_c) {
    case CS::WaitLine:
        if (!Seen("stage")) {
            Late("the host never said to stage", kJoinBoundMs);
            return;
        }
        if (!PocketPaper()) return Invalid("the paper did not go into the pocket");
        if (!coop::dev::drill_hand::TakeIntoHandNow(kCamRow, kCamCls)) return Invalid("the printer camera could not be taken into the hand");
        CGo(CS::WaitCamHand);
        return;
    case CS::WaitCamHand:
        if (!HandIs(kCamCls)) {
            Late("the hand's printer camera was never announced");
            return;
        }
        Say("c1-staged");
        CGo(CS::WaitGo);
        return;
    case CS::WaitGo:
        if (!Seen("print")) {
            Late("the host never said to print", kJoinBoundMs);
            return;
        }
        if (!Click(HB::LocalHandActor())) return Invalid("the hand camera's click did not run");
        Fact("printed inside slot 2's join");
        return Finish();
    default:
        return;
    }
}

}  // namespace

void ClientStep(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    if (g_c != CS::WaitReady && PeerFailed()) return;
    const Arm arm = ArmOf();
    const int slot = Slot();
    if (g_c == CS::WaitReady) {
        if (!ClientMayStart()) {
            Late("this client's world never became ready", kJoinBoundMs);
            return;
        }
        Fact("in the host's world as slot %d", slot);
        const bool idle = (slot == 2 && (arm == Arm::TapeForged || arm == Arm::PhotoForged)) ||
                          slot > 2;
        if (idle) return Finish();
        CGo(CS::WaitLine);  // the host's first line waits for slot 2's join too: its bound is a join's
        return;
    }
    switch (arm) {
    case Arm::Tape:
        if (slot == 1 && g_c != CS::WaitD2 && g_c != CS::WaitM2) return TapeSlot1(s);
        return TapeObserver(slot);
    case Arm::TapeForged:
        return TapeSlot1(s);
    case Arm::Photo:
        if (slot == 1) return PhotoSlot1();
        return PictureReader("f ");
    case Arm::PhotoForged:
        if (!Seen("go")) {
            Late("the host never said go", kJoinBoundMs);
            return;
        }
        if (!SendForgedCapture(s)) return Invalid("the forged capture was not sent");
        Fact("a capture the host never granted sent");
        return Finish();
    case Arm::PhotoJoin:
        if (slot == 1) return JoinPrinter();
        return PictureReader("j ");
    default:
        return;
    }
}

void ResetClient() {
    g_c = CS::WaitReady;
    g_walk.reset();
    g_eid = 0;
    g_half = g_full = 0.f;
    g_gallery = -1;
}

}  // namespace coop::dev::photo_tape_drill::detail
