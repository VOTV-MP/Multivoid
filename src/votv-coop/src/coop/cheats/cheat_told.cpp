// coop/cheats/cheat_told.cpp -- see coop/cheats/cheat_told.h.

#include "coop/cheats/cheat_told.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstring>
#include <vector>

namespace coop::cheats::cheat_told {
namespace {

using coop::net::CheatOp;

std::atomic<coop::net::Session*> g_session{nullptr};
Runs       g_runs;   // game thread
SentNotice g_sent[kSentKept];
uint64_t   g_sentSeq = 0;

// What a run says, in this machine's language.
std::string Line(const std::string& nick, const Told& t) {
    char line[256];
    switch (t.op) {
        case CheatOp::SpawnItem:
            l10n::Fmt(line, sizeof(line), l10n::T("%1$s spawned %2$d x %3$s"), nick.c_str(), t.count, t.name.c_str());
            break;
        case CheatOp::Points:
            if (t.points >= 0)
                l10n::Fmt(line, sizeof(line), l10n::T("%1$s added %2$d points"), nick.c_str(), t.points);
            else
                l10n::Fmt(line, sizeof(line), l10n::T("%1$s removed %2$d points"), nick.c_str(), -t.points);
            break;
        case CheatOp::Event:
            if (t.count > 1)
                l10n::Fmt(line, sizeof(line), l10n::T("%1$s triggered the event %2$s %3$d times"), nick.c_str(),
                          t.name.c_str(), t.count);
            else
                l10n::Fmt(line, sizeof(line), l10n::T("%1$s triggered the event %2$s"), nick.c_str(), t.name.c_str());
            break;
        default: return std::string();
    }
    return line;
}

// HOST: the run's facts to the other clients. The rule is read as the run is told, so with it off no client learns of
// it. The red arm (dev row cheat_notice_always) ignores the rule and leaves nobody out.
// The notice carries a slot, not a name, as MTA's quit packet carries an id (CPacketHandler.cpp, Packet_PlayerQuit).
void Send(const Told& t) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    static const bool s_always = coop::config::ResolveFlag(coop::config_registry::rows::cheat_notice_always);
    if (!s_always && !coop::config::ResolveFlag(coop::config_registry::rows::chat_player_cheats)) return;
    coop::net::CheatNoticePayload p{};
    p.points = t.points;
    p.count = static_cast<uint16_t>(t.count);
    p.slot = t.slot;
    p.op = static_cast<uint8_t>(t.op);
    std::memcpy(p.name, t.name.data(), t.name.size() < sizeof(p.name) ? t.name.size() : sizeof(p.name) - 1);
    uint16_t receivers = 0;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if ((slot == t.slot && !s_always) || !s->IsSlotWorldReady(slot)) continue;
        if (s->SendReliableToSlot(slot, coop::net::ReliableKind::CheatNotice, &p, sizeof(p)))
            receivers = static_cast<uint16_t>(receivers | (1u << slot));
    }
    ++g_sentSeq;
    g_sent[g_sentSeq % kSentKept] = SentNotice{g_sentSeq, t.slot, receivers};
}

void SayLine(const std::string& nick, const Told& t) {
    coop::hint_feed::Say(Line(nick, t), coop::hint_feed::Kind::PlayerCheat);
}

// HOST: a run that is over, in its own feed and to the others.
void Tell(const std::string& nick, const Told& t) {
    SayLine(nick, t);
    Send(t);
}

std::string SeatedNick(int slot) { return coop::text::ToUtf8(coop::roster_ledger::DisplayName(slot)); }

// A run whose player is still in his slot.
void TellSeated(void*, const Told& t) { Tell(SeatedNick(t.slot), t); }

// A leaver's run; `ctx` is the name his row had.
void TellLeaver(void* ctx, const Told& t) { Tell(*static_cast<const std::string*>(ctx), t); }

// The nick is the outgoing row's: the slot holds nobody, or the next player, by now.
void OnSlotReplaced(int slot, const coop::roster_ledger::Row& outgoing, const coop::roster_ledger::Row& /*incoming*/) {
    if (!outgoing.occupied() || slot == 0) return;
    std::string nick = outgoing.nick.empty() ? std::string(l10n::T("Remote player")) : coop::text::ToUtf8(outgoing.nick);
    g_runs.Close(slot, &TellLeaver, &nick);
}

}  // namespace

