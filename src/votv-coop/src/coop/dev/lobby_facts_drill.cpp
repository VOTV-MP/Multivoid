// coop/dev/lobby_facts_drill.cpp -- see coop/dev/lobby_facts_drill.h.

#include "coop/dev/lobby_facts_drill.h"

#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/announce_facts.h"
#include "coop/net/lobby_client.h"
#include "coop/net/lobby_detail.h"
#include "coop/net/lobby_find.h"
#include "coop/net/master_slots.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/host_state.h"
#include "coop/session/session_manager.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

namespace coop::dev::lobby_facts_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace CR = coop::config_registry;
namespace sm = coop::session_manager;
namespace LD = coop::net::lobby_detail;
namespace LF = coop::net::lobby_find;
using Row = coop::net::lobby::LobbyRow;

constexpr const char* kTag = "lobby-facts";
// Bounds, each an INVALID and never a FAIL: the host's listing, a beat or two, a join, a detail answer.
constexpr int kListedSec = 360;
constexpr int kRowSec = 150;
constexpr int kJoinSec = 480;
constexpr int kDetailSec = 150;
constexpr int kFindSec = 30;
constexpr int kBeatSec = 90;
constexpr int64_t kSlackMs = 35000;       // one beat and the round trip: what a seconds-in-game may be off by
constexpr int kRefreshMs = 5000;          // the list is asked this often while a step waits on it, as an open browser asks
constexpr int64_t kFlipAskMs = 5000;      // step 5: the cheats switch asks for a beat within this
constexpr uint64_t kCheatsReads = 3;      // step 5: list reads after the signal, the last of which must show the word
constexpr int kCheatsSec = 60;
constexpr const char* kFlipFailed = "F";  // the host's `cheats_flip` signal when it judged step 5 failed
// The master serves the list from a body it built up to this long before (LOBBIES_CACHE_TTL, server/src/lobby.rs).
constexpr int kListCacheMs = 5000;
constexpr const char* kGuestTag = "guest ";   // the host's `guest_beat` signal: this, then the nick it stored
constexpr size_t kGuestTagLen = 6;
constexpr int kLettersMax = 3;            // a find is made by this many leading letters of a nick

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

template <class Fn>
bool OnGT(Fn&& fn) {
    return ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) == 1;
}

std::string MasterUrl() { return coop::net::master_slots::Selected().url; }

// A nick as the master hands it back: through the same filter the list's and the detail's texts go through.
std::string Shown(const std::string& raw) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(raw.data(), raw.size(), &wide)) return std::string();
    return coop::text::ToUtf8(coop::text::FilterNameChars(wide));
}

// The first `kLettersMax` characters of a nick (a surrogate pair is one); empty when it has fewer.
std::string Letters(const std::string& nick) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(nick.data(), nick.size(), &wide)) return std::string();
    std::wstring cut;
    int chars = 0;
    for (const wchar_t c : wide) {
        const bool low = c >= 0xDC00 && c <= 0xDFFF;
        if (!low && chars == kLettersMax) break;
        if (!low) ++chars;
        cut.push_back(c);
    }
    return chars == kLettersMax ? coop::text::ToUtf8(cut) : std::string();
}

std::string Lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// ---- the client ----

// The wall clock, which two processes of one machine share; the steady clocks are each process's own count, and the stamps
// cross the can as an age plus this, so no shared steady epoch is assumed.
int64_t SystemMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// How long ago the seat a host stamped was taken, at `replySysMs`, from the stamp's text (the age at the mark, the wall
// clock at the mark). False when the text is no stamp.
bool SecondsSinceStamp(const std::string& text, int64_t replySysMs, int64_t& seconds) {
    char* mid = nullptr;
    const long long age = std::strtoll(text.c_str(), &mid, 10);
    if (mid == text.c_str() || *mid != ' ') return false;
    char* end = nullptr;
    const long long sysAtMark = std::strtoll(mid + 1, &end, 10);
    if (end == mid + 1 || *end != '\0') return false;
    seconds = (age + (replySysMs - sysAtMark)) / 1000;
    return true;
}

