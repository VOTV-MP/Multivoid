// coop/props/bucket_own_water.cpp -- see coop/props/bucket_own_water.h.

#include "coop/props/bucket_own_water.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <iterator>
#include <unordered_map>

namespace coop::bucket_own_water {
namespace {

namespace N = coop::net;

// A difference from the host's row this large is water of the copy's own (cm).
constexpr float kEps = 0.5f;
// A copy's level this far under what it was last time is a fall of its own.
constexpr float kFallStep = 0.01f;
// An ask whose answer has not come by then is given up: the answer is reliable, so this only guards against one that never
// comes.
constexpr uint64_t kAnswerMs = 3000;
// A refused copy asks no further change for this long: one whose own world keeps changing it would ask at every answer.
constexpr uint64_t kRefusedWaitMs = 1000;
// The next ask after an answer goes no sooner than this after the last one.
constexpr uint64_t kGapMs = 100;
// A granted fall's blobs are born within half a second of it and arrive by the next frame's send.
constexpr uint64_t kCreditMs = 2000;

struct Own {
    float asked = 0.f;       // the level the open ask carries
    float own = 0.f;         // the copy's level as last noted
    uint64_t sentMs = 0;
    uint64_t fellAt = 0;
    uint64_t waitUntil = 0;  // refused: no ask before then
    bool open = false;       // an ask is waiting on its answer
    bool newer = false;      // the copy holds water newer than what was asked, to ask next
    int sent = 0;            // pour blobs gone to the host since the last answer
};

struct Credit {
    int balance = 0;     // the blobs its falls still owe; under zero, blobs taken ahead of the fall that will tell of them
    uint64_t until = 0;  // a balance over zero lapses then
};

std::atomic<N::Session*> g_session{nullptr};
std::unordered_map<uint32_t, Own> g_own;
std::unordered_map<uint64_t, Credit> g_credit;   // by slot and element
uint64_t g_asks = 0, g_answers = 0, g_ahead = 0;
uint32_t g_heldEid = 0;   // [dev] the drill's slow link: the bucket whose asks for a fall wait, and for how many blobs
int g_heldFor = 0;

uint64_t Now() { return ::GetTickCount64(); }

uint64_t CreditKey(int slot, uint32_t eid) { return (static_cast<uint64_t>(static_cast<uint32_t>(slot)) << 32) | eid; }

// What is owed to a sender lapses; what it has taken ahead does not.
void Lapse(Credit& c, uint64_t now) {
    if (c.balance > 0 && now > c.until) c.balance = 0;
}

}  // namespace

void Install(N::Session* session) { g_session.store(session, std::memory_order_release); }

bool Note(uint32_t eid, float ownLevel, float hostLevel, bool mine) {
    if (!eid || !std::isfinite(ownLevel)) return false;
    const float diff = ownLevel - hostLevel;
    const bool off = std::fabs(diff) > kEps;
    auto it = g_own.find(eid);
    if (it == g_own.end()) {
        if (!off || !(diff > 0.f || mine)) return false;
        it = g_own.emplace(eid, Own{}).first;
        it->second.own = hostLevel;
    }
    Own& a = it->second;
    const uint64_t now = Now();
    // A fall from where the copy stood, while it holds water of its own or under the host's level: a level the host's row
    // lowered is not one.
    if (mine && ownLevel < a.own - kFallStep && (a.open || a.newer || ownLevel < hostLevel - kEps)) a.fellAt = now;
    a.own = ownLevel;
    if (a.open) {
        if (now - a.sentMs < kAnswerMs) return true;
        a.open = a.newer = false;
        UE_LOGW("bucket_own_water: the host never answered the ask of bucket eid %u -- its row is kept", eid);
        return false;
    }
    if (now < a.waitUntil) return false;   // refused a moment ago: the host's row stands meanwhile
    if (!off) {
        a.newer = false;
        return false;
    }
    if (!(diff > 0.f || mine || a.newer)) return false;
    if (now - a.sentMs < kGapMs) {
        a.newer = true;
        return true;
    }
    if (eid == g_heldEid && diff < 0.f && a.sent < g_heldFor) {   // [dev] the pour runs ahead of its fall
        a.newer = true;
        return true;
    }
    N::Session* const s = g_session.load(std::memory_order_acquire);
    N::BucketLevelAskPayload p{};
    p.eid = eid;
    p.level = ownLevel;
    if (!s || !s->running() || s->role() != N::Role::Client ||
        !s->SendReliable(N::ReliableKind::BucketLevelAsk, &p, sizeof(p))) {
        a.newer = false;
        return false;
    }
    a.asked = ownLevel;
    a.sentMs = now;
    a.open = true;
    a.newer = false;
    ++g_asks;
    UE_LOGI("bucket_own_water: this player's bucket eid %u holds %.1f, the host's row says %.1f -- asked of the host", eid,
            ownLevel, hostLevel);
    return true;
}

bool Holds(uint32_t eid) {
    const auto it = g_own.find(eid);
    return it != g_own.end() && (it->second.open || it->second.newer);
}

bool Answered(uint32_t eid, float level) {
    const auto it = g_own.find(eid);
    if (it == g_own.end()) return true;
    Own& a = it->second;
    if (!a.open) return !a.newer;
    a.open = false;
    a.sent = 0;
    ++g_answers;
    if (std::fabs(level - a.asked) > kEps) {   // refused, or granted only in part: the copy takes the host's level
        a.waitUntil = Now() + kRefusedWaitMs;
        a.newer = false;
        UE_LOGI("bucket_own_water: the host answered %.1f to the ask of %.1f for bucket eid %u -- its row is taken", level,
                a.asked, eid);
        return true;
    }
    if (std::fabs(a.own - a.asked) > kEps) {
        a.newer = true;
        return false;
    }
    return true;
}

void Ended(uint32_t eid) {
    g_own.erase(eid);
    for (auto it = g_credit.begin(); it != g_credit.end();)
        it = static_cast<uint32_t>(it->first) == eid ? g_credit.erase(it) : std::next(it);
}

void Forget() {
    g_own.clear();
    g_credit.clear();
    g_heldEid = 0;
}

uint64_t FellAt(uint32_t eid) {
    const auto it = g_own.find(eid);
    return it == g_own.end() ? 0 : it->second.fellAt;
}

void AddBlobCredit(int slot, uint32_t eid, int blobs) {
    Credit& c = g_credit[CreditKey(slot, eid)];
    const uint64_t now = Now();
    Lapse(c, now);
    c.balance += blobs;
    c.until = now + kCreditMs;
}

bool SpendBlobCredit(int slot, uint32_t eid, int mayOwe) {
    Credit& c = g_credit[CreditKey(slot, eid)];
    Lapse(c, Now());
    if (c.balance <= -mayOwe) return false;
    if (c.balance <= 0) ++g_ahead;
    --c.balance;
    return true;
}

void NoteBlobsSent(uint32_t eid, int blobs) {
    const auto it = g_own.find(eid);
    if (it != g_own.end()) it->second.sent += blobs;
}

uint64_t Ahead() { return g_ahead; }

namespace dev {
void HoldFallAsks(uint32_t eid, int blobs) {
    g_heldEid = eid;
    g_heldFor = blobs;
}
}  // namespace dev

void OnSlotLeft(int slot) {
    for (auto it = g_credit.begin(); it != g_credit.end();)
        it = static_cast<int>(it->first >> 32) == slot ? g_credit.erase(it) : std::next(it);
}

uint64_t Asks() { return g_asks; }
uint64_t Answers() { return g_answers; }

bool Settled(uint32_t eid) {
    const auto it = g_own.find(eid);
    return it == g_own.end() || (!it->second.open && !it->second.newer && Now() >= it->second.waitUntil);
}

void OnDisconnect() {
    if (g_asks)
        UE_LOGI("bucket_own_water: session end -- asked %llu, answered %llu", static_cast<unsigned long long>(g_asks),
                static_cast<unsigned long long>(g_answers));
    Forget();
    g_asks = g_answers = 0;
}

}  // namespace coop::bucket_own_water
