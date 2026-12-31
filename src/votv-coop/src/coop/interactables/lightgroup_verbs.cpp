// coop/interactables/lightgroup_verbs.cpp -- see coop/interactables/lightgroup_verbs.h.

#include "coop/interactables/lightgroup_verbs.h"

#include "coop/interactables/interactable_sync.h"  // the group lane's key, its apply and the host's edge
#include "coop/net/session.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld: a client's own world load runs natively

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/lightswitch.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <windows.h>

namespace coop::lightgroup_verbs {
namespace {

namespace R  = ue_wrap::reflection;
namespace LS = ue_wrap::lightswitch;
namespace sg = ue_wrap::script_gate;

// Every trigger class declares runTrigger, so the callbacks see a door's, a garage's and an
// eventer's too; each gates on the light root class first.
UE_FACT_FN(kRowRunTrigger, "lightgroup_verbs", nullptr, L"runTrigger", AnyClass);
constexpr int kTag = 0x4C475254;  // 'LGRT'
// A lamp's blink (a UFO overhead, a flickerer) inverts its group's isActive itself and calls updLig; only a second roll puts it
// back, so each machine's own rolls left the group in a state of its own.
UE_FACT_FN(kRowUpdLig, "lightgroup_verbs", L"trigger_lightRoot_C", L"updLig", Declared);
constexpr int kLampTag = 0x4C475550;  // 'LGUP'
constexpr uint64_t kLampSendMs = 250;  // every lamp of the map blinks at once: a group's state goes out at most this often

std::atomic<coop::net::Session*> g_session{nullptr};
// The watch registers once: a refusal (a full gate table) is final, and said once. Its outcome is said at the registration.
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg  g_reg = Reg::Pending;
bool g_lampWatchDone = false;

// HOST: the groups a lamp's blink moved since the last send, each with its slot.
std::unordered_map<void*, R::SlotId> g_blinked;
uint64_t g_nextLampSendMs = 0;

uint64_t g_refused = 0, g_edges = 0;
uint64_t g_blinksRefused = 0;
uint64_t g_loadNative = 0;  // a client's calls run natively as its own world's load (IsInAnnouncedWorld)
// A group's first refusal is said; the rest are counted. The set holds each group this client's own
// world tried to move, once.
std::unordered_set<std::wstring> g_saidRefused;

coop::net::Session* ConnectedAs(coop::net::Role role) {
    auto* s = g_session.load(std::memory_order_acquire);
    return (s && s->connected() && s->role() == role) ? s : nullptr;
}

// CLIENT, before the body.
sg::Verdict OnTriggerPre(const sg::Call& call) {
    if (!ConnectedAs(coop::net::Role::Client)) return sg::Verdict::Run;
    if (!call.object || !LS::IsLightRoot(call.object)) return sg::Verdict::Run;
    // A call on an object of a world this client has not announced ready is that world's load, the
    // host's save: it runs natively, and the host's own states for what the lane owns follow the
    // announce.
    if (!coop::net_pump::IsInAnnouncedWorld(call.object)) {
        ++g_loadNative;
        return sg::Verdict::Run;
    }
    if (coop::interactable_sync::ApplyingLightGroup(call.object)) return sg::Verdict::Run;  // the lane's own apply
    const std::wstring key = coop::interactable_sync::LightGroupKey(call.object);
    if (key.empty()) return sg::Verdict::Run;  // no lane owns it: native
    ++g_refused;
    if (g_saidRefused.insert(key).second)
        UE_LOGI("[LIGHT-GROUP] client refused its own runTrigger on key='%ls' -- the host's copy moves this "
                "group (first refusal on this key; the rest are counted)", key.c_str());
    return sg::Verdict::Cancel;
}

// HOST, after the body.
void OnTriggerPost(const sg::Call& call) {
    if (!ConnectedAs(coop::net::Role::Host)) return;
    if (!call.object || !LS::IsLightRoot(call.object)) return;
    ++g_edges;
    coop::interactable_sync::OnLightGroupVerb(call.object);
}

// The one caller of updLig but the group itself is a lamp's blink.
bool IsBlink(const sg::Call& call) {
    return call.object && call.callerObject && call.callerObject != call.object && LS::IsLightRoot(call.object);
}

// CLIENT, before the body: the lamp's inversion is taken back and no lamp moves; its spark is heard here as before.
sg::Verdict OnUpdLigPre(const sg::Call& call) {
    if (!ConnectedAs(coop::net::Role::Client) || !IsBlink(call)) return sg::Verdict::Run;
    if (coop::interactable_sync::LightGroupKey(call.object).empty()) return sg::Verdict::Run;  // no lane owns it: native
    bool on = false;
    if (!LS::TryReadActive(call.object, on) || !LS::TryWriteActive(call.object, !on)) return sg::Verdict::Run;
    ++g_blinksRefused;
    return sg::Verdict::Cancel;
}

// HOST, after the body.
void OnUpdLigPost(const sg::Call& call) {
    if (ConnectedAs(coop::net::Role::Host) && IsBlink(call)) g_blinked[call.object] = R::SlotOf(call.object);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!g_lampWatchDone) {
        g_lampWatchDone = true;
        if (!sg::WatchName(kRowUpdLig, kLampTag, &OnUpdLigPre, &OnUpdLigPost))
            UE_LOGE("[LIGHT-GROUP] the watch on updLig did not register -- a blinking lamp moves its group on each machine "
                    "by itself");
    }
    if (g_reg != Reg::Pending) return;
    if (sg::WatchName(kRowRunTrigger, kTag, &OnTriggerPre, &OnTriggerPost)) {
        g_reg = Reg::Registered;
        if (sg::NameWatchLive(kRowRunTrigger, kTag))
            UE_LOGI("[LIGHT-GROUP] the light group gate is registered: runTrigger");
        else
            UE_LOGE("[LIGHT-GROUP] the light group gate is dead -- the group lane cannot see runTrigger");
        return;
    }
    g_reg = Reg::Refused;
    UE_LOGE("[LIGHT-GROUP] the script-body gate refused the watch on runTrigger -- for the rest of this process "
            "the group lane cannot see it");
}

void Tick() {
    if (g_blinked.empty()) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextLampSendMs) return;
    g_nextLampSendMs = now + kLampSendMs;
    for (const auto& [root, slot] : g_blinked)
        if (R::IsLiveAt(root, slot)) coop::interactable_sync::OnLightGroupVerb(root);  // sends what changed
    g_blinked.clear();
}

void OnDisconnect() {
    if (g_blinksRefused) UE_LOGI("[LIGHT-GROUP] session end -- %llu lamp blink(s) moved no group on this client",
                                 static_cast<unsigned long long>(g_blinksRefused));
    g_blinksRefused = 0;
    g_blinked.clear();
    if (g_refused || g_edges || g_loadNative)
        UE_LOGI("[LIGHT-GROUP] session end -- a client refused %llu local runTrigger call(s) on %zu group(s) "
                "and ran %llu of its own world's load; the host saw %llu",
                static_cast<unsigned long long>(g_refused), g_saidRefused.size(),
                static_cast<unsigned long long>(g_loadNative), static_cast<unsigned long long>(g_edges));
    g_refused = g_edges = g_loadNative = 0;
    g_saidRefused.clear();
}

}  // namespace coop::lightgroup_verbs
