// coop/session/session_update_check.cpp -- the update check: the master's latest-release record composed
// into the main-menu version line and its note; see coop/session/session_manager.h

#include "coop/session/session_manager.h"
#include "coop/game_build/game_build.h"

#include "coop/net/lobby_client.h"
#include "coop/net/master_slots.h"  // which master the update check asks
#include "coop/net/protocol.h"  // kProtocolVersion (the b<N> build rev)
#include "coop/session/shutdown.h"
#include "coop/version.h"  // kGameTarget
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <windows.h>

#include <exception>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace coop::session_manager {

namespace net = coop::net;
namespace lobby = coop::net::lobby;
namespace slots = coop::net::master_slots;

namespace {
// Version-line state; the main-menu label polls the line. Re-polled on each main-menu entrance,
// made safe by two guards: at most one fetch worker alive, and a minimum interval between fetch
// starts (a burst of entrances coalesces to one fetch).
std::mutex g_latestMu;
std::string g_latestLine;          // empty until a check completes WITH a verdict
bool g_latestOutdated = false;     // amber tint when true
LatestNote g_latestNote;           // what the last check found to say, for a translated surface
std::atomic<bool> g_latestInFlight{false};
std::atomic<uint64_t> g_latestFetchMs{0};  // GetTickCount64() of the last fetch START (0 = none yet)
constexpr uint64_t kLatestMinIntervalMs = 8000;  // no-DoS floor between /v1/latest fetches
}  // namespace

namespace {

// The version line and its note from the master's record, by the game this process runs
// (docs/versioning.md, "Which game is running"): on the target, the target's entry as before; on a known other build,
// the release made for that game; on an untested build, the newest release, named with its game. A master
// older than `games` gets today's comparison of its one record. No URL: the label is a one-line UTextBlock,
// not a hyperlink, so an address would cost ~37 characters to deliver a string nobody can act on.
void ComposeLatest(const lobby::LatestInfo& info, std::string* line, LatestNote* note, bool* outdated) {
    const int ours = static_cast<int>(net::kProtocolVersion);
    char buf[320];   // one line of the version label
    const auto tag = [](const lobby::LatestGame& g) { return g.mod.empty() ? "b" + std::to_string(g.proto) : g.mod; };
    const coop::game_build::Detected& running = coop::game_build::Running();
    lobby::LatestGame mine;
    if (!info.hasGames) {
        static std::atomic<bool> s_said{false};
        if (!s_said.exchange(true))
            UE_LOGW("session_manager: this master lists no release per game version -- the update check compares "
                    "its one record, which may be for another game");
        if (info.proto <= 0) return;
        mine = {coop::version::kGameTarget, info.proto, info.mod};
    } else if (running.kind == coop::game_build::Kind::Target) {
        const auto it = std::find_if(info.games.begin(), info.games.end(),
                                     [](const lobby::LatestGame& g) { return g.game == coop::version::kGameTarget; });
        if (it == info.games.end()) return;
        mine = *it;
    } else if (running.row) {
        const auto it = std::find_if(info.games.begin(), info.games.end(),
                                     [&](const lobby::LatestGame& g) { return g.game == running.row->version; });
        if (it == info.games.end()) return;
        *outdated = true;
        *note = {LatestNote::Kind::ForYourGame, tag(*it), it->game};
        l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s -- for your game: %2$s"), DisplayVersion().c_str(),
                  note->mod.c_str());
        *line = buf;
        return;
    } else {
        const auto it = std::max_element(info.games.begin(), info.games.end(),
                                         [](const lobby::LatestGame& a, const lobby::LatestGame& b) {
                                             return a.proto < b.proto;
                                         });
        if (it == info.games.end()) return;
        *outdated = true;
        *note = {LatestNote::Kind::Newest, tag(*it), it->game};
        l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s -- newest: %2$s for VOTV %3$s"), DisplayVersion().c_str(),
                  note->mod.c_str(), it->game.c_str());
        *line = buf;
        return;
    }
    if (mine.proto == ours) {
        l10n::Fmt(buf, sizeof(buf), l10n::T("%s (latest)"), DisplayVersion().c_str());
        *line = buf;
    } else if (mine.proto > ours) {
        *outdated = true;
        *note = {LatestNote::Kind::Update, tag(mine), mine.game};
        l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s -- UPDATE AVAILABLE: %2$s"), DisplayVersion().c_str(),
                  note->mod.c_str());
        *line = buf;
    } else {
        // We are newer than the master's latest (a dev build); informational.
        l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s (dev; latest released b%2$d)"), DisplayVersion().c_str(),
                  mine.proto);
        *line = buf;
    }
}

}  // namespace

void RefreshLatestVersion() {
    // Debounce: skip if a fetch started within the floor, or one is already running.
    const uint64_t now = ::GetTickCount64();
    const uint64_t last = g_latestFetchMs.load(std::memory_order_relaxed);
    if (last != 0 && now - last < kLatestMinIntervalMs) return;
    const std::string masterUrl = slots::Selected().url;
    if (masterUrl.empty()) {   // the Custom slot with no address, or the Public one with online services off
        slots::SayIfOff("latest");
        return;
    }
    if (g_latestInFlight.exchange(true)) return;  // one worker at a time
    g_latestFetchMs.store(now, std::memory_order_relaxed);
    std::thread([masterUrl] {
        try {
            if (coop::shutdown::IsShuttingDown()) { g_latestInFlight.store(false, std::memory_order_release); return; }
            const lobby::LatestInfo info = lobby::LobbyClient::FetchLatest(masterUrl, 8000);
            // No record: the master has no released version, so no verdict; the plain identity label
            // stays rather than a fabricated "latest" line. An unreachable master keeps the last line.
            std::string line;
            LatestNote note;
            bool outdated = false;
            if (info.ok) ComposeLatest(info, &line, &note, &outdated);
            if (!line.empty()) {
                // The data, in English: `line` is composed in the player's language for the menu's label.
                UE_LOGI("session_manager: version check -- build b%d, master latest b%d '%s', note kind=%d tag='%s' "
                        "game='%s', outdated=%d", static_cast<int>(net::kProtocolVersion), info.proto,
                        info.mod.c_str(), static_cast<int>(note.kind), note.mod.c_str(), note.game.c_str(),
                        outdated ? 1 : 0);
                std::lock_guard<std::mutex> lk(g_latestMu);
                g_latestLine = line;
                g_latestOutdated = outdated;
                g_latestNote = note;
            }
        } catch (const std::exception& e) {
            UE_LOGW("session_manager: version check worker exception: %s", e.what());
        }
        g_latestInFlight.store(false, std::memory_order_release);
    }).detach();
}

std::string LatestVersionLine(bool* outdated) {
    std::lock_guard<std::mutex> lk(g_latestMu);
    if (outdated) *outdated = g_latestOutdated;
    return g_latestLine;
}

LatestNote GetLatestNote() {
    std::lock_guard<std::mutex> lk(g_latestMu);
    return g_latestNote;
}

}  // namespace coop::session_manager
