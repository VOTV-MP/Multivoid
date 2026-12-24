// coop/session/session_manager.cpp -- the session actions behind the menus: the update check, the version gate, the nickname, the
// lobby list and the env host's hand-off to host_start (the listing and the pending start are
// coop/session/host_state). The join lane is session_join.cpp. Master-server HTTP runs on detached workers.

#include "coop/session/session_manager.h"
#include "coop/game_build/game_build.h"

#include "coop/session/host_state.h"  // the action latch, the announcer, the start hand-off

#include "coop/build_trust/build_trust.h"  // StatusSuffix on the label, TrustsTestKey for the list's marks
#include "coop/config/config.h"           // ResolveFlag -- the env host's env_host_listed row
#include "coop/config/config_registry.h"  // T7: the my-name default constant
#include "coop/net/lobby_announcer.h"
#include "coop/net/master_slots.h"  // which master a new lobby, the list and the update check use
#include "coop/net/protocol.h"  // kProtocolVersion (the b<N> build rev), kDefaultPort
#include "coop/session/host_start.h"
#include "coop/session/shutdown.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "coop/version.h"  // kGameTarget -- the game half of the Paper-pair identity (CMake-generated)
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <exception>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace coop::session_manager {

// What the host lane shares with the host start and the join lane lives in host_state.
using coop::host_state::Announcer;

namespace {

namespace net = coop::net;
namespace lobby = coop::net::lobby;
namespace slots = coop::net::master_slots;


// Leaked process-lifetime singletons: no thread join runs at static destruction or DLL unload
// (coop/session/shutdown.h forbids join-from-teardown, a loader-lock deadlock), and the detached
// HTTP workers' captures stay valid for the process life.
lobby::LobbyClient& Client() { static auto* c = new lobby::LobbyClient(); return *c; }

// The nickname's mutex.
std::mutex g_cfgMu;
// The nickname default comes from the shared registry constant.
std::string g_nickname = coop::config_registry::kMyNameDefault;  // local display nickname (seeded from config; browser overwrites)

}  // namespace

std::string OwnLobbyId() { return Announcer().OwnLobbyId(); }

namespace {
// A display name has no edge spaces -- the sanitiser's rule, applied where the name enters. Not a
// copy of config's TrimEdges, which strips CR and LF too and serves another layer.
std::string TrimNickEdges(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return std::string();
    const size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}
}  // namespace

bool SetNickname(const std::string& nick) {
    // Composed here too, so the settings store and show the name in the form the session sends.
    const std::string trimmed = TrimNickEdges(nick);
    const std::string t = coop::text::ToUtf8(
        coop::text::ComposeNfc(coop::text::FromUtf8Lossy(trimmed.data(), trimmed.size())));
    if (t.empty()) return false;  // empty or all spaces: keep the last good name
    {
        std::lock_guard<std::mutex> lk(g_cfgMu);
        g_nickname = t;
    }
    UE_LOGI("session_manager: nickname '%s'", ue_wrap::log::Name(t).c_str());
    return true;
}


std::string Nickname() {
    std::lock_guard<std::mutex> lk(g_cfgMu);
    return g_nickname;
}

const char* GameTarget() { return coop::version::kGameTarget; }

std::string DisplayVersion() {
    // The version identity is the pair (game target, build number), with no separate mod semver;
    // the build number is kProtocolVersion, which moves exactly when compatibility moves.
    // Only the words move, with the language: the label is kept with the catalogue it was worded in, since the menu
    // and the browser header ask for it every tick.
    // The running game build is decided at boot, before the menu's first call: a game this Multivoid was not
    // made for carries the mark wherever the label is shown.
    static std::mutex s_mu;
    static std::string s_label;
    static unsigned s_wordedAt = 0;
    const unsigned revision = l10n::Revision();
    std::lock_guard<std::mutex> lk(s_mu);
    // The build's mark is the claim's, published after the menu can first ask: a label worded before that is not kept.
    static bool s_marked = false;
    if (!s_marked || s_wordedAt != revision) {
        // A tag follows the build number after one space, joined here so that no msgid carries the space.
        const auto spaced = [](const char* tag) { return *tag ? std::string(" ") + tag : std::string(); };
        const bool published = coop::build_trust::ClaimPublished();
        const std::string unsignedTag = spaced(published ? coop::build_trust::StatusSuffix() : "");
        const std::string untested = spaced(coop::game_build::Running().kind == coop::game_build::Kind::Target
                                                ? "" : l10n::T("(untested game version)"));
        char label[160];
        l10n::Fmt(label, sizeof(label), l10n::T("Multivoid %1$s b%2$d%3$s%4$s"), coop::version::kGameTarget,
                  static_cast<int>(net::kProtocolVersion), unsignedTag.c_str(), untested.c_str());
        s_label = label;
        s_wordedAt = revision;
        s_marked = published;
    }
    return s_label;
}

void Refresh() {
    slots::SayIfOff("lobbies");   // the client below stops on the empty address
    Client().RefreshAsync(slots::Selected().url, /*versionFilter=*/std::string(),  // show all
                          coop::build_trust::TrustsTestKey());
}

uint64_t CopyRows(std::vector<lobby::LobbyRow>& out) {
    return Client().CopyRows(out);
}
uint64_t RowsGeneration() { return Client().Generation(); }

int FetchFailures() { return Client().ConsecutiveFailures(); }

uint64_t RowsDataGeneration() { return Client().DataGeneration(); }

bool RowsHaveData() { return Client().HasData(); }
size_t RowsListed() { return Client().Listed(); }

void HostFromEnv(const std::string& name, const std::string& world, const net::Config& env) {
    // On the game thread: the start names the host slot and reads the world's generation there. The env host's lobby is
    // created HIDDEN unless the dev row env_host_listed says otherwise (a script or test lobby never shows in the browser,
    // not even for a beat; joiners connect by address or, with the row, through the browser).
    const bool listed = coop::config::ResolveFlag(coop::config_registry::rows::env_host_listed);
    ue_wrap::game_thread::Post([name, world, env, listed] {
        coop::host_start::StartHostingWorld(coop::text::FromUtf8Lossy(world.data(), world.size()), name, listed,
                                            /*locked=*/!env.lobbyPassword.empty(), env.lobbyPassword,
                                            /*direct=*/env.topology == net::Topology::LanDirect);
    });
}


void SetPlayerCountSource(int (*fn)()) {
    // Announcer() lives for the process and the setter only stores the pointer, so installing it
    // before any lobby exists is correct.
    Announcer().SetPlayerCountFn(fn);
}

void SetLinksSource(net::lobby::LobbyLinks (*fn)()) { Announcer().SetLinksFn(fn); }

void SetFactsSource(net::lobby::LobbyFacts (*facts)(), void (*prepare)()) { Announcer().SetFactsFns(facts, prepare); }

void RequestLobbyBeat() { Announcer().RequestBeat(); }

uint64_t RequestedBeatsSent() { return Announcer().RequestedBeatsSent(); }

net::lobby::AnsweredBeat LastAnsweredBeat() { return Announcer().LastAnsweredBeat(); }


}  // namespace coop::session_manager
