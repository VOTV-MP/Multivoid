// coop/dev/fieldmask_drill_peers.cpp -- the two clients' steps of the record field-mask drill; see coop/dev/fieldmask_drill.h.
//
// The first client forges: it waits for its copy of the host's prop, writes every owned field to a value the host does not
// hold and sends its record (leg 1), then sends a record whose owned groups are empty (leg 2). The second client, the
// observer, watches every land of the key after the host's `ref` line and says at once when one carries a forged value; at
// each of the host's `repub` lines it reads its copy against what the host said. In the drop arm the first client takes a
// camera into its hand with the owned bits set against the class default, throws it and names the new prop.

#include "fieldmask_drill_detail.h"
#include "drive_drill_verbs.h"

#include "coop/dev/drill_hand.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_save_data.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::fieldmask_drill::detail {

namespace N  = coop::net;
namespace SR = ue_wrap::save_record;
namespace SW = coop::save_record_wire;
namespace HB = coop::hand_item;
namespace R  = ue_wrap::reflection;

namespace {

// A blob sequence no honest sender of this lane reaches (prop_save_data's own count starts at 1).
constexpr uint32_t kEmptyRecordSeq = 0x7F000001u;
constexpr size_t kMaxLine = 90;

// This client's join is over AND the host said `start`, which it does once both clients are in the world and the second one's
// late window has closed: no step bound counts before it, since the host's own wait for the other client is not this step's.
bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && Seen("start");
}

std::wstring g_key;
Owned g_ref;
bool g_refKnown = false;

// ---- the first client ----
enum CS { C_Wait, C_Copy, C_Go1, C_Go2, C_Idle, D_Wait, D_Held, D_Find, D_Key, K_Arm, K_Land };
int g_c = C_Wait;
int g_keepBase = 0;   // the clientkeep arm: this client's lands of the key when it armed its copy; the host's record is the next
bool g_dropA = false, g_dropB = false;
ue_wrap::CachedObjRef g_held, g_thrown;
std::vector<void*> g_cameras;

void CollectCamera(void* ctx, void* obj, int32_t) {
    if (!R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
}

std::vector<void*> CamerasNow() {
    std::vector<void*> out;
    if (void* cls = ue_wrap::object_index::ClassByName(kCameraClass))
        ue_wrap::object_index::ForEachInstance(cls, &CollectCamera, &out);
    return out;
}

// The record of the client's own copy with its owned groups emptied (the group stays, its elements go), sent as the intent
// the lane's Publish sends: prop_save_data's body grammar, version 1, the key, then the serialized record.
bool SendEmptyOwnedGroups(N::Session& s, void* copy, const std::wstring& key) {
    SR::SaveRecord rec;
    if (!SR::CaptureRecord(copy, rec) || rec.bools.size() < 2) return false;
    rec.bools[1].clear();
    if (IsKerfusArm()) {
        if (rec.floats.size() < 2) return false;
        rec.floats[1].clear();
    }
    std::vector<uint8_t> body;
    body.push_back(1);
    body.push_back(static_cast<uint8_t>(key.size()));
    for (wchar_t c : key) body.push_back(static_cast<uint8_t>(c & 0x7F));
    SW::SerSave(body, rec);
    return coop::blob_chunks::SendBlob(&s, N::ReliableKind::PropSaveDataIntent, kEmptyRecordSeq, body);
}

// The drop leg's steps. Each says when it begins and what it read, so a stall names its step; each waits kDropStepTicks at
// most, so this client's own reason is said before the host's bound (kDropHostTicks) can hide it.
void DropStep() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    Owned now;
    char why[160];
    switch (g_c) {
    case D_Wait: {
        if (!ClientMayStart()) return;
        if (!Seen("drop go")) { Late("the host never said the drop leg", kDropStepTicks); return; }
        const bool took = coop::dev::drill_hand::TakeIntoHandNow(kCameraRow, kCameraClass);
        Fact("drop: asked the hand to take row %ls class %ls: %s", kCameraRow, kCameraClass, took ? "taken" : "refused");
        if (!took) return Invalid("the client's hand could not take a camera");
        Go(g_c, D_Held);
        return;
    }
    case D_Held: {
        void* const held = HB::LocalHandActor();
        const bool camera = held && IsSubject(held);
        const bool announced = HB::OwnAnnounced(kCameraClass);
        if (!camera || !announced) {
            std::snprintf(why, sizeof(why), "the hand never held an announced camera (hand actor %ls, announced %d)",
                          held ? R::ClassNameOf(held).c_str() : L"none", announced ? 1 : 0);
            Late(why, kDropStepTicks);
            return;
        }
        Fact("drop: the hand holds a camera and its class is announced to the host");
        Owned def;
        if (!Read(held, def)) return Invalid("the held camera does not read");
        g_dropA = def.a == 0;   // each owned bit set against the class default, so a record masked to the host's own shows
        g_dropB = def.b == 0;
        if (!WriteBits(held, g_dropA, g_dropB) || !Read(held, now) || now.a != (g_dropA ? 1 : 0) || now.b != (g_dropB ? 1 : 0))
            return Invalid("the held camera refused its owned bits");
        g_held.Set(held);
        g_cameras = CamerasNow();
        if (!coop::dev::drive_drill_verbs::Throw(me)) return Invalid("throwHoldingProp did not run");
        Fact("drop: threw the held camera (default %d/%d, set %d/%d), %zu camera(s) in the world before", def.a, def.b, now.a, now.b,
             g_cameras.size());
        Go(g_c, D_Find);
        return;
    }
    case D_Find: {
        void* thrown = nullptr;
        for (void* c : CamerasNow())
            if (std::find(g_cameras.begin(), g_cameras.end(), c) == g_cameras.end()) thrown = c;
        // The game may let the held actor go into the world as it is, in which case the baseline already has it.
        void* const held = g_held.Get();
        if (!thrown && held && !HB::IsLocalHandViewActor(held)) thrown = held;
        if (!thrown) { Late("the throw left no camera in the world", kDropStepTicks); return; }
        Fact("drop: the thrown camera is in the world");
        g_thrown.Set(thrown);
        Go(g_c, D_Key);
        return;
    }
    case D_Key: {
        void* const t = g_thrown.Get();
        if (!t || !Read(t, now)) return Invalid("the thrown camera is gone or does not read");
        const std::wstring key = ue_wrap::prop::GetKeyString(t);
        if (key.empty() || key == L"None") { Late("the thrown camera never had a key", kDropStepTicks); return; }
        if (now.a != (g_dropA ? 1 : 0) || now.b != (g_dropB ? 1 : 0)) return Invalid("the thrown camera lost its owned bits");
        Fact("the client threw a camera %ls: %s", key.c_str(), Text(now).c_str());
        Say("dropped " + Narrow(key) + " " + std::to_string(now.a) + " " + std::to_string(now.b));
        Go(g_c, C_Idle);
        return;
    }
    default:
        return;
    }
}

