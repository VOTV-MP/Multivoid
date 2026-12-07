// coop/interactables/generator_gate.cpp -- see coop/interactables/generator_gate.h.

#include "coop/interactables/generator_gate.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/generator_portable.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::generator_gate {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace G  = ue_wrap::generator_portable;
namespace N  = coop::net;
using Payload = N::GeneratorPayload;

// The fuel box's overlap resumes into fuelup (a lying can's fuel); gascanFuel is a player's pour; actionOptionIndex, action
// 8, is the switch.
UE_FACT_FN(kRowFuelIn, "generator_gate", L"prop_generatorP_C",
           L"BndEvt__prop_generatorP_fuelIn_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowPour, "generator_gate", L"prop_generatorP_C", L"gascanFuel", Declared);
UE_FACT_FN(kRowPress, "generator_gate", L"prop_generatorP_C", L"actionOptionIndex", Declared);

enum Row { kFuelIn, kPour, kPress, kRowCount };
const ue_wrap::facts::Function* const kRows[kRowCount] = {&kRowFuelIn, &kRowPour, &kRowPress};
const char* const kRowTag[kRowCount] = {"fuelIn.BeginOverlap", "gascanFuel", "actionOptionIndex"};
constexpr int kTagBase = 0x47470000;   // 'GG', then the row

std::atomic<N::Session*> g_session{nullptr};
std::atomic<bool> g_watched{false};
std::atomic<uint32_t> g_registered{0};   // bit i: row i's watch registered
bool g_settled = false;                  // game thread: every registered row settled, and any dead one said

// Game thread, as the gate's callbacks are.
struct Counts {
    unsigned long long fuelInRefused = 0, poursAsked = 0, pressesAsked = 0, notSent = 0;
};
Counts g_counts;

bool WireKeyable(const std::wstring& key) { return !key.empty() && key.size() <= sizeof(N::WireKey::data); }

// The ask of a client's player, sent to the host as the machine's intent. False when nothing was sent: no running client
// session, or a session that refused the message.
bool Ask(uint8_t op, const std::wstring& key, float amount, bool active) {
    N::Session* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != N::Role::Client) return false;
    Payload p{};
    N::WireKeyFromString(key, p.key);
    p.op = op;
    p.fuel = amount;
    p.active = active ? 1 : 0;
    if (!s->SendReliable(N::ReliableKind::GeneratorIntent, &p, sizeof(p))) {
        ++g_counts.notSent;
        UE_LOGW("generator_gate: the session refused the %s on '%ls'", op == N::kGeneratorOpPour ? "pour" : "press",
                key.c_str());
        return false;
    }
    return true;
}

bool LocalPlayerArg(const sg::Call& call, R::ParamOffset& param) {
    const int32_t off = param.Of(call.function);
    if (off < 0 || !call.locals) return false;
    return coop::players::Registry::Get().IsLocal(*reinterpret_cast<void* const*>(call.locals + off));
}

// ---- the fuel box: refused on a client ----

sg::Verdict OnFuelInPre(const sg::Call& call) {
    if (!coop::spawn_authority::IsActiveClientSession() || !G::IsGenerator(call.object)) return sg::Verdict::Run;
    ++g_counts.fuelInRefused;
    return sg::Verdict::Cancel;
}

// ---- the pour: the copy's own gascanFuel runs; the fuel it gained is asked of the host ----
// Divergence from MTA, whose client waits for the server's answer to a request (Packet_Vehicle_InOut, CGame.cpp:3018): a
// press waits below, but the pour cannot, since the can drains inside the game's own body. The copy is optimistic and the
// host's answer reverts it when the pour is refused (generator_sync's Answer).

void* g_pourGenerator = nullptr;
float g_pourBefore = 0.f;
std::vector<void*> g_emptyPours;   // the generators a zero-gain pour was said for, once each

sg::Verdict OnPourPre(const sg::Call& call) {
    g_pourGenerator = nullptr;
    if (!coop::spawn_authority::IsActiveClientSession() || !G::IsGenerator(call.object)) return sg::Verdict::Run;
    static R::ParamOffset sPlayer{L"player"};
    float fuel = 0.f;
    bool active = false;
    if (!LocalPlayerArg(call, sPlayer) || !G::Read(call.object, fuel, active)) return sg::Verdict::Run;
    g_pourGenerator = call.object;
    g_pourBefore = fuel;
    return sg::Verdict::Run;
}

