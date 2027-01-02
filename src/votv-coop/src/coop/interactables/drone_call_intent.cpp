// coop/interactables/drone_call_intent.cpp -- see coop/interactables/drone_call_intent.h.

#include "coop/interactables/drone_call_intent.h"

#include "coop/dev/guest_acts_red.h"  // [dev] the guest's acts drill's red arm
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // LifeOf: a dead sender takes nothing off
#include "coop/player/roster_ledger.h"     // PerSlotState
#include "coop/props/active_drive.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/drone_console.h"
#include "ue_wrap/devices/drone.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <iterator>

namespace coop::drone_call_intent {
namespace {

namespace D  = ue_wrap::drone_console;
namespace GT = ue_wrap::game_thread;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// The verb the console's buttons arrive on, watched on the console's own class by name, so the watch
// matches whichever class the running world loads under that name: a level class is never kept by
// pointer across worlds.
UE_FACT_FN(kRowActionOptionIndex, "drone_call_intent", L"droneConsole_C", L"actionOptionIndex", Declared);
constexpr int kTagDroneCall = 0x44524f4e;  // 'DRON'
// The drone's own menu, on the drone's class: its "take the sack off" is watched here and not on dropSack, which the
// drone's load calls as well.
UE_FACT_FN(kRowDroneActionOptionIndex, "drone_call_intent", L"drone_C", L"actionOptionIndex", Declared);
constexpr int kTagDroneSack = 0x4452534b;  // 'DRSK'

// The action the console's own switch routes to its faces. Its other cases, 10 and 11, are the
// lid, which is already a synced door and must keep running locally.
constexpr uint8_t kActionUse = 4;
// The action of the drone's menu that runs dropSack. Its 4 opens the drone's inventory, which the container lanes carry.
constexpr uint8_t kActionDropSack = 7;

// A press is an arm's-length interaction, so the sender's reach is the desk's rather than the pile grab's: the console
// is a small box a player stands at, and the sack is taken off a drone a player stands at.
constexpr float kPressReachUU = 400.0f;

// One press is one call. The drone's own body ignores a press it cannot honour, so a burst costs
// nothing but the dispatch; the bound is here so a stalled client's backlog neither stalls a frame
// nor arrives refused.
constexpr coop::net::IntentBudget kPressBudget{2.0f, 1.0f};
constexpr size_t   kMaxPending     = 4;
constexpr uint64_t kRefusalSayMs   = 10000;

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchTried = false;

uint64_t g_sent = 0, g_flown = 0, g_denied = 0;

// Why a client's press did not become the host's: its own body let run, or not sent. Each is said at its first and every
// 20th.
enum class Unsent : uint8_t { NoAction, NoFace, InMotion, NoSack, NotSent, kCount };
constexpr const char* kUnsentWhy[] = {"let a press run: the action parameter was not found",
                                      "let a press run: the cursor is on neither face",
                                      "let a press run: the drone is in motion",
                                      "refused a press: the drone holds no sack",
                                      "did not send a press: the session refused it"};
uint64_t g_unsent[static_cast<size_t>(Unsent::kCount)] = {};

void SayUnsent(Unsent why) {
    const uint64_t n = ++g_unsent[static_cast<size_t>(why)];
    if (n == 1 || n % 20 == 0)
        UE_LOGI("[DRONE-CALL] CLIENT %s (#%llu)", kUnsentWhy[static_cast<size_t>(why)], static_cast<unsigned long long>(n));
}

// One sender: its queued presses with their bucket, and the latches that clear with its occupant.
struct Slot {
    coop::net::IntentQueue<coop::net::DroneFlyIntentPayload> queue;
    uint64_t nextSayMs = 0;      // the full queue's refusal, said once in kRefusalSayMs
    bool     waitSaid  = false;  // a wait for the body, said once a streak
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// ---- host side -------------------------------------------------------------------------------
// The drone menu's "take the sack off", asked of no console: the sender alive, its world ready, within reach of the drone,
// and the host's drone parked with its sack on; then the drone's own dropSack. Refused, the sender's sack stays on, as the
// host's does. The press is consumed either way.
bool TakeSackOff(coop::net::Session& s, const coop::element::IntentTarget& token, uint8_t slot) {
    if (coop::dev::guest_acts_red::Is("sack")) return true;   // [dev] the drill's red arm: nothing is run
    void* const drone = ue_wrap::drone::Find();
    const char* why = nullptr;
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        why = "the sender is dead";
    } else if (!s.IsSlotWorldReady(slot)) {
        why = "the sender's world is not ready";
    } else if (!drone) {
        why = "the host has no drone";
    } else if (token.Authorize(drone).outcome != coop::element::IntentOutcome::Ok) {
        why = "the drone is out of the sender's reach";
    } else {
        const uint8_t bits = ue_wrap::drone::ReadFxBits(drone);
        if (!(bits & ue_wrap::drone::kFxArrived)) why = "the host's drone is in motion";
        else if (!(bits & ue_wrap::drone::kFxHasSack)) why = "the host's drone holds no sack";
        else if (!ue_wrap::drone::DropSack(drone)) why = "the host's dropSack did not dispatch";
    }
    if (why) {
        ++g_denied;
        UE_LOGI("[DRONE-CALL] DENY slot=%u -- the sack stays on: %s", static_cast<unsigned>(slot), why);
        return true;
    }
    ++g_flown;
    UE_LOGI("[DRONE-CALL] the sack is taken off the drone for slot=%u", static_cast<unsigned>(slot));
    return true;
}

// One press, run or refused and then consumed, or left at the head of its queue: false while the host
// has no body for the sender, the seconds between a joiner's curtain and its first pose. That is a
// mid-join window rather than a verdict, which the door-verb, keypad and container lanes wait out the
// same way (principle 8): a press made in it is not lost.
bool Execute(coop::net::Session& s, const coop::net::DroneFlyIntentPayload& p, uint8_t slot) {
    // The console carries no identity to name, so the sender's reach IS the resolve: of this
    // world's consoles, the one the sender is standing at. Any of them calls the same drone, so
    // the first within reach is the press.
    const auto token = coop::element::IntentTarget::ForClientIntent(s, slot, kPressReachUU);
    if (!token.HasBody()) {
        if (!g_slots[slot].waitSaid) {
            g_slots[slot].waitSaid = true;
            UE_LOGI("[DRONE-CALL] slot %u's presses wait: the host has no body for it yet",
                    static_cast<unsigned>(slot));
        }
        return false;
    }
    if (p.verb == coop::net::drone_verb::kDropSack) return TakeSackOff(s, token, slot);
    void* consoles[4];
    const int32_t nc = D::LiveConsoles(consoles, static_cast<int32_t>(std::size(consoles)));
    void* console = nullptr;
    for (int32_t i = 0; i < nc && !console; ++i)
        if (token.Authorize(consoles[i]).outcome == coop::element::IntentOutcome::Ok) console = consoles[i];
    if (!console) {
        ++g_denied;
        UE_LOGI("[DRONE-CALL] DENY slot=%u -- none of the %d live console(s) is within reach",
                static_cast<unsigned>(slot), nc);
        return true;
    }
    // The lid is the console's own gate on its keyboard, and it is shared state the box lane
    // (door_box) already carries, so the host reads its own copy rather than trusting the press.
    if (!D::IsLidOpen(console)) {
        ++g_denied;
        UE_LOGI("[DRONE-CALL] DENY slot=%u -- the console's lid is shut here",
                static_cast<unsigned>(slot));
        return true;
    }
    if (p.verb == coop::net::drone_verb::kLeaveTimer) {
        void* drone = ue_wrap::drone::Find();
        bool leaveAfter5min = false;
        if (!drone || !ue_wrap::drone::ReadLeaveAfter5min(drone, leaveAfter5min) ||
            !ue_wrap::drone::WriteLeaveAfter5min(drone, !leaveAfter5min)) {
            ++g_denied;
            UE_LOGW("[DRONE-CALL] slot=%u -- leave timer could not be written on the host drone",
                    static_cast<unsigned>(slot));
            return true;
        }
        // The face's press is the toggle and then the console's click; the host's own copy of the
        // console plays it, and the presser's machine plays its own (OnActionPre).
        if (!D::PlayChangeCue(console))
            UE_LOGW("[DRONE-CALL] slot=%u -- the console's change cue did not play on the host",
                    static_cast<unsigned>(slot));
        ++g_flown;
        UE_LOGI("[DRONE-CALL] leave timer set by slot=%u to %s",
                static_cast<unsigned>(slot), leaveAfter5min ? "indefinitely" : "five minutes");
        return true;
    }
    if (!D::TriggerFly(console)) {
        ++g_denied;
        UE_LOGW("[DRONE-CALL] slot=%u -- triggerFly did not dispatch (no drone reference or the "
                "verb did not resolve)", static_cast<unsigned>(slot));
        return true;
    }
    ++g_flown;
    UE_LOGI("[DRONE-CALL] PRESSED console %p for slot=%u (#%llu) -- the drone's own body owns the "
            "outcome", console, static_cast<unsigned>(slot),
            static_cast<unsigned long long>(g_flown));
    return true;
}

// ---- the client's gate -----------------------------------------------------------------------
// The press is the host's: whether it went or not, its body does not run on this machine. False when it did not go.
bool SendPress(coop::net::Session& s, uint8_t verb, const char* what) {
    coop::net::DroneFlyIntentPayload p{};
    p.verb = verb;
    if (!s.SendReliable(coop::net::ReliableKind::DroneFlyIntent, &p, sizeof(p))) {
        SayUnsent(Unsent::NotSent);
        return false;
    }
    ++g_sent;
    if (g_sent <= 3 || g_sent % 20 == 0)
        UE_LOGI("[DRONE-CALL] CLIENT SENT a %s press (#%llu)", what, static_cast<unsigned long long>(g_sent));
    return true;
}

sg::Verdict OnActionPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Client || !call.object) return sg::Verdict::Run;

