// coop/shots/shot_outbox.cpp -- see coop/shots/shot_outbox.h.

#include "coop/shots/shot_outbox.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/props/hit_target_prop.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>

namespace coop::shots::outbox {
namespace {

namespace EL = coop::element;
using coop::net::ShotHitEntry;

// The queue holds this many messages; past it the oldest shot goes with its hits. 32 is about a second of the fastest
// gun's reports (the minigun fires 30 a second, shot_rows.h) and two over. A report waits only for the hand announce of
// its gun, and a queue that has outlasted a second of the fastest gun is a client whose announce is not coming, so
// shedding its oldest shot is the right loss. The fullest shot, a shotgun's 24 targets, is five messages (a report of
// five entries and four ShotHits of six at most), well inside it.
constexpr size_t kCap = 32;

// The numbers of the shots whose report was dropped, newest last: a later hit of one (a bolt's) is not sent, since the
// host has no shot to judge it against. 16 covers the shots a bolt's life can span: the crossbow's bucket holds 4 shots
// and refills 1.5 a second, so its 4 s of flight sees at most 4 + 6 = 10 shots fired, and 16 leaves room for the drops
// of other rows among them.
constexpr size_t kDeadCap = 16;

// A session's first lines of each send, the rest only counted.
constexpr uint32_t kSaidCap = 20;

static_assert(coop::net::kShotHitMaxHits >= coop::net::kShotReportMaxHits, "an Item holds either message's entries");

struct Item {
    bool        isReport = false;
    bool        isAsk    = false;   // a blast ask: `ask` holds it, `seq` is its shot's number
    bool        isRetire = false;   // a RETIRE: `seq` is its shot's number, no entries
    uint8_t     row      = 0;
    uint16_t    seq      = 0;
    uint8_t     n        = 0;
    uint32_t    lookSeq  = 0;   // a report's: the hand lane's look count when it was queued
    float       origin[3] = {};
    float       dir[3]    = {};
    float       end[3]    = {};
    ShotHitEntry hits[coop::net::kShotHitMaxHits] = {};
    coop::net::ExplosionRequestPayload ask = {};
};

std::atomic<coop::net::Session*> g_session{nullptr};
std::deque<Item>                 g_queue;
OutboxHooks                      g_hooks;

uint16_t g_dead[kDeadCap] = {};
size_t   g_deadCount      = 0;

// The launcher bodies that are running now: a body's report is queued at its end, so a blast ask of its shot that is made
// while it runs is held until then. At most one body of each of the five watched functions runs at a time.
constexpr size_t kOpenCap = 8;
uint16_t         g_open[kOpenCap] = {};
size_t           g_openCount      = 0;

// The asks held for an open body, each with the number of the shot it names (its own `seq`).
constexpr size_t kHeldCap = 8;
Item             g_held[kHeldCap];
size_t           g_heldCount = 0;

enum class Drop : uint8_t { NotAnnounced, QueueFull, NotSent, NoAim, ShotDropped, kCount };
const char* const kDropName[] = {"the hand lane looked after the shot and did not announce its gun",
                                 "the queue was full", "the session took no reliable message",
                                 "the body read no aim", "the shot's report was dropped"};

// The messages sent and dropped in all are the lane's shared counters (shot_counters.h); these are the outbox's own detail.
struct Counters {
    uint32_t entries = 0, asks = 0;
    uint32_t dropped[static_cast<size_t>(Drop::kCount)] = {};
};
Counters g_counters;

uint32_t g_reportsSaid = 0;
uint32_t g_hitsSaid    = 0;
uint32_t g_asksSaid    = 0;
uint32_t g_retiresSaid = 0;
bool     g_dropSaid[static_cast<size_t>(Drop::kCount)] = {};

coop::net::Session* SessionPtr() { return g_session.load(std::memory_order_acquire); }

bool IsDead(uint16_t seq) {
    for (size_t i = 0; i < g_deadCount && i < kDeadCap; ++i)
        if (g_dead[i] == seq) return true;
    return false;
}

void MarkDead(uint16_t seq) {
    if (IsDead(seq)) return;
    if (g_deadCount == kDeadCap) {
        for (size_t i = 1; i < kDeadCap; ++i) g_dead[i - 1] = g_dead[i];
        --g_deadCount;
    }
    g_dead[g_deadCount++] = seq;
}

// A drop: counted every time, said once a session per reason.
void NoteDropped(Drop why, size_t messages) {
    g_counters.dropped[static_cast<size_t>(why)] += static_cast<uint32_t>(messages);
    coop::shots::detail::MutCounters().dropped += messages;
    bool& said = g_dropSaid[static_cast<size_t>(why)];
    if (said) return;
    said = true;
    UE_LOGW("shots: a shot message was dropped unsent: %s", kDropName[static_cast<size_t>(why)]);
}

// The swing each prop entry minted ends: the prop reads as not authored, and its next swing mints again.
void EndSwings(const ShotHitEntry* hits, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (hits[i].propSeq == 0) continue;
        if (void* prop = EL::LivePropActor(static_cast<EL::ElementId>(hits[i].targetEid)))
            coop::hit_target_prop::NoteUnsent(prop);
    }
}

// What the explosion lane is told of an ask the queue lost for `why`.
AskDrop AskDropOf(Drop why) {
    switch (why) {
        case Drop::NotAnnounced: return AskDrop::NotAnnounced;
        case Drop::NotSent:      return AskDrop::NotSent;
        default:                 return AskDrop::Queued;
    }
}

void NoteAskDropped(const Item& it, Drop why) {
    if (it.isAsk && g_hooks.onDropped) g_hooks.onDropped(it.ask.kind, AskDropOf(why));
}

// The shot's messages leave the queue, and its number is marked, so a hit of it that comes later is not sent.
void DropShot(uint16_t seq, Drop why) {
    size_t gone = 0;
    for (auto it = g_queue.begin(); it != g_queue.end();) {
        if (it->seq != seq) {
            ++it;
            continue;
        }
        EndSwings(it->hits, it->n);
        NoteAskDropped(*it, why);
        it = g_queue.erase(it);
        ++gone;
    }
    MarkDead(seq);
    NoteDropped(why, gone);
}

void DropFront(Drop why) {
    EndSwings(g_queue.front().hits, g_queue.front().n);
    NoteAskDropped(g_queue.front(), why);
    g_queue.pop_front();
    NoteDropped(why, 1);
}

bool Send(coop::net::Session& s, const Item& it) {
    if (it.isAsk) return s.SendReliableToSlot(0, coop::net::ReliableKind::ExplosionRequest, &it.ask, sizeof(it.ask));
    if (it.isReport) {
        coop::net::ShotReportPayload p{};
        p.row     = it.row;
        p.nHits   = it.n;
        p.shotSeq = it.seq;
        for (int i = 0; i < 3; ++i) {
            p.origin[i] = it.origin[i];
            p.dir[i]    = it.dir[i];
            p.end[i]    = it.end[i];
        }
        for (uint8_t i = 0; i < it.n; ++i) p.hits[i] = it.hits[i];
        const int len = static_cast<int>(offsetof(coop::net::ShotReportPayload, hits) + sizeof(ShotHitEntry) * it.n);
        return s.SendReliableToSlot(0, coop::net::ReliableKind::ShotReport, &p, len);
    }
    coop::net::ShotHitPayload p{};
    p.shotSeq = it.seq;
    p.nHits   = it.n;
    p.flags   = it.isRetire ? coop::net::kShotHitRetire : uint8_t{0};
    for (uint8_t i = 0; i < it.n; ++i) p.hits[i] = it.hits[i];
    const int len = static_cast<int>(offsetof(coop::net::ShotHitPayload, hits) + sizeof(ShotHitEntry) * it.n);
    return s.SendReliableToSlot(0, coop::net::ReliableKind::ShotHit, &p, len);
}

// A message the session took: each prop entry's swing is sent, and the send is counted and said.
void NoteSent(const Item& it) {
    coop::shots::LaneCounters& lane = coop::shots::detail::MutCounters();
    g_counters.entries += it.n;
    for (uint8_t i = 0; i < it.n; ++i)
        if (it.hits[i].propSeq != 0)
            coop::hit_target_prop::NoteSent(it.hits[i].targetEid, it.hits[i].damage, it.hits[i].propSeq);
    if (it.isAsk) {
        ++g_counters.asks;
        if (g_hooks.onSent) g_hooks.onSent(it.ask.kind);
        if (g_asksSaid++ < kSaidCap)
            UE_LOGI("shots: blast ask sent seq=%u src=%u", static_cast<unsigned>(it.seq),
                    static_cast<unsigned>(it.ask.srcClass));
        return;
    }
    if (it.isRetire) {
        ++lane.retiresSent;
        if (g_retiresSaid++ < kSaidCap)
            UE_LOGI("shots: retire sent seq=%u (its sticky bomb died without a blast)", static_cast<unsigned>(it.seq));
        return;
    }
    if (it.isReport) {
        ++lane.reportsSent;
        if (g_reportsSaid++ < kSaidCap)
            UE_LOGI("shots: report sent seq=%u row=%u entries=%u", static_cast<unsigned>(it.seq),
                    static_cast<unsigned>(it.row), static_cast<unsigned>(it.n));
        return;
    }
    ++lane.hitMsgsSent;
    if (g_hitsSaid++ < kSaidCap)
        UE_LOGI("shots: hit sent seq=%u entries=%u", static_cast<unsigned>(it.seq), static_cast<unsigned>(it.n));
}

// The head first. A report goes once the player's announce of its gun has, and is dropped, with the hits queued behind
// it, when a look of the hand lane since it was queued did not announce the gun; the hand lane that has not looked yet
// leaves it waiting, and the first head that waits holds everything behind it. A hit or a blast ask goes at once, unless
// its shot's report was dropped.
void Drain() {
    coop::net::Session* s = SessionPtr();
    while (!g_queue.empty()) {
        const Item head = g_queue.front();
        if (head.isReport) {
            const Row* row = FindRow(head.row);
            if (row && !row->seat && !coop::hand_item::OwnAnnouncedA(row->heldClass)) {
                if (coop::hand_item::OwnHandLookSeq() == head.lookSeq) return;
                DropShot(head.seq, Drop::NotAnnounced);
                continue;
            }
        } else if (IsDead(head.seq)) {
            DropFront(Drop::ShotDropped);
            continue;
        }
        g_queue.pop_front();
        if (s && Send(*s, head)) {
            NoteSent(head);
            continue;
        }
        EndSwings(head.hits, head.n);
        NoteAskDropped(head, Drop::NotSent);
        NoteDropped(Drop::NotSent, 1);
        if (head.isReport) DropShot(head.seq, Drop::ShotDropped);
    }
}

void MakeRoom() {
    if (g_queue.size() < kCap) return;
    if (g_queue.front().isReport)
        DropShot(g_queue.front().seq, Drop::QueueFull);
    else
        DropFront(Drop::QueueFull);
}

bool IsBodyOpen(uint16_t seq) {
    for (size_t i = 0; i < g_openCount; ++i)
        if (g_open[i] == seq) return true;
    return false;
}

// The shot's report is queued when its body ends: an ask or a RETIRE made while the body runs waits for that, so it leaves
// behind the report. True when it was taken (held, or dropped for want of a place, counted).
bool HoldForBody(const Item& it) {
    if (!IsBodyOpen(it.seq)) return false;
    if (g_heldCount < kHeldCap) {
        g_held[g_heldCount++] = it;
        return true;
    }
    NoteAskDropped(it, Drop::QueueFull);
    NoteDropped(Drop::QueueFull, 1);
    return true;
}

// A blast ask or a RETIRE of a shot, which the host must hear after the shot's report: it goes now when the report has gone,
// waits behind it in the queue while that is queued, and is dropped, counted, when the session took no message for it.
void PlaceBehindReport(const Item& it) {
    // The report went and was dropped (a body's report is queued before its held asks are placed): the host has no shot.
    if (IsDead(it.seq)) {
        if (!it.isAsk) return;
        NoteAskDropped(it, Drop::ShotDropped);
        NoteDropped(Drop::ShotDropped, 1);
        return;
    }
    bool behind = false;
    for (const Item& q : g_queue)
        if (q.isReport && q.seq == it.seq) {
            behind = true;
            break;
        }
    if (!behind) {
        coop::net::Session* s = SessionPtr();
        if (s && Send(*s, it)) return NoteSent(it);
        NoteAskDropped(it, Drop::NotSent);
        NoteDropped(Drop::NotSent, 1);
        return;
    }
    MakeRoom();
    g_queue.push_back(it);
    Drain();
}

void Clear() {
    for (const Item& it : g_queue) EndSwings(it.hits, it.n);
    g_queue.clear();
    g_deadCount  = 0;
    g_openCount  = 0;
    g_heldCount  = 0;
}

}  // namespace