// The host's `beat_facts` signal: the day, mode, custom flag and cheats word of the beat the master answered, four integers
// and a space between each. False when the text is anything else.
bool ParseBeatSignal(const std::string& text, int& day, int& mode, int& custom, int& cheats) {
    const char* at = text.c_str();
    int* const out[4] = {&day, &mode, &custom, &cheats};
    for (int i = 0; i < 4; ++i) {
        char* end = nullptr;
        const long v = std::strtol(at, &end, 10);
        if (end == at || (i < 3 && *end != ' ') || (i == 3 && *end != '\0')) return false;
        *out[i] = static_cast<int>(v);
        at = end + 1;
    }
    return true;
}

void ClientFails(const char* why) {
    PS::Mark("client_done", "F");
    RV::Say(kTag, RV::Outcome::Fail, "%s", why);
}

bool ClientJoined() {
    coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
    return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && host && host->valid();
}

// Step 0's list: the first list that tells what a beat the master took did. A body the master built before the beat can still
// be served for kListCacheMs after it, and a fetch already out when this begins may have been answered from one, so no fetch
// counts that began before the cache had aged out, and the second to land does (the first may be the one that was out). The
// wait is on the master's own cache, never a verdict's clock: the verdict is the list that lands. The bound passing is the
// INVALID verdict WaitFor says.
bool WaitRowsAfterBeat(const char* what, int seconds, std::vector<Row>& rows) {
    const int64_t notBefore = NowMs() + kListCacheMs;
    int64_t lastRefresh = 0;
    uint64_t base = 0;
    bool began = false;
    return PS::WaitFor(what, seconds, [&] {
        const int64_t now = NowMs();
        if (now < notBefore) return false;
        if (!began) {
            base = sm::RowsDataGeneration();
            began = true;
        }
        if (now - lastRefresh >= kRefreshMs) {
            sm::Refresh();
            lastRefresh = now;
        }
        if (sm::RowsDataGeneration() < base + 2) return false;
        sm::CopyRows(rows);
        return !rows.empty();
    });
}

// Asks the detail until an answer has landed that was asked after this call began. False when the bound passes (INVALID said).
bool FreshDetail(const std::string& master, const std::string& id, LD::Detail& out) {
    const LD::Detail before = LD::CopyDetail(master, id);
    const uint32_t need = before.answers + ((before.state == LD::State::Loading || before.refreshing) ? 2 : 1);
    return PS::WaitFor("a detail answer from the master", kDetailSec, [&] {
        LD::RequestDetail(master, id);
        out = LD::CopyDetail(master, id);
        return out.answers >= need;
    });
}

bool DetailUsable(const LD::Detail& d, int step) {
    if (d.state == LD::State::Ready) return true;
    RV::Say(kTag, RV::Outcome::Invalid, "step %d: the master's detail answered a state that is no verdict (%d)", step,
            static_cast<int>(d.state));
    PS::Mark("client_done", "I");
    return false;
}

// One find, to its end. False (INVALID said) when no answer came.
bool Find(const std::string& master, const std::string& letters, LF::Result& out) {
    LF::Search(master, letters);
    if (!PS::WaitFor("the master's find answer", kFindSec, [&] {
            out = LF::CopyFind();
            return out.state != LF::State::Searching;
        }))
        return false;
    if (out.state == LF::State::Ready) return true;
    RV::Say(kTag, RV::Outcome::Invalid, "a find answered a state that is no verdict (%d)", static_cast<int>(out.state));
    PS::Mark("client_done", "I");
    return false;
}

bool Hit(const LF::Result& r, const std::string& id) { return std::find(r.ids.begin(), r.ids.end(), id) != r.ids.end(); }