    static void*   sFn = nullptr;
    static int32_t sActionOff = -1;
    if (call.function != sFn) {
        sFn = call.function;
        sActionOff = R::FindParamOffset(call.function, L"action");
    }
    if (sActionOff < 0) {
        SayUnsent(Unsent::NoAction);
        return sg::Verdict::Run;
    }
    if (*reinterpret_cast<uint8_t*>(call.locals + sActionOff) != kActionUse)
        return sg::Verdict::Run;  // the lid's cases stay the game's, on every peer

    // Which face this press is belongs to the presser: the cursor fields are written by this
    // machine's own look-at. Each timer-face press remains a toggle, which the host applies to its
    // latest value so two quick presses still select the original setting.
    const bool keyboard = D::IsCursorOnKeyboard(call.object);
    const bool leaveTimer = D::IsCursorOnLeaveTimer(call.object);
    if (!keyboard && !leaveTimer) {
        SayUnsent(Unsent::NoFace);
        return sg::Verdict::Run;
    }

    if (!SendPress(*s, keyboard ? coop::net::drone_verb::kCall : coop::net::drone_verb::kLeaveTimer,
                   keyboard ? "keyboard" : "leave-timer"))
        return sg::Verdict::Cancel;
    // The timer face's own body would have clicked here, and the body it cancels is the only thing
    // that plays it on this machine, so the presser hears its press from this copy of the console.
    // The gate is inside the script VM's loop, so the cue is posted and plays after it returns.
    if (!keyboard) {
        ue_wrap::CachedObjRef console;
        console.Set(call.object);
        GT::Post([console]() {
            void* c = console.Get();
            if (!c || !D::PlayChangeCue(c))
                UE_LOGW("[DRONE-CALL] the console's change cue did not play on this client");
        });
    }
    return sg::Verdict::Cancel;
}

