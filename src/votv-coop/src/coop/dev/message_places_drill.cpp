// coop/dev/message_places_drill.cpp -- see coop/dev/message_places_drill.h. The shared state and the host's half; the
// clients' halves are in message_places_drill_peers.cpp.

#include "coop/dev/message_places_drill.h"

#include "message_places_drill_detail.h"  // co-located private header

#include "coop/cheats/cheat_rights.h"
#include "coop/cheats/cheat_told.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <vector>

namespace coop::dev::message_places_drill {
namespace {

namespace CR = ::coop::config_registry;
namespace DC = coop::dev::drill_chat;
namespace HF = coop::hint_feed;
namespace RV = coop::rig_verdict;
namespace TD = coop::cheats::cheat_told;
using namespace detail;

constexpr const char* kTag = "msgplace";
constexpr uint64_t kBoundMs = 60000;       // a wait with no event past this is INVALID, never a verdict
constexpr uint64_t kPollMs = 250;
constexpr uint64_t kWitnessWaitMs = 5000;  // HOST: a record's FAIL is decided; A has this long to judge its own side

constexpr const char* kStepNames[] = {
    "start",
    "the rule reaching the host's feed", "A's join", "B's first join", "A sees the rule back on", "B's second join",
    "A's rest lines", "B's first cheat", "A after the first cheat", "B's second cheat", "A after the second cheat",
    "B's join line at A", "the join rule back on", "B's rejoin line", "the host's word for the rest lines",
    "the host rest row hidden", "the rule on", "the rule off",
    "A's join line at B", "the first cheat's word", "the second cheat's word",
    "done",
};
static_assert(sizeof(kStepNames) / sizeof(kStepNames[0]) == static_cast<size_t>(Step::Done) + 1, "a name per step");

Step     g_step = Step::Start;
uint64_t g_boundFromMs = 0;   // 0: the step's bound is not running
uint64_t g_nextPollMs = 0;
bool     g_bOut = false;                  // HOST: B's first life has been taken out
uint64_t g_cheatBase = 0, g_sentBase = 0; // HOST: its cheat lines and notices before B's next cheat
std::string g_recordFail;                 // HOST: the record's decided FAIL, said once A has judged
uint64_t g_recordFailMs = 0;

bool Armed() {
    static const bool on = coop::config::ResolveFlag(CR::rows::message_places_drill);
    return on;
}

const char* NameOf(Step s) { return kStepNames[static_cast<size_t>(s)]; }

// The host's two rules are set for the session only: a client's FAIL ends the run while the host still holds one, and a
// session's value never reaches the ini.
void RestoreRows() {
    if (g_held.joins) coop::config::SetForSession(CR::rows::chat_joins, "1");
    if (g_held.cheats) coop::config::SetForSession(CR::rows::chat_player_cheats, "0");
    if (g_held.rest) coop::config::ResetValue(CR::rows::ui_messages_host_rest);
    if (g_held.popups) {
        coop::config::ResetValue(CR::rows::ui_messages_joins);
        coop::config::ResetValue(CR::rows::ui_messages_cheats);
    }
    g_held = Held{};
}

}  // namespace

namespace detail {

Held g_held;

Step Current() { return g_step; }

void Go(Step s) {
    g_step = s;
    g_boundFromMs = 0;
    UE_LOGI("msgplace: next: %s", NameOf(s));
}

void Unbound() { g_boundFromMs = 0; }

void Bound() {
    const uint64_t now = ::GetTickCount64();
    if (!g_boundFromMs) g_boundFromMs = now;
    if (now - g_boundFromMs > kBoundMs)
        End(RV::Outcome::Invalid, "60 s with no event while waiting for %s", NameOf(g_step));
}

void End(RV::Outcome o, const char* fmt, ...) {
    char why[360];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    RestoreRows();
    UE_LOGI("msgplace: ended at '%s': %s", NameOf(g_step), why);
    RV::Say(kTag, o, "%s", why);
    g_step = Step::Done;
}

void HalfDone() {
    RestoreRows();
    Go(Step::Done);
}

HF::KindTally Tally(HF::Kind k) { return HF::Read().byKind[static_cast<size_t>(k)]; }
uint64_t Said(const HF::KindTally& t) { return t.popup + t.chat + t.hidden + t.silenced; }

std::string Counts(const HF::KindTally& t) {
    char buf[120];
    std::snprintf(buf, sizeof(buf), "popup %llu, chat %llu, hidden %llu, silenced %llu",
                  static_cast<unsigned long long>(t.popup), static_cast<unsigned long long>(t.chat),
                  static_cast<unsigned long long>(t.hidden), static_cast<unsigned long long>(t.silenced));
    return buf;
}

}  // namespace detail

namespace {

uint64_t NewestSent() {
    uint64_t newest = 0;
    TD::ForEachSent([&](const TD::SentNotice& n) { newest = n.seq; });
    return newest;
}

std::vector<TD::SentNotice> SentSince(uint64_t seq) {
    std::vector<TD::SentNotice> out;
    TD::ForEachSent([&](const TD::SentNotice& n) {
        if (n.seq > seq) out.push_back(n);
    });
    return out;
}

std::string Slots(uint16_t mask) {
    std::string out;
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot)
        if (mask & (1u << slot)) out += " " + std::to_string(slot);
    return out.empty() ? std::string(" none") : out;
}

bool Seated(const coop::net::Session& s, int slot) {
    return s.IsSlotConnected(slot) || coop::roster_ledger::Occupied(slot);
}

// ---- the host ---------------------------------------------------------------------------------------------------

void HostStart(coop::net::Session& s) {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (Seated(s, slot)) {
            End(RV::Outcome::Invalid, "slot %d is already seated, so chat.joins went off too late", slot);
            return;
        }
    }
    if (Pinned(coop::config::SetForSession(CR::rows::chat_joins, "0"), g_held.joins)) Go(Step::HostSilenced);
}

