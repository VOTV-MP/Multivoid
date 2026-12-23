// coop/cheats/cheat_told.cpp -- see coop/cheats/cheat_told.h.

#include "coop/cheats/cheat_told.h"

#include "coop/net/net_clock.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <vector>

namespace coop::cheats::cheat_told {
namespace {

using coop::net::CheatOp;

Runs g_runs;   // game thread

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
            l10n::Fmt(line, sizeof(line), l10n::T("%1$s triggered the event %2$s"), nick.c_str(), t.name.c_str());
            break;
        default: return std::string();
    }
    return line;
}

void Tell(const std::string& nick, const Told& t) {
    coop::hint_feed::Say(Line(nick, t), coop::hint_feed::Kind::PlayerCheat);
}

// A run whose player is still in his slot.
void TellSeated(void*, const Told& t) { Tell(coop::text::ToUtf8(coop::roster_ledger::DisplayName(t.slot)), t); }

// A leaver's run; `ctx` is the name his row had.
void TellLeaver(void* ctx, const Told& t) { Tell(*static_cast<const std::string*>(ctx), t); }

// The nick is the outgoing row's: the slot holds nobody, or the next player, by now.
void OnSlotReplaced(int slot, const coop::roster_ledger::Row& outgoing, const coop::roster_ledger::Row& /*incoming*/) {
    if (!outgoing.occupied() || slot == 0) return;
    std::string nick = outgoing.nick.empty() ? std::string(l10n::T("Remote player")) : coop::text::ToUtf8(outgoing.nick);
    g_runs.Close(slot, &TellLeaver, &nick);
}

}  // namespace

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

void Install() { coop::roster_ledger::SubscribeSlotReplaced(&OnSlotReplaced); }

void Ran(uint8_t slot, const Request& r, const Outcome& o) {
    UE_ASSERT_GAME_THREAD("cheat_told::Ran");
    Told one;
    one.slot = slot;
    one.op = r.op;
    if (r.op != CheatOp::Points) one.name = r.name;
    if (r.op == CheatOp::SpawnItem) one.count = o.done;
    if (r.op == CheatOp::Points) one.points = o.points;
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
        ok(said.size() == 1 && said[0].op == CheatOp::Event && said[0].count == 0, "a leave tells the run, an event once");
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

        if (failed == 0) UE_LOGI("cheat_told selftest: ALL PASS (%d checks)", checks);
        else UE_LOGE("cheat_told selftest: %d/%d checks FAILED", failed, checks);
        return failed == 0;
    }();
    return s_passed;
}

}  // namespace coop::cheats::cheat_told