// The drone menu's "take the sack off": the host's drone drops its sack for every peer. A mirror in motion runs its own
// body, which says so and drops nothing. The body drops a sack whether the drone holds one or not, so on a drone whose sack
// another player took while this menu stood open it is refused too.
sg::Verdict OnDroneActionPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Client || !call.object || !call.locals) return sg::Verdict::Run;
    static R::ParamOffset sAction{L"action"};
    const int32_t off = sAction.Of(call.function);
    if (off < 0) {
        SayUnsent(Unsent::NoAction);
        return sg::Verdict::Run;
    }
    if (*reinterpret_cast<const uint8_t*>(call.locals + off) != kActionDropSack) return sg::Verdict::Run;
    const uint8_t bits = ue_wrap::drone::ReadFxBits(call.object);
    if (!(bits & ue_wrap::drone::kFxArrived)) {
        SayUnsent(Unsent::InMotion);
        return sg::Verdict::Run;
    }
    if (!(bits & ue_wrap::drone::kFxHasSack)) {
        SayUnsent(Unsent::NoSack);
        return sg::Verdict::Cancel;
    }
    SendPress(*s, coop::net::drone_verb::kDropSack, "sack take-off");
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowActionOptionIndex, kTagDroneCall, &OnActionPre, nullptr))
        UE_LOGI("[DRONE-CALL] the console action gate is registered");
    else
        UE_LOGE("[DRONE-CALL] the console action gate was refused -- a client's console press runs on the client alone");
    if (sg::WatchName(kRowDroneActionOptionIndex, kTagDroneSack, &OnDroneActionPre, nullptr))
        UE_LOGI("[DRONE-CALL] the drone menu gate is registered");
    else
        UE_LOGE("[DRONE-CALL] the drone menu gate was refused -- a client's sack take-off runs on the client alone");
}

