// coop/world/light_string_state.cpp -- what the halves of the string-of-lights lane share: the session, the counts, the red
// arms, and a string of this world found, read, compared and built. Declared in light_string_internal.h; the limits, the
// refusals and the arms in coop/world/light_string_rules.h.

#include "coop/world/light_string_rules.h"

#include "light_string_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/requester_feedback/requester_feedback.h"

#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/core/object_index.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <string>

namespace coop::light_string_sync {

namespace dev {

bool RedIs(Red red) {
    static const Red armed = [] {
        constexpr const char* kArms[] = {"off", "silent",  "held",   "reach", "step", "share",
                                         "key", "pending", "budget", "keep",  "drain"};
        const std::string value = coop::config::ResolveEnum(::coop::config_registry::rows::light_string_red);
        for (size_t i = 0; i < std::size(kArms); ++i)
            if (value == kArms[i]) return static_cast<Red>(i);
        return Red::Off;
    }();
    return armed == red;
}

}  // namespace dev

namespace detail {

namespace LS = ue_wrap::light_string;

Counters g_counters;
std::vector<ue_wrap::CachedObjRef> g_finished;
int g_building = 0;

namespace {

std::atomic<coop::net::Session*> g_session{nullptr};
size_t g_wireBound = 0;   // [dev] SetWireBound
uint32_t g_seq = 0;

}  // namespace

void SetSession(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

coop::net::Session* Bound() { return g_session.load(std::memory_order_acquire); }

coop::net::Session* Live(coop::net::Role role) {
    coop::net::Session* const s = Bound();
    return s && s->running() && s->role() == role ? s : nullptr;
}

uint32_t NextSeq() { return ++g_seq; }

void ListNow(std::vector<void*>& out) {
    // The index applies births once a frame, ahead of the frame's tasks, so a string built earlier in this task still
    // waits in its queue, and so does its class when it loaded for it: they are applied first. For a word, an ask or a
    // join; never per tick, never from an index listener.
    if (!dev::RedIs(dev::Red::Drain)) ue_wrap::object_index::DrainAll();
    LS::List(out);
}

void* Find(const std::wstring& key) {
    std::vector<void*> all;
    ListNow(all);
    for (void* o : all)
        if (LS::IsFinished(o) && LS::KeyOf(o) == key) return o;
    return nullptr;
}

bool Read(void* string, String& out) {
    if (!LS::IsFinished(string)) return false;
    out.key = LS::EnsureKey(string);
    out.noLight = LS::HasNoLight(string);
    out.points = LS::Points(string);
    return KeyOk(out.key) && out.points.size() >= 2 && out.points.size() <= (g_wireBound ? g_wireBound : kMaxWirePoints);
}

bool Same(void* string, const String& s) {
    const std::vector<FVector> have = LS::Points(string);
    if (LS::HasNoLight(string) != s.noLight || have.size() != s.points.size()) return false;
    for (size_t i = 0; i < have.size(); ++i)
        if (std::fabs(have[i].X - s.points[i].X) > 1.f || std::fabs(have[i].Y - s.points[i].Y) > 1.f ||
            std::fabs(have[i].Z - s.points[i].Z) > 1.f)
            return false;
    return true;
}

void* Build(const String& s) {
    ++g_building;
    // The game's "too many lights" hint, at the tenth point, is for the player who hangs the string.
    const coop::requester_feedback::Silence quiet;
    void* const made = LS::Build(s.key, s.noLight, s.points);
    --g_building;
    return made;
}

bool IsQueuedFinish(const void* string) {
    return std::any_of(g_finished.begin(), g_finished.end(), [string](const auto& f) { return f.Raw() == string; });
}

void SetWireBound(size_t points) { g_wireBound = points; }

}  // namespace detail

}  // namespace coop::light_string_sync