void Install(coop::net::Session* s) { g_session.store(s, std::memory_order_release); }

void QueueReport(const Row& row, const coop::net::ShotReportPayload& p) {
    MakeRoom();
    Item it;
    it.isReport = true;
    it.row      = row.id;
    it.seq      = p.shotSeq;
    it.n        = p.nHits;
    it.lookSeq  = coop::hand_item::OwnHandLookSeq();
    for (int i = 0; i < 3; ++i) {
        it.origin[i] = p.origin[i];
        it.dir[i]    = p.dir[i];
        it.end[i]    = p.end[i];
    }
    for (uint8_t i = 0; i < p.nHits; ++i) it.hits[i] = p.hits[i];
    g_queue.push_back(it);
    Drain();
}

void QueueHits(uint16_t seq, const ShotHitEntry* hits, size_t n) {
    for (size_t at = 0; at < n; at += coop::net::kShotHitMaxHits) {
        const size_t chunk = n - at < coop::net::kShotHitMaxHits ? n - at : coop::net::kShotHitMaxHits;
        if (IsDead(seq)) {
            EndSwings(hits + at, chunk);
            NoteDropped(Drop::ShotDropped, 1);
            continue;
        }
        MakeRoom();
        Item it;
        it.seq = seq;
        it.n   = static_cast<uint8_t>(chunk);
        for (size_t i = 0; i < chunk; ++i) it.hits[i] = hits[at + i];
        g_queue.push_back(it);
    }
    Drain();
}