// Step 5: the host flips its cheats switch; its signal comes once the master has answered a beat that carried the new word,
// with that word and the wall clock of the flip. The list reads that land after the signal are counted (the drill has had
// none out since step 0): the first that shows the word holds the step, and the third that still does not is a FAIL, as the
// master serves a list up to kListCacheMs old and a read is asked every kRefreshMs. False when the step did not hold.
bool CheatsFlipShows(const std::string& lobbyId) {
    std::string flip;
    if (!PS::AwaitText("cheats_flip", flip, kDetailSec)) return false;
    if (flip == kFlipFailed) {
        ClientFails("step 5: the host judged it failed");
        return false;
    }
    char* mid = nullptr;
    const long want = std::strtol(flip.c_str(), &mid, 10);
    const long long flippedSysMs = mid != flip.c_str() ? std::strtoll(mid, nullptr, 10) : 0;
    if ((want != 0 && want != 1) || flippedSysMs <= 0) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 5: the host's flip signal is no signal ('%s')", flip.c_str());
        PS::Mark("client_done", "I");
        return false;
    }
    const uint64_t base = sm::RowsDataGeneration();
    int64_t lastRefresh = 0;
    uint64_t reads = 0;
    bool shown = false;
    std::vector<Row> rows;
    if (!PS::WaitFor("the list reads after the host's cheats signal", kCheatsSec, [&] {
            const int64_t now = NowMs();
            if (now - lastRefresh >= kRefreshMs) {
                sm::Refresh();
                lastRefresh = now;
            }
            const uint64_t landed = sm::RowsDataGeneration() - base;
            if (landed == reads) return false;
            reads = landed;
            sm::CopyRows(rows);
            for (const Row& r : rows)
                if (r.lobbyId == lobbyId && r.cheats == want) shown = true;
            return shown || reads >= kCheatsReads;
        }))
        return false;
    const double seconds = static_cast<double>(SystemMs() - flippedSysMs) / 1000.0;
    if (!shown) {
        char why[160];
        std::snprintf(why, sizeof(why), "step 5: %llu list reads after the host's signal do not show cheats %ld (%.1f s after the "
                      "switch)", static_cast<unsigned long long>(reads), want, seconds);
        ClientFails(why);
        return false;
    }
    UE_LOGI("lobby-facts: step 5 held -- the list shows cheats %ld, %.1f s after the host's switch (read %llu after its signal)",
            want, seconds, static_cast<unsigned long long>(reads));
    return true;
}

// Step 2's judgement of the detail against the host's stamps: a seat's seconds-in-game is within kSlackMs of the time since
// the host took that seat. `guestS` is -1 for a client that keeps its name out (it has no entry). `guestNick` is the name the
// host stored for the client, which its nickname arbiter may have changed from the one the client typed. Empty when it holds,
// else the FAIL's reason, which names both numbers.
std::string JudgeStep2(const LD::Detail& d, int64_t hostS, int64_t guestS, bool hides, const std::string& guestNick,
                       std::string& hostNick) {
    if (d.namesHidden || !d.namesKnown) return "step 2: the detail says the names are hidden or unknown while the host lists them";
    std::string why;
    auto off = [&](const char* who, int64_t s, int64_t expected) {
        if (std::llabs(s - expected) <= kSlackMs / 1000) return false;
        char buf[160];
        std::snprintf(buf, sizeof(buf), "step 2: the %s's seconds-in-game is %lld, expected %lld (within %lld)", who,
                      static_cast<long long>(s), static_cast<long long>(expected), static_cast<long long>(kSlackMs / 1000));
        why = buf;
        return true;
    };
    int hosts = 0, guests = 0;
    bool own = false;
    for (const LD::Player& p : d.players) {
        if (p.host) {
            ++hosts;
            hostNick = p.nick;
            if (off("host", p.seconds, hostS)) return why;
        } else {
            ++guests;
            if (p.nick == guestNick) own = true;
            if (guestS >= 0 && off("client", p.seconds, guestS)) return why;
        }
    }
    if (hosts != 1) return "step 2: the detail does not hold exactly one player with the host's flag";
    if (hostNick.empty()) return "step 2: the host's nick is empty in the detail";
    if (hides && guests != 0) return "step 2: a client that keeps its name out of the lists is in the detail";
    if (!hides && !own) return "step 2: the nick the host stored for the client is not in the detail";
    return std::string();
}

