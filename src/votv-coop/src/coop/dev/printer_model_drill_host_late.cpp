// coop/dev/printer_model_drill_host_late.cpp -- the host's half of the printer model drill's late arm: it names no model until
// the guest is in, then stands an object of a new model at each word of the guest, and shares the first of them with the
// guest's hand (printer_model_drill_hands). Last it puts the guest out of the game with that object in its hand: the object must
// stay. See coop/dev/printer_model_drill.h.

#include "printer_model_drill_detail.h"

#include "printer_drill_detail.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/remote_prop.h"
#include "coop/session/host_world_settle.h"

#include <cstdlib>
#include <string>

namespace coop::dev::printer_model_drill::detail {

namespace PD  = ue_wrap::printed_model;
namespace PDD = coop::dev::printer_drill::detail;

namespace {

enum class L { Start, Guest, Objects, Hands, Kick, Left };
L g_l = L::Start;
std::wstring g_folder;
int g_stood = 0;                       // the objects stood, by the order of their tags
uint32_t g_first = 0;                  // the first one's element
bool g_guestLeft = false;               // put out by this arm, and gone
ue_wrap::FVector g_at{}, g_face{};     // where the guest stood and faced as it said so

constexpr const char* kKeys[] = {"a", "b", "c", "d", "e"};
constexpr const char* kWords[] = {"at ", "late-1", "late-1", "late-2", "late-3"};   // the guest's word each is stood at
constexpr float kAside[] = {0.f, 220.f, -220.f, 330.f, -330.f};
constexpr float kAheadCm = 200.f;      // room for both players round the first one

void LGo(L l) {
    g_l = l;
    Go();
}

void Start(coop::net::Session& s) {
    if (!coop::host_world_settle::Settled() || !coop::players::Registry::Get().Local()) {
        Late("the host's world never settled", kJoinBoundMs);
        return;
    }
    if (!RigFolder(g_folder)) return;
    if (s.connected()) {
        Invalid("a guest was in before the host's models were written");
        return;
    }
    SweepModels(g_folder);
    for (const char* key : kKeys)
        if (!WriteModel(g_folder, key, 2000)) return;
    LGo(L::Guest);
}

bool GuestPlace() {
    std::string rest;
    if (!Rest("at ", &rest)) return false;
    const char* p = rest.c_str();
    float v[5] = {};
    for (float& n : v) {
        char* end = nullptr;
        n = static_cast<float>(std::strtod(p, &end));
        p = end;
    }
    g_at = {v[0], v[1], v[2]};
    g_face = {v[3], v[4], 0.f};
    return true;
}

void Objects() {
    if (g_stood == 5) {
        if (!Seen("late-ok")) {
            Late("the guest never finished with the windows");
            return;
        }
        LGo(L::Hands);
        return;
    }
    if (g_stood == 0 ? !GuestPlace() : !Seen(kWords[g_stood])) {
        Late("the guest never asked for the next object", kJoinBoundMs);
        return;
    }
    const float aside = kAside[g_stood];
    const std::wstring model = ModelName(kKeys[g_stood]);
    void* const a = PD::Spawn(model, {g_at.X + g_face.X * kAheadCm - g_face.Y * aside,
                                      g_at.Y + g_face.Y * kAheadCm + g_face.X * aside, g_at.Z}, {});
    const auto eid = a && PD::Load(a, true) ? coop::element::Registry::Get().EidForActor(a) : coop::element::kInvalidId;
    if (eid == coop::element::kInvalidId) {
        Invalid("the host's object of model %s did not stand", kKeys[g_stood]);
        return;
    }
    if (g_stood == 0) g_first = static_cast<uint32_t>(eid);
    SayObject(kKeys[g_stood][0], static_cast<uint32_t>(eid), model);
    ++g_stood;
    Go();
}

}  // namespace

void HostLateStep(coop::net::Session& s) {
    switch (g_l) {
    case L::Start: Start(s); return;
    case L::Guest:
        if (PDD::HostMayStart(s)) LGo(L::Objects);
        else Late("the guest never settled in the world", kJoinBoundMs);
        return;
    case L::Objects: Objects(); return;
    case L::Hands:
        if (HandsStep(g_first)) LGo(L::Kick);
        return;
    case L::Kick: {
        void* const obj = ActorOfEid(g_first);
        if (!Seen("hand-held4") || !obj || coop::remote_prop::DrivingSlotOf(obj) != 1) {
            Late("the guest never held the object again");
            return;
        }
        if (!s.Kick(1, coop::net::EndReason::KickedByHost, "the printer model drill ends")) {
            Invalid("the guest could not be put out of the game");
            return;
        }
        LGo(L::Left);
        return;
    }
    case L::Left:
        if (!g_guestLeft) {
            Late("the guest was put out and never left");
            return;
        }
        if (!ActorOfEid(g_first)) {
            Fail("the printed object in the guest's hand went with the guest");
            return;
        }
        Pass("each model printed after the join got one hint row and no window, two printed together one row, none after a No, "
             "and a yes in the window the guest opened showed them; a printed object had one holder at a time, could be taken by "
             "either player after the other let go, came to rest at the host's place on both, and stayed when its holder left");
        return;
    }
}

bool HostLateGuestLeft() {
    // Before it stood in the world it is the runner's boot relaunch: what stands is kept for the next.
    if (g_l == L::Left) g_guestLeft = true;
    else if (g_l != L::Start && g_l != L::Guest) Invalid("the guest left before its steps were done");
    return true;
}

void ResetHostLate() {
    g_guestLeft = false;
    g_l = L::Start;
    g_folder.clear();
    g_stood = 0;
    g_first = 0;
    g_at = g_face = {};
}

}  // namespace coop::dev::printer_model_drill::detail
