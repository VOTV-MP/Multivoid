// coop/session/local_grants.cpp -- see coop/session/local_grants.h.

#include "coop/session/local_grants.h"

#include "coop/net/session.h"
#include "coop/net/session_serial.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <atomic>

namespace coop::session::local_grants {
namespace {

namespace G = coop::permissions::grants;

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<uint64_t> g_packed{0};

// Game thread: added and called there alone, so a plain array.
using BitsObserver = void (*)(uint32_t serial, uint32_t bits);
BitsObserver g_bitsObservers[kMaxBitsObservers] = {};

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

bool Has(G::Projected n) {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return true;  // solo and the menu: today's answer
    // The word first, the serial second; a word of another serial reads as the role's default.
    const uint64_t packed = g_packed.load(std::memory_order_acquire);
    const uint32_t current = coop::net::session_serial::Current();
    return G::ReadBit(packed, current, s->role() == coop::net::Role::Host, n);
}

bool AnyDevLocal() {
    for (uint8_t i = 0; i < static_cast<uint8_t>(G::Projected::Count); ++i) {
        if (G::kProjected[i].origin != G::Origin::DevLocal) continue;
        if (Has(static_cast<G::Projected>(i))) return true;
    }
    return false;
}

uint32_t AppliedSerial() { return static_cast<uint32_t>(g_packed.load(std::memory_order_acquire) >> 32); }

void SetBits(uint32_t serial, uint32_t bits) {
    UE_ASSERT_GAME_THREAD("local_grants::SetBits");
    g_packed.store(G::Pack(serial, bits), std::memory_order_release);
    for (const BitsObserver fn : g_bitsObservers)
        if (fn) fn(serial, bits);
}

bool AddBitsObserver(void (*fn)(uint32_t serial, uint32_t bits)) {
    UE_ASSERT_GAME_THREAD("local_grants::AddBitsObserver");
    if (!fn) return false;
    for (const BitsObserver held : g_bitsObservers)
        if (held == fn) return true;
    for (BitsObserver& slot : g_bitsObservers) {
        if (slot) continue;
        slot = fn;
        return true;
    }
    // Registration is once per surface, so a full list is a build error of the surface: said once, loudly.
    static bool s_saidFull = false;
    if (!s_saidFull) {
        s_saidFull = true;
        UE_LOGE("local_grants: the bits observer list is full (%u) -- an observer was refused", kMaxBitsObservers);
    }
    return false;
}

}  // namespace coop::session::local_grants