void RunClient() {
    if (!PS::Begin(kTag)) return;
    const bool hides = !coop::config::ResolveFlag(CR::rows::net_show_my_name);
    const std::string ownNick = Shown(sm::Nickname());
    const std::string master = MasterUrl();
    if (master.empty()) {
        RV::Say(kTag, RV::Outcome::Invalid, "no master address is chosen (VOTVCOOP_NET_MASTER_CUSTOM)");
        return;
    }
    // Step 0: the host, with no guest. The host says when the master has answered a beat that carried its day, mode, custom
    // flag and cheats word; the first list built after that beat is judged against what the beat carried.
    std::string beatText;
    if (!PS::AwaitText("beat_facts", beatText, kListedSec + kRowSec)) return;
    int beatDay = 0, beatMode = -1, beatCustom = -1, beatCheats = -1;
    if (!ParseBeatSignal(beatText, beatDay, beatMode, beatCustom, beatCheats) || beatDay < 1 || beatMode < 0 || beatCustom < 0 ||
        beatCheats < 0) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 0: the host's beat signal is no signal ('%s')", beatText.c_str());
        PS::Mark("client_done", "I");
        return;
    }
    std::vector<Row> rows;
    if (!WaitRowsAfterBeat("a list the master built after the host's beat", kRowSec, rows)) return;
    const Row host = rows.front();
    // The row may come from a later beat than the one signalled, and a later beat may carry the next day: the day never
    // goes down, the mode, the flag and the cheats word do not change before step 5.
    if (host.day < beatDay || host.mode != beatMode || host.custom != beatCustom || host.cheats != beatCheats) {
        char why[260];
        std::snprintf(why, sizeof(why),
                      "step 0: the first list after a beat that carried day %d, mode %d, custom %d, cheats %d shows day %d, "
                      "mode %d, custom %d, cheats %d",
                      beatDay, beatMode, beatCustom, beatCheats, host.day, host.mode, host.custom, host.cheats);
        return ClientFails(why);
    }
    if (host.playersCur != 1) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 0: the host's row counts %d players with no guest joined", host.playersCur);
        PS::Mark("client_done", "I");
        return;
    }
    UE_LOGI("lobby-facts: step 0 held -- the first list after the host's beat shows day %d, mode %d, custom %d, cheats %d (the "
            "beat carried day %d, mode %d, custom %d, cheats %d)", host.day, host.mode, host.custom, host.cheats, beatDay, beatMode,
            beatCustom, beatCheats);

    // Step 1: the client joins the row through the master, as a player does (a LanDirect env host's row hands out its
    // address, a P2P one's its identity and the relay).
    const int64_t acceptedMs = NowMs();
    if (!sm::JoinLobby(master, host.lobbyId, host.name, host.proto, host.game, host.gameBuild)) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 1: the join was refused or another action was in flight");
        PS::Mark("client_done", "I");
        return;
    }
    // A join that ends with no session is decided where it ends: the cover went back to Idle after it was up. The step
    // is INVALID (the join path is not this drill's subject; join_progress's FAILED line names the cause).
    bool ended = false;
    bool sawCover = false;
    if (!PS::WaitFor("the client's join to complete", kJoinSec, [&] {
            bool ok = false;
            OnGT([&] {
                ok = ClientJoined();
                const bool idle = coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
                if (!idle) sawCover = true;
                else if (sawCover && !ok && !harness::session_runtime::Session().connected()) ended = true;
            });
            return ok || ended;
        }))
        return;
    if (ended) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 1: the join ended without a session (join_progress's FAILED line names why)");
        PS::Mark("client_done", "I");
        return;
    }
    UE_LOGI("lobby-facts: step 1 held -- the join took %lld s", static_cast<long long>((NowMs() - acceptedMs) / 1000));

    // Step 2: the host says when its snapshot holds the client's stored name (or the client's hide) and the master has answered
    // a beat built after that. The first detail answer received after that is the one judged; an earlier one is not.
    std::string guestText;
    if (!PS::AwaitText("guest_beat", guestText, kDetailSec)) return;
    const std::string guestNick = Shown(guestText.size() > kGuestTagLen ? guestText.substr(kGuestTagLen) : std::string());
    if (!hides && guestNick.empty()) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 2: the host stored no name for the client ('%s')", guestText.c_str());
        PS::Mark("client_done", "I");
        return;
    }
    LD::Detail d;
    if (!FreshDetail(master, host.lobbyId, d) || !DetailUsable(d, 2)) return;
    UE_LOGI("lobby-facts: step 2 decides on the first detail answer received after the host's beat that took the client's name");
    const int64_t replySysMs = SystemMs();
    // The host's stamps of the seats it took, taken at the seat and shared through the can; the expected seconds are counted to
    // this reply. A client that keeps its name out has no entry, so no stamp is awaited for it.
    std::string hostStamp, guestStamp;
    int64_t hostS = 0, guestS = -1;
    if (!PS::AwaitText("host_stamp", hostStamp, kDetailSec)) return;
    if (!hides && !PS::AwaitText("guest_stamp", guestStamp, kDetailSec)) return;
    if (!SecondsSinceStamp(hostStamp, replySysMs, hostS) || (!hides && !SecondsSinceStamp(guestStamp, replySysMs, guestS))) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 2: the host's stamp is no stamp ('%s')", hostStamp.c_str());
        PS::Mark("client_done", "I");
        return;
    }
    // A host seat younger than the slack cannot tell a constant zero from the truth.
    if (hostS <= kSlackMs / 1000) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 2: the host's seat is only %lld s old, too young to tell a constant zero",
                static_cast<long long>(hostS));
        PS::Mark("client_done", "I");
        return;
    }
    std::string hostNick;
    const std::string why2 = JudgeStep2(d, hostS, guestS, hides, guestNick, hostNick);
    if (!why2.empty()) return ClientFails(why2.c_str());
    UE_LOGI("lobby-facts: step 2 held -- %zu player(s) in the detail, the count is 2%s", d.players.size(),
            hides ? ", the client keeps its name out" : "");

    // Step 3: a find by the host's first three letters, and for a hiding client by its own.
    const std::string letters = Letters(hostNick);
    if (letters.empty()) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 3: the host's nick has fewer than %d characters", kLettersMax);
        PS::Mark("client_done", "I");
        return;
    }
    LF::Result found;
    if (!Find(master, letters, found)) return;
    if (!Hit(found, host.lobbyId)) return ClientFails("step 3: a find by the host's first letters missed its lobby");
    const std::string ownLetters = Letters(ownNick);
    if (hides && !ownLetters.empty() && Lower(ownLetters) != Lower(letters)) {
        if (!Find(master, ownLetters, found)) return;
        if (Hit(found, host.lobbyId)) return ClientFails("step 3: a find by a hiding client's own letters found the lobby");
    }
    UE_LOGI("lobby-facts: step 3 held");
    PS::Mark("step3");

    // Step 4: the host's switch off. The detail asked for after the host's answered beat holds no name, and the find misses.
    if (!PS::Await("names_off", kBeatSec + kDetailSec)) return;
    if (!FreshDetail(master, host.lobbyId, d) || !DetailUsable(d, 4)) return;
    if (!d.namesHidden || !d.players.empty())
        return ClientFails("step 4: the detail still carries player names after the host turned its list-names switch off");
    if (!Find(master, letters, found)) return;
    if (Hit(found, host.lobbyId)) return ClientFails("step 4: a find still finds the host's name after its list-names switch went off");
    PS::Mark("step4");
    if (!CheatsFlipShows(host.lobbyId)) return;
    PS::Mark("client_done", "P");
    RV::Say(kTag, RV::Outcome::Pass, "day, mode, custom and cheats with no guest; the detail's nicks and times; the find; no name "
            "once the switch was off; then the cheats switch shown in the list");
}