// The first cheat was told at the host, so its send is decided: with the rule off the record holds no notice.
void HostFirstCheat() {
    const std::vector<TD::SentNotice> sent = SentSince(g_sentBase);
    if (!sent.empty()) {
        const TD::SentNotice& n = sent.front();
        char why[200];
        std::snprintf(why, sizeof(why), "slot %u's cheat was sent with chat.player_cheats off, to slots%s, the cheater's "
                      "own slot %u %s", static_cast<unsigned>(n.slot), Slots(n.receivers).c_str(),
                      static_cast<unsigned>(n.slot), (n.receivers & (1u << n.slot)) ? "among them" : "not among them");
        UE_LOGW("msgplace: FAIL record: %s", why);
        g_recordFail = why;
        g_recordFailMs = ::GetTickCount64();
    }
    // A judges its own side.
    if (Pinned(coop::config::SetForSession(CR::rows::chat_player_cheats, "1"), g_held.cheats)) Go(Step::HostWaitA5);
}

// The second cheat, with the rule on: one notice about B, to A and not to B.
void HostSecondCheat() {
    const std::vector<TD::SentNotice> sent = SentSince(g_sentBase);
    if (sent.size() != 1 || sent[0].slot != kSlotB || !(sent[0].receivers & (1u << kSlotA)) ||
        (sent[0].receivers & (1u << kSlotB))) {
        End(RV::Outcome::Fail, "the second cheat's record holds %zu notices, the first about slot %d to slots%s",
            sent.size(), sent.empty() ? -1 : static_cast<int>(sent[0].slot),
            sent.empty() ? " none" : Slots(sent[0].receivers).c_str());
        return;
    }
    coop::config::SetForSession(CR::rows::chat_player_cheats, "0");
    g_held.cheats = false;
    Go(Step::HostWaitA6);
}

void HostCheat(const char* go, Step next) {
    g_cheatBase = Said(Tally(HF::Kind::PlayerCheat));
    g_sentBase = NewestSent();
    DC::Say(go);
    Go(next);
}