// MTA prints a line at once and counts repeats (reference/mtasa-blue/Shared/sdk/CDuplicateLineFilter.h:37); ours
// waits: the feed holds 3 rows.
void Runs::Add(const Told& one, uint64_t nowMs, ToldFn told, void* ctx) {
    if (one.slot >= coop::players::kMaxPeers) return;
    Run& run = runs_[one.slot];
    const int units = one.op == CheatOp::SpawnItem ? one.count : 1;
    if (run.open && (run.facts.op != one.op || run.facts.name != one.name || (run.facts.points < 0) != (one.points < 0) ||
                     nowMs - run.lastMs >= kQuietMs || nowMs - run.openedMs >= kRunMs || run.units + units > kCheatToldMax))
        Close(one.slot, told, ctx);
    if (!run.open) {
        run.open = true;
        run.facts = one;
        run.units = units;
        run.openedMs = nowMs;
        ++open_;
    } else {
        run.facts.count += one.count;
        run.facts.points += one.points;
        run.units += units;
    }
    run.lastMs = nowMs;
}

void Runs::Tick(uint64_t nowMs, ToldFn told, void* ctx) {
    for (int slot = 0; open_ > 0 && slot < coop::players::kMaxPeers; ++slot)
        if (runs_[slot].open && nowMs - runs_[slot].lastMs >= kQuietMs) Close(slot, told, ctx);
}

void Runs::Close(int slot, ToldFn told, void* ctx) {
    if (slot < 0 || slot >= coop::players::kMaxPeers || !runs_[slot].open) return;
    runs_[slot].open = false;
    --open_;
    told(ctx, runs_[slot].facts);
}

void Runs::Clear() {
    for (Run& run : runs_) run.open = false;
    open_ = 0;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::roster_ledger::SubscribeSlotReplaced(&OnSlotReplaced);
}

bool CheatNoticeValid(const coop::net::CheatNoticePayload& p, uint8_t ownSlot) {
    if (p.slot < 1 || p.slot >= coop::players::kMaxPeers || p.slot == ownSlot) return false;
    const size_t len = strnlen(p.name, sizeof(p.name));
    if (len == sizeof(p.name) || !PrintableAscii(p.name, len)) return false;
    constexpr int32_t kMostMoved = kCheatToldMax * coop::net::kCheatMaxPoints;
    switch (static_cast<CheatOp>(p.op)) {
        case CheatOp::SpawnItem: return p.count >= 1 && p.count <= kCheatToldMax && p.points == 0 && len > 0;
        case CheatOp::Points:
            for (const char c : p.name)
                if (c != 0) return false;
            return p.count == 0 && p.points != 0 && p.points >= -kMostMoved && p.points <= kMostMoved;
        case CheatOp::Event: return p.count >= 1 && p.count <= kCheatToldMax && p.points == 0 && len > 0;
        default: return false;
    }
}

void OnNotice(const coop::net::CheatNoticePayload& p) {
    UE_ASSERT_GAME_THREAD("cheat_told::OnNotice");
    if (!CheatNoticeValid(p, coop::players::Registry::Get().LocalPeerId())) {
        UE_LOGW("cheats: a malformed CheatNotice dropped (op %u, slot %u, count %u)", static_cast<unsigned>(p.op),
                static_cast<unsigned>(p.slot), static_cast<unsigned>(p.count));
        return;
    }
    if (!coop::roster_ledger::Occupied(p.slot)) {
        UE_LOGW("cheats: a CheatNotice about slot %u, which nobody holds here -- dropped", static_cast<unsigned>(p.slot));
        return;
    }
    Told t;
    t.slot = p.slot;
    t.op = static_cast<CheatOp>(p.op);
    t.name.assign(p.name, strnlen(p.name, sizeof(p.name)));
    t.count = p.count;
    t.points = p.points;
    SayLine(SeatedNick(t.slot), t);
}

void ForEachSent(const std::function<void(const SentNotice&)>& fn) {
    for (uint64_t seq = g_sentSeq > kSentKept ? g_sentSeq - kSentKept + 1 : 1; seq <= g_sentSeq; ++seq)
        fn(g_sent[seq % kSentKept]);
}

