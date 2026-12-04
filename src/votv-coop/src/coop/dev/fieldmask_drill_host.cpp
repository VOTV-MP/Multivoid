// coop/dev/fieldmask_drill_host.cpp -- the host's steps of the record field-mask drill; see coop/dev/fieldmask_drill.h.
//
// camera, kerfus: the host spawns the prop, says its owned values (`ref`), and decides at each land of the first client's
// record: leg 1 the forged record, leg 2 the record with the owned groups empty. A land that left a forged value on the host
// is the FAIL, said at once with no later leg; each leg's re-publish is said (`repub`) for the observer to read, and the
// observer's word decides the other half. drop: the host waits for the dropper's line and reads the land of its record.

#include "fieldmask_drill_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/devices/security_camera.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <string>

namespace coop::dev::fieldmask_drill::detail {

namespace N = coop::net;
using coop::rig_verdict::Outcome;

namespace {

enum HS { H_Start, H_Settle, H_Ready, H_Land1, H_Obs1, H_Land2, H_Obs2, H_Drop, H_Arm, H_KeepLand };
int g_h = H_Start;
ue_wrap::CachedObjRef g_subject;
std::wstring g_key;
Owned g_last;   // the host's own owned fields as of the last tick: what a land must leave them at
Owned g_armed;  // the clientkeep arm: what the client wrote to its own copy before the host's record
int g_base = 0;   // the host's lands of the key when the leg began: the leg's land is the next
int g_restTicks = 0;   // the gun arm: the ticks the gun has stood still
constexpr int kRestTicks = 30;
ue_wrap::FVector g_restAt{};
uint32_t g_n0 = 0;   // the host's owned re-publishes when the drill began: what it says to the observer is the count since
bool g_toggled = false;

bool SlotReady(N::Session& s, uint8_t slot) {
    return s.IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) &&
           !coop::join_window_baseline::IsLateWindowOpen(slot);
}

// The observer says the moment it reads a forged value: that is the verdict, whatever step the host is in.
bool ObserverFailed() {
    std::string why;
    if (!Rest("o-bad ", &why)) return false;
    Verdict(Outcome::Fail, "the second client read the host's re-publish: %s", why.c_str());
    return true;
}

// The leg's land on the host: the owned fields must be what the host held before it, and the camera's riding name must
// have landed (a keep that takes the whole record would drop it too).
bool JudgeLand(const Land& l, int leg) {
    if (!Same(l.o, g_last)) {
        Verdict(Outcome::Fail, "leg %d: the client's record reached the host's owned fields: the host held %s and holds %s",
                leg, Text(g_last).c_str(), Text(l.o).c_str());
        return false;
    }
    if (leg == 1 && !IsKerfusArm() && l.o.name != kForgedName) {
        Verdict(Outcome::Fail, "leg 1: the camera's riding name did not land, the keep took more than the owned fields");
        return false;
    }
    Fact("leg %d: the land left the host's own %s", leg, Text(l.o).c_str());
    return true;
}

void SayRepublish(int leg, uint32_t sent, void* actor) {
    Owned o;
    if (!Read(actor, o)) { Invalid("the host's prop does not read"); return; }
    Say("repub " + std::to_string(leg) + " " + std::to_string(sent) + " " + std::to_string(o.a) + " " + std::to_string(o.b) + " " +
        std::to_string(o.e));
}

// A camera that holds both bits on. A spawned camera holds both off, which is also what a record with its owned group empty
// reads as, so the host's own value would equal the empty record's and its leg could not fail. The bits are set by the
// lane's own host paths (camera_toggle_intent's Execute): the use action for `active`, the light write and upd for `isLight`.
// False until a read shows both on; the toggles run once.
bool CameraBitsOn(void* cam, void* me, const Owned& o) {
    if (o.a && o.b) return true;
    if (g_toggled) return false;
    g_toggled = true;
    if (!o.a) ue_wrap::appliance::CallAction(cam, me, ue_wrap::security_camera::kUseAction);
    if (!o.b && ue_wrap::security_camera::WriteLight(cam, true)) ue_wrap::security_camera::CallUpd(cam);
    return false;
}

// The clientkeep arm's verdict: `land` is what the client's copy read at the land of the host's record. fired is the field
// every peer keeps, so the client's own value must stand; opened is the host-only control of the same class, so it must take
// the host's value, which also shows the record did land. The two are said in that order: a record that landed nothing at all
// leaves fired kept and would otherwise read as a pass.
void JudgeKeep(const Owned& land) {
    if (land.b != g_armed.b) {
        Verdict(Outcome::Fail, "a host record wrote a field owned on every peer: the client's fired was %d, the land left %d (the host holds %d)",
                g_armed.b, land.b, g_last.b);
        return;
    }
    if (land.a != g_last.a) {
        Verdict(Outcome::Fail, "a host-only field did not take the host's value on the client: opened was %d, the land left %d (the host holds %d)",
                g_armed.a, land.a, g_last.a);
        return;
    }
    Verdict(Outcome::Pass, "the client kept its own fired (%d) against the host's record (%d) and took the host's opened (%d)",
            land.b, g_last.b, land.a);
}

void KeepStep(N::Session& s, void* actor) {
    std::string r;
    if (g_h == H_Arm) {
        if (!Rest("c-armed ", &r)) { Late("the client never armed its copy"); return; }
        if (!ParseOwned(r, &g_armed)) return Invalid("the client's armed line could not be read");
        if (!actor || !Read(actor, g_last)) return Invalid("the host's prop does not read");
        if (g_armed.a == g_last.a || g_armed.b == g_last.b) {
            const std::string why = "the client's armed values (" + Text(g_armed) + ") do not differ from the host's (" + Text(g_last) + ") in both fields";
            return Invalid(why.c_str());
        }
        if (!coop::prop_save_data::Publish(&s, actor, g_key)) return Invalid("the host could not publish its record");
        Fact("the host published its record %ls: %s; the client's copy holds %s", g_key.c_str(), Text(g_last).c_str(), Text(g_armed).c_str());
        Say("pub");
        Go(g_h, H_KeepLand);
        return;
    }
    Owned land;
    if (!Rest("c-land ", &r)) { Late("the host's record never landed on the client's copy"); return; }
    if (!ParseOwned(r, &land)) return Invalid("the client's land line could not be read");
    JudgeKeep(land);
}

void DropStep() {
    std::string r;
    if (!Rest("dropped ", &r)) { Late("the client never named the camera it dropped", kDropHostTicks); return; }
    std::wstring key;
    Owned dropped;
    if (!ParseRef(r, &key, &dropped)) { Invalid("the client's drop line could not be read"); return; }
    const int a = dropped.a, b = dropped.b;
    const std::string k = Narrow(key);
    void* const live = coop::prop_key_index::Find(key);
    const Land* l = NthLand(key, 1);
    if (!live || !l) { Late("the dropped camera's record never landed on the host", kDropHostTicks); return; }
    if (!l->o.ok) { Invalid("the host's dropped camera does not read"); return; }
    Fact("the host's copy of the drop %s: %s", k.c_str(), Text(l->o).c_str());
    if (l->o.a != a || l->o.b != b) {
        Verdict(Outcome::Fail, "an honest drop's record was masked: the client dropped active=%d isLight=%d, the host's new camera holds %d/%d",
                a, b, l->o.a, l->o.b);
        return;
    }
    Verdict(Outcome::Pass, "the awaited drop's record landed its owned bits (active=%d isLight=%d) on the host's new camera", a, b);
}

}  // namespace