void HostTick(coop::net::Session& s) {
    switch (g_step) {
    case Step::Start:
        HostStart(s);
        return;
    case Step::HostSilenced:
        if (HF::PlaceNow(HF::Kind::Join) == HF::Place::Silenced) Go(Step::HostJoinA);
        else Bound();
        return;
    case Step::HostJoinA: {
        const HF::KindTally c = Tally(HF::Kind::Connecting), j = Tally(HF::Kind::Join);
        if (c.popup + c.chat + j.popup + j.chat != 0)
            End(RV::Outcome::Fail, "the host showed a join line with chat.joins off (connecting %s; join %s)",
                Counts(c).c_str(), Counts(j).c_str());
        else if (c.silenced && j.silenced) Go(Step::HostWaitBoth);
        else if (s.IsSlotWorldReady(kSlotA)) Bound();
        return;
    }
    case Step::HostWaitBoth:
        if (DC::SeenHas(kA1) && DC::SeenHas(kB1)) {
            coop::config::SetForSession(CR::rows::chat_joins, "1");
            g_held.joins = false;
            Go(Step::HostWaitA2);
        } else if (s.IsSlotWorldReady(kSlotB)) {
            Bound();
        }
        return;
    case Step::HostWaitA2:
        if (DC::SeenHas(kA2)) {
            UE_LOGI("msgplace: REJOIN");
            Go(Step::HostRejoin);
        } else {
            Bound();
        }
        return;
    case Step::HostRejoin:
        if (DC::SeenHas(kA3) && DC::SeenHas(kB3)) {
            DC::Say(kGoRest);
            Go(Step::HostWaitA4);
            return;
        }
        if (!g_bOut && !Seated(s, kSlotB)) {
            g_bOut = true;
            Unbound();   // the second life's boot is the rig's to watch; the bound starts at its world
        }
        if (!g_bOut || s.IsSlotWorldReady(kSlotB)) Bound();
        return;
    case Step::HostWaitA4:
        if (!DC::SeenHas(kA4)) {
            Bound();
        } else if (coop::config::ResolveFlag(CR::rows::chat_player_cheats)) {
            End(RV::Outcome::Invalid, "chat.player_cheats is already on");
        } else if (!coop::cheats::rights::SenderMayCheat(s, kSlotB)) {
            End(RV::Outcome::Invalid, "B may not cheat here (the run sets net.allow_player_cheats=yes)");
        } else {
            HostCheat(kGoCheat1, Step::HostCheat1);
        }
        return;
    case Step::HostCheat1:
        if (Said(Tally(HF::Kind::PlayerCheat)) > g_cheatBase) HostFirstCheat();
        else Bound();
        return;
    case Step::HostWaitA5:
        if (!g_recordFail.empty()) {
            if (DC::SeenHas(kA5) || ::GetTickCount64() - g_recordFailMs > kWitnessWaitMs)
                End(RV::Outcome::Fail, "record: %s", g_recordFail.c_str());
        } else if (DC::SeenHas(kA5)) {
            HostCheat(kGoCheat2, Step::HostCheat2);
        } else {
            Bound();
        }
        return;
    case Step::HostCheat2:
        if (Said(Tally(HF::Kind::PlayerCheat)) > g_cheatBase) HostSecondCheat();
        else Bound();
        return;
    case Step::HostWaitA6:
        if (DC::SeenHas(kA6))
            End(RV::Outcome::Pass, "the host's join rule, A's hidden save lines and the cheat line's rule each held");
        else Bound();
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!Armed() || Current() == Step::Done || !s) return;
    const bool host = s->role() == coop::net::Role::Host;
    if (host ? !s->running() : !s->connected()) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextPollMs) return;
    g_nextPollMs = now + kPollMs;
    DC::SeenHas(kGoRest);   // the first read starts the record of the rows this peer sees
    if (host) {
        HostTick(*s);
        return;
    }
    const int slot = coop::players::Registry::Get().LocalPeerId();
    if (slot == coop::players::kPeerIdUnknown || slot == 0) return;
    if (slot == kSlotA) ATick();
    else if (slot == kSlotB) BTick();
    else End(RV::Outcome::Invalid, "this client holds slot %d; the drill knows A in slot 1 and B in slot 2", slot);
}

void OnSessionEnd() {
    if (!Armed() || Current() == Step::Start || Current() == Step::Done) return;
    End(RV::Outcome::Invalid, "the session ended before the verdict");
}

}  // namespace coop::dev::message_places_drill
