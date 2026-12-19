// coop/net/online_services.cpp -- see coop/net/online_services.h.

#include "coop/net/online_services.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace coop::net::online_services {
namespace {

std::once_flag g_once;
// Relaxed is enough: the mirror guards no other data, and a reader that sees the old value for a
// moment starts or refuses one contact late, which the switch's "starting contacts" scope allows.
std::atomic<bool> g_on{false};

std::mutex g_leakMu;
std::set<std::string> g_leakSaid;  // the tags already reported; touched only on a refusal
std::atomic<uint32_t> g_leakLines{0};  // the LEAK lines said so far, for a drill to read

std::mutex g_listenMu;
std::vector<void (*)()> g_listeners;

void OnRowChanged() {
    const bool now = ::coop::config::ResolveFlag(::coop::config_registry::rows::net_online_services);
    if (g_on.exchange(now, std::memory_order_relaxed) == now) return;
    UE_LOGI("online: services %s", now ? "on" : "off");
    {
        // A contact racing the flip can log one false LEAK; a fresh set keeps that from muting a later real one.
        std::lock_guard<std::mutex> lk(g_leakMu);
        g_leakSaid.clear();
    }
    // A copy, so a listener may register another without holding the lock it is called under.
    std::vector<void (*)()> copy;
    {
        std::lock_guard<std::mutex> lk(g_listenMu);
        copy = g_listeners;
    }
    for (void (*fn)() : copy) fn();
}

// The whole decision, pure: a Public contact needs the switch on unless a running session owns it.
bool Decide(Origin origin, bool on, bool sessionOwned) {
    return !(origin == Origin::Public && !on && !sessionOwned);
}

void RunSelftest() {
    struct Case { Origin origin; bool on; bool owned; bool want; };
    static const Case kCases[] = {
        {Origin::Public, true,  false, true},  {Origin::Public, true,  true,  true},
        {Origin::Public, false, false, false}, {Origin::Public, false, true,  true},
        {Origin::Custom, true,  false, true},  {Origin::Custom, true,  true,  true},
        {Origin::Custom, false, false, true},  {Origin::Custom, false, true,  true},
        {Origin::Typed,  true,  false, true},  {Origin::Typed,  true,  true,  true},
        {Origin::Typed,  false, false, true},  {Origin::Typed,  false, true,  true},
    };
    int bad = 0;
    for (const Case& c : kCases) {
        if (Decide(c.origin, c.on, c.owned) != c.want) {
            UE_LOGE("online_services selftest FAIL: origin %d on=%d sessionOwned=%d should be %s",
                    static_cast<int>(c.origin), c.on ? 1 : 0, c.owned ? 1 : 0, c.want ? "allowed" : "refused");
            ++bad;
        }
    }
    if (bad == 0)
        UE_LOGI("online_services selftest: ALL PASS (%zu cases)", sizeof(kCases) / sizeof(kCases[0]));
}

}  // namespace

void Init() {
    std::call_once(g_once, [] {
        // Subscribe before the first read, so a change in between is delivered.
        ::coop::config::Subscribe(::coop::config_registry::rows::net_online_services, &OnRowChanged);
        const bool on = ::coop::config::ResolveFlag(::coop::config_registry::rows::net_online_services);
        g_on.store(on, std::memory_order_relaxed);
        UE_LOGI("online: services %s at start", on ? "on" : "off");
        RunSelftest();
    });
}

void OnChange(void (*fn)()) {
    if (!fn) return;
    std::lock_guard<std::mutex> lk(g_listenMu);
    for (void (*have)() : g_listeners)
        if (have == fn) return;
    g_listeners.push_back(fn);
}

bool On() {
    Init();
    return g_on.load(std::memory_order_relaxed);
}

bool MayContact(Origin origin, const Contact& contact) {
    if (Decide(origin, On(), contact.sessionOwned)) return true;
    const std::string tag = contact.tag ? contact.tag : "(untagged)";
    bool first = false;
    {
        std::lock_guard<std::mutex> lk(g_leakMu);
        first = g_leakSaid.insert(tag).second;
    }
    if (first) {
        g_leakLines.fetch_add(1, std::memory_order_relaxed);
        UE_LOGE("online: LEAK %s", tag.c_str());
    }
    return false;
}

uint32_t LeakCount() { return g_leakLines.load(std::memory_order_relaxed); }

}  // namespace coop::net::online_services