void Tick(coop::net::Session& session) {
    if (!session.running()) return;

    if (session.role() != coop::net::Role::Host) return;
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kPressBudget, coop::active_drive::NowMs, [&](const coop::net::DroneFlyIntentPayload& p) {
            if (!Execute(session, p, slot)) return coop::net::Served::Wait;  // a wait runs nothing: no token spent
            sl.waitSaid = false;  // a consumed press ends the wait's streak
            return coop::net::Served::Done;
        });
    }
}

void OnDroneFlyIntent(coop::net::Session& session, const coop::net::DroneFlyIntentPayload& payload,
                      uint8_t senderSlot) {
    if (session.role() != coop::net::Role::Host) return;
    if (senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) return;
    Slot& sl = g_slots[senderSlot];
    coop::net::DroneFlyIntentPayload copy = payload;
    if (!sl.queue.Push(std::move(copy), kMaxPending)) {
        const uint64_t now = coop::active_drive::NowMs();
        if (now >= sl.nextSayMs) {
            sl.nextSayMs = now + kRefusalSayMs;
            UE_LOGW("[DRONE-CALL] slot %u queue full (%zu) -- refusing presses until it drains",
                    static_cast<unsigned>(senderSlot), sl.queue.size());
        }
        ++g_denied;
    }
}

uint64_t SentCount() { return g_sent; }

void OnDisconnect() {
    if (g_sent || g_flown || g_denied)
        UE_LOGI("[DRONE-CALL] session end -- sent=%llu pressed=%llu denied=%llu",
                static_cast<unsigned long long>(g_sent), static_cast<unsigned long long>(g_flown),
                static_cast<unsigned long long>(g_denied));
    g_sent = g_flown = g_denied = 0;
    for (uint64_t& n : g_unsent) n = 0;
}

}  // namespace coop::drone_call_intent
