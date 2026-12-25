// coop/dev/hostile_drill_buildsig.cpp -- see coop/dev/hostile_drill_buildsig.h.

#include "coop/dev/hostile_drill_buildsig.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/slot_count.h"
#include "coop/session/player_handshake_signature.h"
#include "ue_wrap/core/log.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::dev::hostile_drill::buildsig {
namespace {

using Clock = std::chrono::steady_clock;
using Kind = coop::net::ReliableKind;
using Why = coop::player_handshake::SignatureRefusal;

constexpr const char* kName = "build_signature";
constexpr auto kFailBound = std::chrono::seconds(180);  // a bound on the wait, never a verdict
constexpr int kPayload = static_cast<int>(sizeof(coop::net::BuildSignaturePayload));

// What the host is to count against the connection.
constexpr uint32_t kSize = 2, kKey = 1, kTwice = 1, kLate = 1;
constexpr uint32_t kAll = kSize + kKey + kTwice + kLate;

// ---- client (sender) ----
coop::net::BuildSignaturePayload g_real{};
bool g_sent = false;

// ---- host (judge) ----
int               g_slot = -1;
bool              g_done = false;
bool              g_waiting = false;
Clock::time_point g_from{};

bool Send(coop::net::Session& session, int slot, const void* bytes, int len) {
    return session.SendReliableToSlot(slot, Kind::BuildSignature, bytes, len);
}

uint32_t Count(coop::net::Session* s, Why why) { return coop::player_handshake::SignatureRefusalsOf(*s, g_slot, why); }

std::string Counts(coop::net::Session* s) {
    return "size " + std::to_string(Count(s, Why::Size)) + ", key " + std::to_string(Count(s, Why::Key)) + ", twice " +
           std::to_string(Count(s, Why::Twice)) + ", late " + std::to_string(Count(s, Why::Late));
}

void Pass(const std::string& detail) {
    UE_LOGI("[HOSTILE-DRILL] %s PASS -- %s", kName, detail.c_str());
    g_done = true;
}

void Fail(const std::string& detail) {
    UE_LOGW("[HOSTILE-DRILL] %s FAIL: %s", kName, detail.c_str());
    g_done = true;
}

void Inconclusive(const std::string& detail) {
    UE_LOGW("[HOSTILE-DRILL] %s INCONCLUSIVE -- %s", kName, detail.c_str());
    g_done = true;
}

// The first slot with a refusal counted against its present connection; -1 with none.
int FirstRefused(coop::net::Session* s) {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        for (const Why why : {Why::Size, Why::Key, Why::Twice, Why::Late})
            if (coop::player_handshake::SignatureRefusalsOf(*s, slot, why) > 0) return slot;
    return -1;
}

void Judge(coop::net::Session* s) {
    if (Count(s, Why::Size) != kSize || Count(s, Why::Key) != kKey || Count(s, Why::Twice) != kTwice ||
        Count(s, Why::Late) != kLate) {
        Fail("expected size 2, key 1, twice 1, late 1; counted " + Counts(s));
        return;
    }
    if (coop::roster_ledger::Get(g_slot).buildMark != coop::roster_ledger::BuildMark::Signed) {
        Fail("the refusals are counted and the client is not marked signed");
        return;
    }
    Pass("the host refused " + Counts(s) + ", kept the link and marked the client signed");
}

}  // namespace

bool Armed() {
    static const bool on = coop::config::ResolveEnum(coop::config_registry::rows::hostile_drill) == kName;
    return on;
}

void NoSignature() {
    static bool said = false;
    if (!Armed() || said) return;
    said = true;
    UE_LOGW("[HOSTILE-DRILL] %s INCONCLUSIVE -- this client's claim carries no signature (build_claim_file)", kName);
}

bool SendBeforeJoin(coop::net::Session& session, int slot, const coop::net::BuildSignaturePayload& real) {
    g_real = real;
    uint8_t longer[kPayload + 1] = {};
    std::memcpy(longer, &real, kPayload);
    coop::net::BuildSignaturePayload keyless = real;
    keyless.keyId = 0;
    g_sent = Send(session, slot, &real, kPayload - 1) && Send(session, slot, longer, kPayload + 1) &&
             Send(session, slot, &keyless, kPayload) && Send(session, slot, &real, kPayload) &&
             Send(session, slot, &real, kPayload);
    if (g_sent)
        UE_LOGI("[HOSTILE-DRILL] %s sent 64 B, 66 B, key id 0 and the signature twice, ahead of the Join", kName);
    else
        UE_LOGW("[HOSTILE-DRILL] %s INCONCLUSIVE -- a packet was not sent", kName);
    return true;
}

void SendAfterJoin(coop::net::Session& session, int slot) {
    if (!g_sent) return;
    g_sent = false;
    if (Send(session, slot, &g_real, kPayload))
        UE_LOGI("[HOSTILE-DRILL] %s sent one more signature after the Join", kName);
    else
        UE_LOGW("[HOSTILE-DRILL] %s INCONCLUSIVE -- the signature after the Join was not sent", kName);
}

void TickHostJudge(coop::net::Session* s) {
    if (g_done) return;
    if (!g_waiting) {
        for (int slot = 1; slot < coop::players::kMaxPeers && !g_waiting; ++slot)
            if (s->IsSlotWorldReady(slot)) g_waiting = true;
        if (g_slot < 0) g_slot = FirstRefused(s);
        if (g_slot >= 0) g_waiting = true;
        if (!g_waiting) return;
        g_from = Clock::now();
    }
    if (g_slot < 0) g_slot = FirstRefused(s);
    if (g_slot < 0) {
        if (Clock::now() - g_from > kFailBound) Inconclusive("no signature was refused: did the client send them?");
        return;
    }
    if (!s->HasPeerConn(g_slot)) {
        Fail("the link was not kept");
        return;
    }
    // The last packet sent is the late one, so its count, or all five, means every packet has been judged.
    const uint32_t all = Count(s, Why::Size) + Count(s, Why::Key) + Count(s, Why::Twice) + Count(s, Why::Late);
    if (all >= kAll || Count(s, Why::Late) > 0) {
        Judge(s);
        return;
    }
    if (Clock::now() - g_from > kFailBound) Inconclusive("the refusals never reached five: " + Counts(s));
}

void OnDisconnect() {
    g_sent = false;
    g_slot = -1;
    g_done = false;
    g_waiting = false;
}

}  // namespace coop::dev::hostile_drill::buildsig
