// coop/props/prop_act_trash.cpp -- a take from a trash pile (family 39 of prop_act's registry, state kind 21).
//
// A guest's take is the host's: the guest's `playerGrabbed` and `vacuumed` on a pile are cancelled and asked, and the host
// runs the pile's own `vacuumed` body on its pile, which takes one bit, spawns the item as the host's prop and ends the
// pile at the last one. For a take by hand the host then gives the item to the asker's hand (coop/props/hand_give). The
// pile's two counts are the family's state, told when `getTrashProp` has run on the host: every taker of the game (the
// hand, the vacuum, the broom, the roomba) passes that one function, and a joiner takes them in the state snapshot.
//
// MTA judges a pickup on the server, confirms it and gives the thing (Server/mods/deathmatch/logic/CPickup.cpp:379-480).
// Two differences: the guest asks here, because the take is a key press and not a touch the server sees; and the host does
// not test first that the taker can receive (CanUse), because the hand is the guest's own to know at the moment the piece
// arrives, and a piece not taken into it lies by the pile for anyone.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/hand_give.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/session/net_pump.h"

#include "prop_act_kit.h"  // co-located private header

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/trash_pile.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

namespace coop::prop_act_trash {
namespace {

namespace N   = coop::net;
namespace EL  = coop::element;
namespace sg  = ue_wrap::script_gate;
namespace PF  = coop::prop_act_families;
namespace K   = coop::prop_act_kit;
namespace HSW = coop::host_spawn_watcher;
namespace TP  = ue_wrap::trash_pile;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowGrab, "prop_act_trash", L"trashBitsPile_C", L"playerGrabbed", Declared);
UE_FACT_FN(kRowVacuum, "prop_act_trash", L"trashBitsPile_C", L"vacuumed", Declared);
UE_FACT_FN(kRowTake, "prop_act_trash", L"trashBitsPile_C", L"getTrashProp", Declared);
constexpr int kTagBase = 0x50545200;   // "PTR" + the watch's place
constexpr uint8_t kStateKind = 21;     // the wire kind of a pile's counts
constexpr uint8_t kFamilyByte = static_cast<uint8_t>(N::PropActFamily::TrashPile);
constexpr const wchar_t* kClasses[] = {L"trashBitsPile_C", nullptr};
enum Op : uint8_t { kOpHand = 1, kOpVacuum = 2 };   // verb[0]; neither takes an argument
constexpr uint8_t kStateLen = 4;                    // two uint16, A and B
constexpr uint16_t kCountMax = 10000;
constexpr const char* kTakeDead = "a guest's take from a trash pile runs on its own copy alone, unasked";
constexpr const char* kTellDead = "a pile's counts on the host are told to no guest";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}
bool TellOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_tell_off);
    return s;
}

bool g_unsharedSaid = false;

// ---- the guest's half ----

// A pile's take on a guest is never its own copy's: asked of the host when the copy is shared, else cancelled.
sg::Verdict PreTake(const sg::Call& c, uint8_t op) {
    if (!c.object || !K::IsClient() || AskOff()) return sg::Verdict::Run;
    // One ask at a time over all piles: the vacuum calls every pile in its sphere each frame.
    if (coop::prop_act_request::InFlight(kFamilyByte)) return sg::Verdict::Cancel;
    EL::ElementId eid = EL::kInvalidId;
    if (PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) {
        K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::TrashPile, op);
    } else if (!coop::net_pump::IsInAnnouncedWorld(c.object)) {
        if (op == kOpHand) coop::prop_act_lines::ShowNotReady();
    } else if (!g_unsharedSaid) {
        g_unsharedSaid = true;
        UE_LOGW("prop_act_trash: CLIENT the pile of key %ls is no shared copy -- its take is cancelled (said once)",
                ue_wrap::prop::GetInteractableKeyString(c.object).c_str());
    }
    return sg::Verdict::Cancel;
}
sg::Verdict PreGrab(const sg::Call& c) { return PreTake(c, kOpHand); }
sg::Verdict PreVacuum(const sg::Call& c) { return PreTake(c, kOpVacuum); }

// ---- the host's watch: a bit taken is told ----

void PostTake(const sg::Call& c) {
    if (K::IsHost() && c.object && !TellOff()) coop::prop_act_state::Changed(c.object);
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void*) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if ((op != kOpHand && op != kOpVacuum) || !K::ZeroFrom(req.verb, 1)) return Tally::FitFamilyArg;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* pile) {
    const K::HostRunScope running;
    HSW::CaptureBirths(true);
    const bool ran = TP::CallVacuumed(pile);
    HSW::CaptureBirths(false);
    void* piece = nullptr;
    for (const auto& born : HSW::CapturedBirths()) {
        void* const actor = born.Get();
        if (actor && ue_wrap::prop::IsDescendantOfProp(actor)) {
            piece = actor;
            break;
        }
    }
    if (!ran || !piece) return false;
    if (static_cast<uint8_t>(req.verb[0]) == kOpHand) coop::hand_give::Give(slot, piece);
    return true;
}

// ---- the state: the two counts ----

uint16_t Clamped(int32_t n) { return static_cast<uint16_t>(n < 0 ? 0 : n > kCountMax ? kCountMax : n); }

bool Read(void* pile, uint8_t* buf, uint8_t& len) {
    int32_t a = 0, b = 0;
    if (!TP::ReadAmounts(pile, a, b)) return false;
    const uint16_t v[2] = {Clamped(a), Clamped(b)};
    std::memcpy(buf, v, sizeof(v));
    len = kStateLen;
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    if (len != kStateLen) return false;
    uint16_t v[2];
    std::memcpy(v, buf, sizeof(v));
    return v[0] <= kCountMax && v[1] <= kCountMax;
}

bool Write(void* pile, const uint8_t* buf, uint8_t len, bool /*join: the count is its look either way*/) {
    if (len != kStateLen) return false;
    uint16_t v[2];
    std::memcpy(v, buf, sizeof(v));
    return TP::WriteAmounts(pile, v[0], v[1]);
}

void OnDisconnect() { g_unsharedSaid = false; }

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowGrab, kTagBase + 0, &PreGrab, "trash pile take by hand", kTakeDead},
    {kRowVacuum, kTagBase + 1, &PreVacuum, "trash pile take by the vacuum", kTakeDead},
    {kRowTake, kTagBase + 2, nullptr, "trash pile counts", kTellDead, &PostTake},
};

const PF::Family kFamily = {
    .id = kFamilyByte,
    .name = "trash pile",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {10.0f, 20.0f},   // also the pace the asks are served at: a press past it waits
    .queueDepth = 8,            // the cap of the slot's whole queue, read off the arriving family: a small one would refuse behind another's
    .applyHostRun = &ApplyHostRun,
    .reachUU = 500.0f,             // the vacuum's point is up to 300 from the camera, its sphere 100, and the asker moves
    .ignoresReservation = true,    // a pile is in nobody's hand
    .ignoresHold = true,
    .onReply = &K::OnReply,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_trash
