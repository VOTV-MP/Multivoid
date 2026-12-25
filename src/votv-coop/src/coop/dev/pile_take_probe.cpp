// coop/dev/pile_take_probe.cpp -- see coop/dev/pile_take_probe.h. The row, the tick, the line and verdict shapes, and the
// notes from the dispatch handed to the half this peer runs.

#include "coop/dev/pile_take_probe.h"

#include "pile_take_probe_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::pile_take_probe {
namespace {

enum class Half { Off, Host, Guest };

Half Row() {
    static const Half half = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::pile_take_probe);
        if (v == "host") return Half::Host;
        if (v == "guest") return Half::Guest;
        return Half::Off;
    }();
    return half;
}

bool g_stopped = false;

}  // namespace

namespace detail {

void Say(const char* fmt, ...) {
    char buf[700];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("pile_take: %s", buf);
}

void Invalid(const char* leg, const char* fmt, ...) {
    char why[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    g_stopped = true;
    coop::rig_verdict::Say("pile_take", coop::rig_verdict::Outcome::Invalid, "%s: %s", leg, why);
}

bool Stopped() { return g_stopped; }

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

uint64_t WallMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    const Half half = Row();
    if (half == Half::Off || !session || !session->connected()) return;
    static const bool s_open = [] {
        coop::dev::drill_marker::Enable();   // the host's word naming its brick is a drill marker
        return true;
    }();
    (void)s_open;
    const bool host = session->role() == coop::net::Role::Host;
    if (half == Half::Host && host) detail::HostTick(*session);
    else if (half == Half::Guest && !host) detail::GuestTick(*session);
}

void OnDisconnect() {
    if (Row() == Half::Off) return;
    g_stopped = false;
    detail::GuestReset();
    detail::HostReset();
}

void NoteWireSpawn(const coop::net::PropSpawnPayload& p, int senderSlot) {
    const Half half = Row();
    if (half == Half::Host && senderSlot > 0) detail::HostNoteSpawn(p, senderSlot);
    else if (half == Half::Guest && senderSlot == 0) detail::GuestNoteSpawn(p);
}

void NoteWireDestroy(const coop::net::PropDestroyPayload& p, int senderSlot) {
    if (Row() == Half::Host && senderSlot > 0) detail::HostNoteDestroy(p, senderSlot);
}

void NoteWirePileState(const coop::net::TrashPileStatePayload& p, int senderSlot) {
    const Half half = Row();
    if (half == Half::Host && senderSlot > 0) {
        detail::HostNotePileState(p, senderSlot);
    } else if (half == Half::Guest && senderSlot == 0 && p.adopt != 0) {
        // The host's join snapshot names every pile it holds: the guest takes only from those.
        detail::GuestNoteHostKey(detail::ProbeWireText(p.key.data, p.key.len, sizeof(p.key.data)));
    }
}

}  // namespace coop::dev::pile_take_probe