void HostStep(N::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || (g_h > H_Start && ObserverFailed())) return;
    void* const actor = g_subject.Get();
    switch (g_h) {
    case H_Start:
        if (!SlotReady(s, 1) || !SlotReady(s, 2)) return;
        Say("start");   // the peers' step bounds count from this line
        if (ArmOf() == Arm::Drop) {
            Say("drop go");
            Go(g_h, H_Drop);
            return;
        }
        g_subject.Set(SpawnSubject(me));
        if (!g_subject.Get()) return Invalid("the arm's class did not resolve or the world refused the spawn");
        Go(g_h, H_Settle);
        return;
    case H_Settle: {
        if (!actor) return Invalid("the prop died before the drill began");
        // The gun arm's subject falls from where it is spawned, and its own landing sets `fired` (a hit with an impulse past 2500 and no
        // reload, prop_arirGun.cpp:161-180): the drill reads it once it has come to rest, with both bits cleared, so no later event moves them.
        if (IsGunArm()) {
            ue_wrap::FVector at{};
            if (!ue_wrap::engine::TryGetActorLocation(actor, at)) return Invalid("the host's gun does not read its place");
            const bool still = std::abs(at.X - g_restAt.X) + std::abs(at.Y - g_restAt.Y) + std::abs(at.Z - g_restAt.Z) < 0.5f;
            g_restAt = at;
            g_restTicks = still ? g_restTicks + 1 : 0;
            if (g_restTicks < kRestTicks) { Late("the host's gun never came to rest"); return; }
            WriteBits(actor, false, false);
        }
        g_key = ue_wrap::prop::GetKeyString(actor);
        if (g_key.empty() || g_key == L"None" || coop::prop_key_index::Find(g_key) != actor || !Read(actor, g_last)) {
            Late("the prop never got a key the index names");
            return;
        }
        if (!IsKerfusArm() && !IsGunArm() && !CameraBitsOn(actor, me, g_last)) {
            Late("the host's camera never took active and isLight on");
            return;
        }
        Fact("the host's %s %ls holds %s", IsGunArm() ? "gun" : ArmOf() == Arm::Kerfus ? "kerfus" : "camera", g_key.c_str(), Text(g_last).c_str());
        Say("ref " + RefText(g_key, g_last));
        Go(g_h, H_Ready);
        return;
    }
    case H_Ready:
        if (ArmOf() == Arm::ClientKeep) {   // the second client takes no step in this arm
            if (!Seen("c-ready")) { Late("the client never said its copy holds the prop"); return; }
            Say("go-ck");
            Go(g_h, H_Arm);
            return;
        }
        if (!Seen("c-ready") || !Seen("o-ready")) { Late("the clients never said their copies hold the prop"); return; }
        g_base = LandCount(g_key);
        g_n0 = coop::prop_save_data::dev::RepublishedOwn();
        Say("go1");
        Go(g_h, H_Land1);
        return;
    case H_Land1:
    case H_Land2: {
        const int leg = g_h == H_Land1 ? 1 : 2;
        const Land* l = NthLand(g_key, g_base + 1);
        if (!l) {
            Owned o;
            if (actor && Read(actor, o)) g_last = o;   // the reading a land is compared with is the last one before it
            Late(leg == 1 ? "the first client's forged record never landed on the host" : "the first client's emptied record never landed on the host");
            return;
        }
        if (!JudgeLand(*l, leg)) return;
        // The re-publish follows the land in the same receive: the counter has moved by now.
        const uint32_t sent = coop::prop_save_data::dev::RepublishedOwn() - g_n0;
        if (sent < static_cast<uint32_t>(leg)) {   // decided: the re-publish ran in the land's own call, so it is not coming
            Verdict(Outcome::Fail, "leg %d: the land was not re-published, the host re-published %u time(s)", leg, static_cast<unsigned>(sent));
            return;
        }
        SayRepublish(leg, sent, actor);
        Go(g_h, leg == 1 ? H_Obs1 : H_Obs2);
        return;
    }
    case H_Obs1:
        if (!Seen("o1 ok")) { Late("the second client never read the first re-publish"); return; }
        g_base = LandCount(g_key);
        Say("go2");
        Go(g_h, H_Land2);
        return;
    case H_Obs2:
        if (!Seen("o2 ok")) { Late("the second client never read the second re-publish"); return; }
        Verdict(Outcome::Pass, "the host kept its own %s against a forged record and an emptied one, and its re-publish carried them to the second client",
                IsKerfusArm() ? "active, searching and energy" : "active and isLight");
        return;
    case H_Drop:
        DropStep();
        return;
    case H_Arm:
    case H_KeepLand:
        KeepStep(s, actor);
        return;
    }
}

void HostReset() {
    g_h = H_Start;
    g_subject.Reset();
    g_key.clear();
    g_last = Owned{};
    g_armed = Owned{};
    g_base = 0;
    g_restTicks = 0;
    g_restAt = ue_wrap::FVector{};
    g_n0 = 0;
    g_toggled = false;
}

}  // namespace coop::dev::fieldmask_drill::detail