// ---- the host ----

// The host's stamp of a seat in its own snapshot (the host's seat, or the first guest's), the moment the master's seconds-in-game
// counts from: logged, and shared through the can as its age now and the wall clock now. True once it is shared (or already was).
// A seat the list keeps out (a client that hides) is never in the snapshot, so it is never stamped.
bool StampSeat(bool hostSeat, const char* name, bool& done) {
    if (done) return true;
    const coop::net::lobby::LobbyFacts f = coop::net::announce_facts::Copy();
    size_t at = 0;
    for (; at < f.players.size(); ++at)
        if (f.players[at].host == hostSeat) break;
    if (at == f.players.size()) return false;
    const int64_t joined = f.players[at].joinedMs;
    UE_LOGI("lobby-facts: host stamped slot %zu at %lld", at, static_cast<long long>(joined));
    char text[64];
    std::snprintf(text, sizeof(text), "%lld %lld", static_cast<long long>(NowMs() - joined), static_cast<long long>(SystemMs()));
    PS::Mark(name, std::string(text));
    done = true;
    return true;
}

// A guest's name or its hide reached the host's roster ledger (game thread): the moment the host's snapshot holds what the list
// will say of the guest. The hide bit alone settles a guest that keeps its name out, as a joiner's Join sets it before the
// name; with the red arm that ignores the bit, the name settles it, and shows.
std::atomic<bool> g_guestSettled{false};
std::mutex g_guestMu;
std::string g_guestNick;   // the last name the ledger stored for a guest slot; guarded by g_guestMu