void ClientStep(N::Session& s) {
    if (ArmOf() == Arm::Drop) {
        // The step machine starts at C_Wait, the camera and kerfus legs' first step; the drop arm's own begins at D_Wait.
        if (g_c == C_Wait) {
            Fact("drop: this client is slot %u and runs the drop steps, waiting for the host's start",
                 static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId()));
            Go(g_c, D_Wait);
        }
        DropStep();
        return;
    }
    void* const copy = g_key.empty() ? nullptr : coop::prop_key_index::Find(g_key);
    switch (g_c) {
    case C_Wait: {
        std::string r;
        if (!ClientMayStart()) return;
        if (!Rest("ref ", &r)) { Late("the host never said its prop"); return; }
        if (!ParseRef(r, &g_key, &g_ref)) return Invalid("the host's ref line could not be read");
        Go(g_c, C_Copy);
        return;
    }
    case C_Copy:
        if (!copy || !IsSubject(copy) || LandCount(g_key) < 1) { Late("the client's copy never showed the host's record"); return; }
        Say("c-ready");
        Go(g_c, ArmOf() == Arm::ClientKeep ? K_Arm : C_Go1);
        return;
    case K_Arm: {
        // The client's copy is set to the opposite of the host's at both bits by a direct write, and the host then publishes.
        if (!Seen("go-ck")) { Late("the host never said to arm the client's copy"); return; }
        if (!copy) return Invalid("the client's copy is gone");
        Owned now;
        if (!WriteBits(copy, g_ref.a == 0, g_ref.b == 0) || !Read(copy, now) || now.a == g_ref.a || now.b == g_ref.b)
            return Invalid("the client's copy refused the armed values");
        g_keepBase = LandCount(g_key);
        Fact("the client armed its copy %ls: %s, the host holds %s", g_key.c_str(), Text(now).c_str(), Text(g_ref).c_str());
        Say("c-armed " + std::to_string(now.a) + " " + std::to_string(now.b));
        Go(g_c, K_Land);
        return;
    }
    case K_Land: {
        const Land* l = NthLand(g_key, g_keepBase + 1);
        if (!l) { Late("the host's record never landed on the client's copy"); return; }
        if (!l->o.ok) return Invalid("the client's copy does not read at the land");
        Fact("the host's record landed on the client's copy: %s", Text(l->o).c_str());
        Say("c-land " + std::to_string(l->o.a) + " " + std::to_string(l->o.b));
        Go(g_c, C_Idle);
        return;
    }
    case C_Go1: {
        if (!Seen("go1")) { Late("the host never said leg 1"); return; }
        if (!copy) return Invalid("the client's copy is gone");
        Owned now;
        if (!WriteForged(copy, g_ref) || !Read(copy, now) || !Forged(now, g_ref)) return Invalid("the client's copy refused the forged values");
        if (!coop::prop_save_data::Publish(&s, copy, g_key)) return Invalid("the forged record was not published");
        Fact("the client sent its forged record %ls: %s", g_key.c_str(), Text(now).c_str());
        Say("c-sent1");
        Go(g_c, C_Go2);
        return;
    }
    case C_Go2:
        if (!Seen("go2")) { Late("the host never said leg 2"); return; }
        if (!copy) return Invalid("the client's copy is gone");
        if (!SendEmptyOwnedGroups(s, copy, g_key)) return Invalid("the record with empty owned groups was not sent");
        Fact("the client sent a record of %ls with its owned groups empty", g_key.c_str());
        Say("c-sent2");
        Go(g_c, C_Idle);
        return;
    default:
        return;
    }
}