void SetHooks(const OutboxHooks& hooks) { g_hooks = hooks; }

void QueueBlastAsk(const coop::net::ExplosionRequestPayload& p) {
    Item it;
    it.isAsk = true;
    it.seq   = static_cast<uint16_t>(p.shotId);
    it.ask   = p;
    coop::shots::registry::MarkAsked(it.seq);
    if (!HoldForBody(it)) PlaceBehindReport(it);
}

void QueueRetire(uint16_t seq) {
    Item it;
    it.isRetire = true;
    it.seq      = seq;
    if (!HoldForBody(it)) PlaceBehindReport(it);
}

void BodyOpened(uint16_t seq) {
    if (g_openCount < kOpenCap) g_open[g_openCount++] = seq;
}

void BodyClosed(uint16_t seq) {
    for (size_t i = 0; i < g_openCount; ++i) {
        if (g_open[i] != seq) continue;
        g_open[i] = g_open[--g_openCount];
        break;
    }
    for (size_t i = 0; i < g_heldCount;) {
        if (g_held[i].seq != seq) {
            ++i;
            continue;
        }
        const Item it = g_held[i];
        g_held[i]     = g_held[--g_heldCount];
        PlaceBehindReport(it);
    }
}

void Abandon(uint16_t seq, const ShotHitEntry* hits, size_t n) {
    EndSwings(hits, n);
    MarkDead(seq);
    NoteDropped(Drop::NoAim, 1);
}