void OnGuestNick(int slot, const std::wstring& nick) {
    if (slot == 0 || nick.empty()) return;
    {
        std::lock_guard<std::mutex> lk(g_guestMu);
        g_guestNick = coop::text::ToUtf8(nick);
    }
    g_guestSettled.store(true);
}

void OnGuestShow(int slot, bool show) {
    if (slot != 0 && !show) g_guestSettled.store(true);
}

// Step 5's host half: the cheats switch flipped for the session. The switch alone must ask for a beat within kFlipAskMs; the
// signal goes when the master has answered a beat that carried the new word. False when the step did not hold.
bool FlipCheats() {
    const uint64_t askedBefore = sm::RequestedBeatsSent();
    const uint32_t answeredBefore = sm::LastAnsweredBeat().count;
    bool on = false, flipped = false;
    int64_t flippedMs = 0, flippedSysMs = 0;
    OnGT([&] {
        on = !coop::config::ResolveFlag(CR::rows::net_cheats);
        flippedMs = NowMs();
        flippedSysMs = SystemMs();
        flipped = coop::config::SetForSession(CR::rows::net_cheats, on ? "1" : "0") != coop::config::SetResult::Refused;
    });
    if (!flipped) {
        RV::Say(kTag, RV::Outcome::Invalid, "step 5: net.cheats could not be set for the session");
        return false;
    }
    bool asked = false;
    if (!PS::WaitFor("the beat the cheats switch asked for", kBeatSec, [&] {
            asked = sm::RequestedBeatsSent() > askedBefore;
            return asked || NowMs() - flippedMs >= kFlipAskMs;
        }))
        return false;
    if (!asked) {
        PS::Mark("cheats_flip", std::string(kFlipFailed));
        RV::Say(kTag, RV::Outcome::Fail, "step 5: the host asked for no beat within 5 s of the flip");
        return false;
    }
    if (!PS::WaitFor("the master to answer a beat with the new cheats word", kBeatSec, [&] {
            const coop::net::lobby::AnsweredBeat b = sm::LastAnsweredBeat();
            return b.count > answeredBefore && b.cheats == on;
        }))
        return false;
    char flipText[48];
    std::snprintf(flipText, sizeof(flipText), "%d %lld", on ? 1 : 0, static_cast<long long>(flippedSysMs));
    PS::Mark("cheats_flip", std::string(flipText));
    return true;
}