void OnPourPost(const sg::Call& call) {
    if (!g_pourGenerator || call.object != g_pourGenerator) return;
    g_pourGenerator = nullptr;
    float fuel = 0.f;
    bool active = false;
    if (!G::Read(call.object, fuel, active)) return;
    const float gained = std::fmin(fuel - g_pourBefore, G::kMaxFuel);
    if (!(gained > 0.f)) {   // the can was empty, or the tank full: nothing went in, so nothing is asked
        if (std::find(g_emptyPours.begin(), g_emptyPours.end(), call.object) == g_emptyPours.end()) {
            g_emptyPours.push_back(call.object);
            UE_LOGI("generator_gate: this player's pour into generator %p gained %.2f (tank %.2f -> %.2f) -- nothing is "
                    "asked of the host (said once per generator)", call.object, static_cast<double>(gained),
                    static_cast<double>(g_pourBefore), static_cast<double>(fuel));
        }
        return;
    }
    const std::wstring key = G::KeyOf(call.object);
    if (!WireKeyable(key)) {
        UE_LOGW("generator_gate: this player poured %.1f into generator %p, which holds no key the host could resolve",
                gained, call.object);
        return;
    }
    if (Ask(N::kGeneratorOpPour, key, gained, active)) {
        ++g_counts.poursAsked;
        UE_LOGI("generator_gate: this player poured %.1f into '%ls' -- the host adds it (#%llu)", gained, key.c_str(),
                g_counts.poursAsked);
    }
}

// ---- the switch: refused, and asked as the state the player wanted ----
// As in MTA, whose client waits for the server's answer to a vehicle request (Packet_Vehicle_InOut, CGame.cpp:3018): nothing
// of the press runs on the copy until the host's state arrives.

sg::Verdict OnPressPre(const sg::Call& call) {
    if (!coop::spawn_authority::IsActiveClientSession() || !G::IsGenerator(call.object) || !call.locals)
        return sg::Verdict::Run;
    static R::ParamOffset sAction{L"action"}, sPlayer{L"player"};
    const int32_t actionOff = sAction.Of(call.function);
    static bool sSaid = false;
    if (actionOff < 0) {
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("generator_gate: the press's action parameter did not resolve -- a generator press runs on this copy "
                    "alone (said once)");
        }
        return sg::Verdict::Run;
    }
    if (call.locals[actionOff] != G::kStartAction || !LocalPlayerArg(call, sPlayer)) return sg::Verdict::Run;
    float fuel = 0.f;
    bool active = false;
    const std::wstring key = G::KeyOf(call.object);
    if (!G::Read(call.object, fuel, active) || !WireKeyable(key)) {
        UE_LOGW("generator_gate: a press on generator %p, which holds no readable key or state -- nothing sent", call.object);
        return sg::Verdict::Cancel;
    }
    if (Ask(N::kGeneratorOpPress, key, fuel, !active)) {
        ++g_counts.pressesAsked;
        UE_LOGI("generator_gate: this player pressed '%ls' %s -- the host decides (#%llu)", key.c_str(),
                active ? "off" : "on", g_counts.pressesAsked);
    }
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched.exchange(true, std::memory_order_acq_rel)) return;
    int watched = 0;
    for (int i = 0; i < kRowCount; ++i) {
        sg::PreFn pre = i == kPour ? &OnPourPre : i == kPress ? &OnPressPre : &OnFuelInPre;
        sg::PostFn post = i == kPour ? &OnPourPost : nullptr;
        if (sg::WatchName(*kRows[i], kTagBase + i, pre, post)) {
            g_registered.fetch_or(1u << i, std::memory_order_acq_rel);
            ++watched;
        } else {
            UE_LOGE("generator_gate: the watch on %ls::%ls did not register -- a client runs it", kRows[i]->Class(),
                    kRows[i]->Name());
        }
    }
    UE_LOGI("generator_gate: %d/%d generator watches registered by class and name; the fuel box is refused on an active "
            "client session, its pour and press are asked of the host", watched, kRowCount);
}

void SettleWatches() {
    const uint32_t registered = g_registered.load(std::memory_order_acquire);
    if (g_settled || !registered) return;
    sg::ResolvePendingNames();
    for (int i = 0; i < kRowCount; ++i)
        if ((registered & (1u << i)) && !sg::NameWatchSettled(*kRows[i], kTagBase + i)) return;
    g_settled = true;
    bool allLive = true;
    for (int i = 0; i < kRowCount; ++i)
        if ((registered & (1u << i)) && !sg::NameWatchLive(*kRows[i], kTagBase + i)) {
            allLive = false;
            UE_LOGE("generator_gate: the watch on %ls::%ls settled dead -- a client generator will run its own %s",
                    kRows[i]->Class(), kRows[i]->Name(), kRowTag[i]);
        }
    if (allLive) UE_LOGI("generator_gate: the generator's fuel box, pour and switch are watched");
}

void OnDisconnect() {
    const Counts& c = g_counts;
    if (c.fuelInRefused || c.poursAsked || c.pressesAsked || c.notSent)
        UE_LOGI("generator_gate: this session refused %llu fuel-box overlaps; asked %llu pours and %llu presses, %llu not "
                "sent", c.fuelInRefused, c.poursAsked, c.pressesAsked, c.notSent);
    g_counts = Counts{};
    g_pourGenerator = nullptr;
    g_emptyPours.clear();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::generator_gate