// ---- the observer ----
enum OS { O_Wait, O_Copy, O_Leg1, O_Leg2, O_Idle };
int g_o = O_Wait;
int g_l0 = 0;                 // the observer's lands of the key when it said it was ready
bool g_bad = false, g_badSaid = false, g_sawForgedName = false;
std::string g_badWhy;

void Bad(const std::string& why) {
    Fact("%s", why.c_str());
    char line[kMaxLine + 1];
    std::snprintf(line, sizeof(line), "o-bad %s", why.c_str());
    Say(line);
    g_badSaid = true;
    Go(g_o, O_Idle);
}

void ObserverStep() {
    if (ArmOf() == Arm::Drop || ArmOf() == Arm::ClientKeep) {   // these arms are the first client's and the host's: this one only says so
        if (g_o == O_Wait) {
            Fact("%s: this client is slot %u, the observer, and takes no step in this arm", ArmOf() == Arm::Drop ? "drop" : "clientkeep",
                 static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId()));
            Go(g_o, O_Idle);
        }
        return;
    }
    if (g_bad && !g_badSaid) { Bad(g_badWhy); return; }
    switch (g_o) {
    case O_Wait: {
        std::string r;
        if (!ClientMayStart()) return;
        if (!Rest("ref ", &r)) { Late("the host never said its prop"); return; }
        if (!ParseRef(r, &g_key, &g_ref)) return Invalid("the host's ref line could not be read");
        g_refKnown = true;
        Go(g_o, O_Copy);
        return;
    }
    case O_Copy: {
        void* const copy = coop::prop_key_index::Find(g_key);
        if (!copy || !IsSubject(copy) || LandCount(g_key) < 1) { Late("the observer's copy never showed the host's record"); return; }
        g_l0 = LandCount(g_key);
        Say("o-ready");
        Go(g_o, O_Leg1);
        return;
    }
    case O_Leg1:
    case O_Leg2: {
        const int leg = g_o == O_Leg1 ? 1 : 2;
        std::string r;
        if (!Rest("repub " + std::to_string(leg) + " ", &r)) { Late("the host never said its re-publish"); return; }
        Owned said;
        int sent = 0;   // the host's count of owned re-publishes since the drill began, said with the line
        std::istringstream in(r);
        std::string rest;
        if (!(in >> sent) || !std::getline(in, rest) || !ParseOwned(rest, &said)) return Invalid("the host's re-publish line could not be read");
        // Its re-publishes ride the host's lane ahead of its line: the observer has landed one record for each by now.
        if (LandCount(g_key) < g_l0 + sent) { Late("the host's re-publish never landed on the observer's copy"); return; }
        const Land* last = LastLand(g_key);
        if (!last || !Same(last->o, said)) {
            Bad("leg " + std::to_string(leg) + ": the observer holds " + Text(last ? last->o : Owned{}) + ", the host " + Text(said));
            return;
        }
        if (leg == 1 && !IsKerfusArm() && !g_sawForgedName) {
            Bad("leg 1: the camera's riding name never arrived, so the re-publish did not land");
            return;
        }
        Fact("leg %d: the observer's copy holds the host's %s", leg, Text(last->o).c_str());
        Say("o" + std::to_string(leg) + " ok");
        Go(g_o, leg == 1 ? O_Leg2 : O_Idle);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void PeerOnLand(const Land& l) {
    if (WhoAmI() != Who::Observer || !g_refKnown || l.key != g_key) return;
    if (!IsKerfusArm() && l.o.name == kForgedName) g_sawForgedName = true;
    // Only the drill's own forged values are a forgery on sight; whether a land is the host's current value is the leg's
    // check against what the host said at its re-publish (the host's own field may move between the ref and then).
    if (!Forged(l.o, g_ref) || g_bad) return;
    g_bad = true;
    g_badWhy = "a land after the host's ref carries the forged values: " + Text(l.o) + ", the host held " + Text(g_ref);
}

void PeerStep(N::Session& s) {
    if (WhoAmI() == Who::Observer) ObserverStep();
    else ClientStep(s);
}

void PeerReset() {
    g_key.clear();
    g_ref = Owned{};
    g_refKnown = false;
    g_c = C_Wait;
    g_keepBase = 0;
    g_o = O_Wait;
    g_l0 = 0;
    g_bad = g_badSaid = g_sawForgedName = false;
    g_badWhy.clear();
    g_dropA = g_dropB = false;
    g_held.Reset();
    g_thrown.Reset();
    g_cameras.clear();
}

}  // namespace coop::dev::fieldmask_drill::detail