void RunHost() {
    if (!PS::Begin(kTag)) return;
    OnGT([] {
        coop::roster_ledger::SubscribeNick(&OnGuestNick);
        coop::roster_ledger::SubscribeShowName(&OnGuestShow);
    });
    // The env host is created hidden: the lobby is announced when the id is held, and the mirror reads unlisted from the
    // create. Only then is it listed, and the master shows it once its own check has reached the host.
    if (!PS::WaitFor("the env host's hidden announce", kListedSec, [] { return !sm::OwnLobbyId().empty() && !coop::host_state::ListedState(); }))
        return;
    coop::host_state::SetListed(true);
    bool hostStamped = false, guestStamped = false;
    if (!PS::WaitFor("the host's own seat in its snapshot", kRowSec, [&] { return StampSeat(true, "host_stamp", hostStamped); }))
        return;
    // Step 0's event: the master has answered a beat that carried the day and the mode (the host reads both once, a beat late).
    coop::net::lobby::AnsweredBeat beat;
    if (!PS::WaitFor("a beat the master answered that carried the day and the mode", kRowSec, [&] {
            beat = sm::LastAnsweredBeat();
            return beat.day > 0 && beat.mode >= 0;
        }))
        return;
    UE_LOGI("lobby-facts: host signals the master took a beat with day %d, mode %d, custom %d, cheats %d", beat.day, beat.mode,
            beat.custom ? 1 : 0, beat.cheats ? 1 : 0);
    char beatText[64];
    std::snprintf(beatText, sizeof(beatText), "%d %d %d %d", beat.day, beat.mode, beat.custom ? 1 : 0, beat.cheats ? 1 : 0);
    PS::Mark("beat_facts", std::string(beatText));
    std::string ignored;
    // Step 2's event: the guest's name (or hide) is in the snapshot, and the master has answered a beat asked for after that, so
    // that beat was built from it. The client ending the run first (a verdict said) ends this wait.
    if (!PS::WaitFor("the client's name or hide in the host's roster", kJoinSec, [&] {
            return g_guestSettled.load() || PS::Peek("client_done", ignored);
        }))
        return;
    if (!PS::Peek("client_done", ignored)) {
        // A guest that keeps its name out is not in the snapshot, so it is not stamped; one that shows is.
        StampSeat(false, "guest_stamp", guestStamped);
        const uint64_t asked = sm::RequestedBeatsSent();
        sm::RequestLobbyBeat();
        if (!PS::WaitFor("the master to answer the beat the guest's name asked for", kBeatSec,
                         [&] { return sm::RequestedBeatsSent() > asked; }))
            return;
        std::string stored;
        {
            std::lock_guard<std::mutex> lk(g_guestMu);
            stored = g_guestNick;
        }
        PS::Mark("guest_beat", std::string(kGuestTag) + stored);
    }
    // The client's find passed (step 3), or the client ended the run.
    if (!PS::WaitFor("the client's step 3", kDetailSec + kFindSec, [&] {
            return PS::Peek("step3", ignored) || PS::Peek("client_done", ignored);
        }))
        return;
    std::string done;
    if (!PS::Peek("step3", ignored)) {
        PS::AwaitText("client_done", done, 5);
    } else {
        const uint64_t before = sm::RequestedBeatsSent();
        bool set = false;
        OnGT([&] { set = coop::config::SetForSession(CR::rows::net_list_names, "0") != coop::config::SetResult::Refused; });
        if (!set) {
            RV::Say(kTag, RV::Outcome::Invalid, "step 4: net.list_names could not be set for the session");
            return;
        }
        if (!PS::WaitFor("the master to answer the beat the switch asked for", kBeatSec,
                         [&] { return sm::RequestedBeatsSent() > before; }))
            return;
        PS::Mark("names_off");
        // Step 5's event: the client's step 4 held (or it ended the run). The host flips its cheats switch for the session.
        if (!PS::WaitFor("the client's step 4", kDetailSec + kFindSec + kBeatSec, [&] {
                return PS::Peek("step4", ignored) || PS::Peek("client_done", ignored);
            }))
            return;
        if (PS::Peek("step4", ignored) && !FlipCheats()) return;
        if (!PS::AwaitText("client_done", done, kDetailSec + kRowSec)) return;
    }
    if (done == "P") RV::Say(kTag, RV::Outcome::Pass, "the client judged every step");
    else if (done == "F") RV::Say(kTag, RV::Outcome::Fail, "the client judged a step failed");
    else RV::Say(kTag, RV::Outcome::Invalid, "the client could not judge a step");
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string role = coop::config::ResolveEnum(CR::rows::lobby_facts_drill);
    if (role == "host") RunHost();
    else if (role == "client") RunClient();
    return 0;
}

}  // namespace coop::dev::lobby_facts_drill