void Ran(uint8_t slot, const Request& r, const Outcome& o) {
    UE_ASSERT_GAME_THREAD("cheat_told::Ran");
    Told one;
    one.slot = slot;
    one.op = r.op;
    switch (r.op) {
        case CheatOp::SpawnItem:
            one.name = o.name;
            one.count = o.done;
            break;
        case CheatOp::Points: one.points = o.points; break;
        case CheatOp::Event:
            one.name = r.name;
            one.count = 1;
            break;
    }
    g_runs.Add(one, coop::net::NowMs(), &TellSeated, nullptr);
}

void Tick() {
    if (g_runs.Open() == 0) return;
    g_runs.Tick(coop::net::NowMs(), &TellSeated, nullptr);
}

void DropOpenRuns() { g_runs.Clear(); }

bool RunSelftest() {
    static const bool s_passed = [] {
        int checks = 0, failed = 0;
        auto ok = [&](bool cond, const char* what) {
            ++checks;
            if (!cond) {
                ++failed;
                UE_LOGE("cheat_told selftest: FAIL -- %s", what);
            }
        };
        std::vector<Told> said;
        const ToldFn keep = [](void* ctx, const Told& t) { static_cast<std::vector<Told>*>(ctx)->push_back(t); };
        const auto spawn = [](uint8_t slot, const char* name, int count) {
            Told t;
            t.slot = slot;
            t.name = name;
            t.count = count;
            return t;
        };
        const auto points = [](uint8_t slot, int amount) {
            Told t;
            t.slot = slot;
            t.op = CheatOp::Points;
            t.points = amount;
            return t;
        };
        const auto event = [](uint8_t slot, const char* name) {
            Told t;
            t.slot = slot;
            t.op = CheatOp::Event;
            t.name = name;
            t.count = 1;
            return t;
        };

        Runs held;   // a held button
        for (uint64_t at = 0; at <= 400; at += 200) held.Add(spawn(1, "crowbar", 1), at, keep, &said);
        held.Tick(400 + kQuietMs - 1, keep, &said);
        ok(said.empty(), "a held button is not told while it is held");
        held.Tick(400 + kQuietMs, keep, &said);
        ok(said.size() == 1 && said[0].count == 3 && said[0].slot == 1 && held.Open() == 0, "a held button is one line");

        said.clear();   // another name, another op, the other sign; another player's run stays
        Runs change;
        change.Add(spawn(2, "battery", 1), 0, keep, &said);
        change.Add(spawn(1, "crowbar", 2), 0, keep, &said);
        change.Add(spawn(1, "battery", 1), 100, keep, &said);
        ok(said.size() == 1 && said[0].name == "crowbar" && said[0].count == 2, "another name tells the run");
        change.Add(points(1, 5), 200, keep, &said);
        ok(said.size() == 2 && said[1].name == "battery", "another op tells the run");
        change.Add(points(1, 7), 300, keep, &said);
        change.Add(points(1, -3), 400, keep, &said);
        ok(said.size() == 3 && said[2].points == 12 && said[2].count == 0, "points add up, the other sign tells them");
        change.Add(event(1, "ariral"), 500, keep, &said);
        change.Add(event(1, "ariral"), 600, keep, &said);
        ok(said.size() == 4 && said[3].points == -3, "an event tells the points");
        ok(change.Open() == 2, "one run a player");

        said.clear();   // a leave
        change.Close(1, keep, &said);
        ok(said.size() == 1 && said[0].op == CheatOp::Event && said[0].count == 2, "a leave tells the run and an event's times");
        change.Close(1, keep, &said);
        change.Clear();
        change.Tick(100000, keep, &said);
        ok(said.size() == 1 && change.Open() == 0, "a told or dropped run is not told again");

        said.clear();   // the bounds live in the add, so no tick is driven
        Runs aged;
        for (uint64_t at = 0; at <= kRunMs; at += kQuietMs / 2) aged.Add(spawn(1, "crowbar", 1), at, keep, &said);
        ok(said.size() == 1 && said[0].count == static_cast<int>(kRunMs / (kQuietMs / 2)), "a run takes nothing at its age");
        Runs full;
        said.clear();
        for (uint64_t at = 0; at <= 400; at += 100) full.Add(spawn(1, "crowbar", 10), at, keep, &said);
        ok(said.size() == 1 && said[0].count == kCheatToldMax, "a run holds no more than its bound");
        Runs late;
        said.clear();
        late.Add(spawn(1, "crowbar", 1), 0, keep, &said);
        late.Add(spawn(1, "crowbar", 1), kQuietMs, keep, &said);
        ok(said.size() == 1 && said[0].count == 1 && late.Open() == 1, "a quiet run is closed by the next add too");

        // CheatNoticeValid: one valid payload per op, then one malformed payload per check, as slot 2 reads them.
        const auto notice = [](CheatOp op, uint8_t slot, int count, int points, const char* name) {
            coop::net::CheatNoticePayload p{};
            p.op = static_cast<uint8_t>(op);
            p.slot = slot;
            p.count = static_cast<uint16_t>(count);
            p.points = points;
            std::memcpy(p.name, name, strnlen(name, sizeof(p.name)));
            return p;
        };
        const auto good = [](const coop::net::CheatNoticePayload& p) { return CheatNoticeValid(p, 2); };
        constexpr int kMost = kCheatToldMax * coop::net::kCheatMaxPoints;
        ok(good(notice(CheatOp::SpawnItem, 1, kCheatToldMax, 0, "crowbar")), "a spawn line is taken");
        ok(good(notice(CheatOp::Points, 1, 0, -kMost, "")), "a points line is taken");
        ok(good(notice(CheatOp::Event, coop::players::kMaxPeers - 1, kCheatToldMax, 0, "ariral")), "an event line is taken");
        ok(!good(notice(static_cast<CheatOp>(0), 1, 0, 0, "x")) && !good(notice(static_cast<CheatOp>(4), 1, 0, 0, "x")),
           "an unknown op is refused");
        ok(!good(notice(CheatOp::Event, 0, 1, 0, "ariral")), "the host's slot is refused");
        ok(!good(notice(CheatOp::Event, coop::players::kMaxPeers, 1, 0, "ariral")), "a slot past the last is refused");
        ok(!good(notice(CheatOp::Event, 2, 1, 0, "ariral")), "the reader's own slot is refused");
        ok(!good(notice(CheatOp::SpawnItem, 1, 0, 0, "crowbar")) &&
               !good(notice(CheatOp::SpawnItem, 1, kCheatToldMax + 1, 0, "crowbar")),
           "a spawn's count out of a run's is refused");
        ok(!good(notice(CheatOp::Event, 1, 0, 0, "ariral")) &&
               !good(notice(CheatOp::Event, 1, kCheatToldMax + 1, 0, "ariral")),
           "an event's count out of a run's is refused");
        ok(!good(notice(CheatOp::Points, 1, 1, 5, "")), "a count on a points line is refused");
        ok(!good(notice(CheatOp::Points, 1, 0, 0, "")) && !good(notice(CheatOp::Points, 1, 0, kMost + 1, "")) &&
               !good(notice(CheatOp::Points, 1, 0, -kMost - 1, "")),
           "points of nothing or past a run's are refused");
        ok(!good(notice(CheatOp::SpawnItem, 1, 1, 5, "crowbar")) && !good(notice(CheatOp::Event, 1, 1, 5, "ariral")),
           "points without a points line are refused");
        coop::net::CheatNoticePayload endless = notice(CheatOp::Event, 1, 1, 0, "ariral");
        std::memset(endless.name, 'a', sizeof(endless.name));
        ok(!good(endless), "a name that does not end is refused");
        ok(!good(notice(CheatOp::Event, 1, 1, 0, "ari\nral")), "a name that is not text is refused");
        ok(!good(notice(CheatOp::SpawnItem, 1, 1, 0, "")) && !good(notice(CheatOp::Event, 1, 1, 0, "")),
           "a spawn or an event without a name is refused");
        coop::net::CheatNoticePayload named = notice(CheatOp::Points, 1, 0, 5, "");
        named.name[1] = 'x';
        ok(!good(notice(CheatOp::Points, 1, 0, 5, "x")) && !good(named), "a points line with a name is refused");

        if (failed == 0) UE_LOGI("cheat_told selftest: ALL PASS (%d checks)", checks);
        else UE_LOGE("cheat_told selftest: %d/%d checks FAILED", failed, checks);
        return failed == 0;
    }();
    return s_passed;
}

}  // namespace coop::cheats::cheat_told