void Tick() {
    if (!g_queue.empty()) Drain();
}

bool Drained() { return g_queue.empty() && g_heldCount == 0; }

void OnWorldChange() { Clear(); }

void OnDisconnect() {
    bool dropped = false;
    for (uint32_t d : g_counters.dropped) dropped = dropped || d != 0;
    const coop::shots::LaneCounters& lane = coop::shots::detail::MutCounters();
    if (lane.reportsSent || lane.hitMsgsSent || g_counters.asks || dropped)
        UE_LOGI("shots: client sends end reports=%llu hit_msgs=%llu asks=%u entries=%u dropped(notAnnounced=%u full=%u "
                "notSent=%u noAim=%u shotDropped=%u)", static_cast<unsigned long long>(lane.reportsSent),
                static_cast<unsigned long long>(lane.hitMsgsSent), g_counters.asks, g_counters.entries,
                g_counters.dropped[0], g_counters.dropped[1], g_counters.dropped[2], g_counters.dropped[3],
                g_counters.dropped[4]);
    Clear();
    g_counters   = Counters{};
    g_reportsSaid = 0;
    g_hitsSaid    = 0;
    g_asksSaid    = 0;
    g_retiresSaid = 0;
    for (bool& b : g_dropSaid) b = false;
}

}  // namespace coop::shots::outbox
