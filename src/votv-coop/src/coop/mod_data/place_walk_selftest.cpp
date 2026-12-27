// coop/mod_data/place_walk_selftest.cpp -- the walk of cuts. For `bring`, `use` and `start`: the process dies
// after each of its writes, and each write fails in turn. After a death another account and other installs
// start, then this install again: it must end as an uncut run does. A failure either ends as if nothing was
// ordered, or a later start reaches the uncut end. A second game at every write never gets half a folder.

#include "selftest_world.h"

#include "coop/atomic_file/scratch_tree.h"
#include "ue_wrap/core/log.h"

#include <thread>

namespace coop::data_place::selftest {
namespace {

namespace rec = coop::place_record;
using Files = std::map<std::wstring, std::string>;

struct Scenario {
    const char* name;
    void (*setup)(const World&);  // ends with the change ordered
    bool fromMod;                 // the folder in force before is the mod's, else `chosen`
    bool toMod;                   // the folder in force after
    bool leftovers;               // the target holds leftovers, which go aside whatever happens next
    const char* kept;             // the set that must still lie somewhere
};

void BringOut(const World& w) {
    Seed(w.mod, "mine");
    SeedOthers(w.mod);
    Order(w.Of(), w.chosen, rec::How::Bring);
}

void BringBack(const World& w) {
    BringOut(w);
    Start(w.Of());
    coop::atomic_file::scratch::Put(std::filesystem::path(w.mod) / L"multivoid.ini", "old:multivoid.ini");
    Order(w.Of(), w.mod, rec::How::Bring);
}

void UseThere(const World& w) {
    Seed(w.mod, "mine");
    Seed(w.chosen, "theirs");
    Order(w.Of(), w.chosen, rec::How::Use);
}

void StartOver(const World& w) {
    BringOut(w);
    Start(w.Of());
    Order(w.Of(), w.mod, rec::How::Start);
}

const Scenario kScenarios[] = {
    {"bring", &BringOut, true, false, false, "mine"},
    {"bring back over leftovers", &BringBack, false, true, true, "mine"},
    {"use", &UseThere, true, false, false, "mine"},
    {"start", &StartOver, false, true, false, "mine"},
};

// What the two folders hold, outside their moved-<date> folders, and our record.
struct Picture {
    Files mod, chosen;
    Files record;  // ours alone: the others a walk makes have records of their own
    bool operator==(const Picture&) const = default;
};

Picture Take(const World& w) {
    Picture p{Live(w.mod), Live(w.chosen), Live((w.root / L"records").native())};
    p.record.erase(L"account.json");
    p.record.erase(L"neighbour-of-mod.json");
    p.record.erase(L"neighbour-of-chosen.json");
    return p;
}

// A start by someone else, after a death or beside a change: its folder is none, or a whole one.
bool Sound(const World& w, const Scenario& s, const State& seen) {
    if (seen.personal.empty()) return true;
    if (Complete(seen.personal)) return true;
    // `start` leaves the mod's folder as the player asked for it: with what it holds, which may be nothing.
    return !s.fromMod && s.toMod && !s.leftovers && seen.personal == w.mod;
}

Env AnotherAccount(const World& w) {
    Env env = w.Of(L"account");
    env.mutex += L".other";
    return env;
}

// Another account, and an install of its own mod folder for each of the two folders whose row names it.
bool Others(const World& w, const Scenario& s) {
    bool sound = Sound(w, s, Start(AnotherAccount(w)).state);
    for (const std::wstring* named : {&w.mod, &w.chosen}) {
        Env env = w.Of(named == &w.mod ? L"neighbour-of-mod" : L"neighbour-of-chosen");
        env.modDir = (w.root / L"elsewhere").native();
        env.at.mod = coop::place_rules::Canonical(env.modDir);
        env.mutex += L".other";
        std::error_code ec;
        std::filesystem::create_directories(env.modDir, ec);
        rec::Row row;
        row.personal = *named;
        PutRow(env, row);
        sound = sound && Sound(w, s, Start(env).state);
    }
    return sound;
}

bool Within(const Files& some, const Files& all) {
    for (const auto& [name, bytes] : some) {
        const auto it = all.find(name);
        if (it == all.end() || it->second != bytes) return false;
    }
    return true;
}

// Both folders as before the start: the source byte for byte, the target too, less leftovers that went aside.
bool AsBefore(const Scenario& s, const Picture& now, const Picture& before) {
    const Files& from = s.fromMod ? now.mod : now.chosen;
    const Files& to = s.fromMod ? now.chosen : now.mod;
    const Files& fromBefore = s.fromMod ? before.mod : before.chosen;
    const Files& toBefore = s.fromMod ? before.chosen : before.mod;
    if (from != fromBefore) return false;
    if (!s.leftovers) return to == toBefore;
    Files added = to;
    added.erase(coop::place_mark::kFileName);
    return Within(added, toBefore) && to.count(coop::place_mark::kFileName) == 1;
}

void Walk(Checks& check, const World& w, const Scenario& s) {
    const std::wstring& from = s.fromMod ? w.mod : w.chosen;
    const std::wstring& to = s.toMod ? w.mod : w.chosen;
    const std::string name(s.name);

    w.Clear();
    s.setup(w);
    const Picture before = Take(w);
    const Run uncut = Start(w.Of());
    const Picture end = Take(w);
    const int writes = uncut.writes;
    check(uncut.state.personal == to && uncut.state.trouble == Trouble::None && !uncut.state.changeFailed && writes > 1 &&
              Kept(w.root, s.kept) && !(before == end),
          (name + ": the uncut change does not end in the new place").c_str());
    check(Start(w.Of()).writes == 0 && Take(w) == end, (name + ": a second start changes a finished one").c_str());

    bool cuts = true, others = true, fails = true, kept = true;
    for (int k = 0; k < writes; ++k) {
        w.Clear();
        s.setup(w);
        Env dies = w.Of();
        dies.stopAfter = k;
        Start(dies);
        const Picture cut = Take(w);
        others = others && Others(w, s) && Take(w).mod == cut.mod && Take(w).chosen == cut.chosen;
        const Run again = Start(w.Of());
        cuts = cuts && again.state.personal == to && Take(w) == end;
        kept = kept && Kept(w.root, s.kept);
    }
    check(cuts, (name + ": a start after a cut does not end as an uncut one").c_str());
    check(others, (name + ": another install or account after a cut gets half a folder, or writes one").c_str());

    for (int k = 1; k <= writes; ++k) {
        w.Clear();
        s.setup(w);
        Env fail = w.Of();
        fail.failAt = k;
        const Run failed = Start(fail);
        kept = kept && Kept(w.root, s.kept);
        if (failed.state.changeFailed) {
            const Picture now = Take(w);
            const Run next = Start(w.Of());
            fails = fails && failed.state.personal == from && AsBefore(s, now, before) && next.state.personal == from &&
                    Take(w).mod == now.mod && Take(w).chosen == now.chosen && !next.state.changeFailed;
        } else {
            const Run next = Start(w.Of());
            fails = fails && next.state.personal == to && Take(w) == end;
        }
        kept = kept && Kept(w.root, s.kept);
    }
    check(fails, (name + ": a failed write leaves neither the old state nor, a start later, the new one").c_str());
    check(kept, (name + ": a file is nowhere after a cut or a failure").c_str());
}

// Two writes of a `bring` fail, the second on the way back from the first: the old folder's mark not restored,
// a removal not done. The player's files stay in force, then or a start later, and a file left in the new
// place stays marked as half brought.
void Twice(Checks& check, const World& w, const Scenario& s) {
    w.Clear();
    s.setup(w);
    const int writes = Start(w.Of()).writes;
    bool inForce = true, marked = true, kept = true;
    for (int k = 1; k <= writes; ++k) {
        // The second failure walks over every write of the way back, the old mark's restore among them.
        for (int j = 1, ran = k + 1; k + j <= ran; ++j) {
            w.Clear();
            s.setup(w);
            Env fail = w.Of();
            fail.failAt = k;
            fail.failAlso = k + j;
            const Run failed = Start(fail);
            ran = failed.writes;
            if (failed.state.changeFailed) {
                Files left = Live(w.chosen);
                left.erase(coop::place_mark::kFileName);
                marked = marked && (left.empty() || MarkOf(w.chosen) == coop::place_mark::Says::Taking);
            }
            const Run next = Start(w.Of());
            inForce = inForce && next.state.trouble == Trouble::None && Complete(next.state.personal);
            kept = kept && Kept(w.root, s.kept);
        }
    }
    const std::string name(s.name);
    check(inForce, (name + ": two failed writes leave the player's files out of force").c_str());
    check(marked, (name + ": a file left in the new place is not marked as half brought").c_str());
    check(kept, (name + ": a file is nowhere after two failed writes").c_str());
}

// Before every write of a change a second game starts: one of this session, which waits for the record's lock;
// one of another session on the same record; and another account.
void Second(Checks& check, const World& w, const Scenario& s) {
    w.Clear();
    s.setup(w);
    bool busy = true, sound = true;
    int seen = 0;
    Env first = w.Of();
    first.beforeWrite = [&] {
        ++seen;
        std::thread([&] {
            const ue_wrap::log::Capture held;  // capture is per thread: the second games' lines are no finding
            const Files mod = Live(w.mod), chosen = Live(w.chosen);
            Env same = w.Of();
            same.startWaitMs = 0;
            const State waited = Start(same).state;
            busy = busy && waited.personal.empty() && waited.trouble == Trouble::Busy;
            Env session = w.Of();
            session.mutex += L".session";
            sound = sound && Sound(w, s, Start(session).state) && Sound(w, s, Start(AnotherAccount(w)).state);
            sound = sound && Live(w.mod) == mod && Live(w.chosen) == chosen;
        }).join();
    };
    const Run run = Start(first);
    const std::string name(s.name);
    check(busy && seen > 1 && run.state.personal == (s.toMod ? w.mod : w.chosen),
          (name + ": a second game of this session does not wait out the change").c_str());
    check(sound, (name + ": a second game beside a change gets half a folder, or writes one").c_str());
}

}  // namespace

void RunWalkCases(Checks& check, const std::filesystem::path& scratch) {
    const World w(scratch / L"walk");
    for (const Scenario& s : kScenarios) {
        Walk(check, w, s);
        Second(check, w, s);
    }
    Twice(check, w, kScenarios[0]);
    check(!w.stuck, "a walk left its scratch world held");
}

}  // namespace coop::data_place::selftest
