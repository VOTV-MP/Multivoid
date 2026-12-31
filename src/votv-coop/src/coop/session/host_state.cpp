// coop/session/host_state.cpp -- see coop/session/host_state.h.

#include "coop/session/host_state.h"

#include "coop/dev/data_place_red.h"  // [dev] the data place drill's red at the refusal
#include "coop/mod_data/data_place.h"
#include "coop/net/announce_facts.h"
#include "coop/net/end_reason.h"
#include "coop/net/master_slots.h"
#include "coop/notice/hint_feed.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/shutdown.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/save_to_slot_hook.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstring>
#include <exception>
#include <mutex>
#include <thread>

namespace coop::host_state {

namespace lobby = coop::net::lobby;
std::atomic<bool> g_actionBusy{false};
std::atomic<bool> g_listedState{true};
subscription::SubscriberList<const std::string&> announceBegan{"host_state.announceBegan"};
subscription::SubscriberList<const net::lobby::HostInfo&> announceFailed{"host_state.announceFailed"};
subscription::SubscriberList<> lobbyEnded{"host_state.lobbyEnded"};
subscription::SubscriberList<> filesAwayRefused{"host_state.filesAwayRefused"};

namespace {


// One queued session start (last action wins until the harness consumes it).
std::mutex g_pendMu;
bool g_hasPending = false;
net::Config g_pending;
uint32_t g_pendingGeneration = 0;   // the world a host start was made for; 0 = a client start, no check

std::mutex g_deferredMu;
DeferredAnnounce g_deferred;

// One announce at a time (Announcer::Host is up to four POSTs of 8 s each, and a second Host would cancel the first). Held across the
// network, so nothing that must not wait on an announce takes it: not the lobby's end.
std::mutex g_announceMu;

// The listing's state steps: the armed announce, Announcer().active(), the toggle's mirror and the lobby's end. Held only for a step,
// never across a network call, so a Hide followed by a Show sees the state the first one left and the end waits for no announce.
std::mutex g_listingMu;

// Bumped by the lobby's end: an announce that read it before its network call and finds it moved was for a session that is over.
std::atomic<uint32_t> g_sessionEpoch{0};

}  // namespace

// Leaked process-lifetime singleton: no thread join runs at static destruction or DLL unload (coop/session/shutdown.h forbids
// join-from-teardown, a loader-lock deadlock), and the detached HTTP workers' captures stay valid for the process life.
lobby::LobbyAnnouncer& Announcer() { static auto* a = new lobby::LobbyAnnouncer(); return *a; }

net::Refusal SubstrateRefusal() {
    // The script gate arms at boot or never, the save function is patched at the loader's call, and the key index installs on
    // the first game-thread task after it (harness::Start), so every answer is in before any action can run.
    if (!ue_wrap::script_gate::IsInstalled())
        return {net::EndReason::ScriptHooksUnavailable, "the script loop could not be hooked"};
    if (!ue_wrap::save_to_slot_hook::IsPatched())
        return {net::EndReason::ScriptHooksUnavailable, "the game's save function could not be hooked"};
    if (coop::prop_key_index::Unavailable())
        return {net::EndReason::ScriptHooksUnavailable, "the prop key watches were refused"};
    if (const data_place::State& files = data_place::Now();
        files.personal.empty() && !coop::dev::data_place_red::Is(coop::dev::data_place_red::Arm::NoRefusal)) {  // [dev] red
        filesAwayRefused.Call();
        return {net::EndReason::FilesAway, data_place::Named(files.trouble)};
    }
    return {};
}

bool HostWorldGone(uint32_t worldGeneration) {
    namespace WI = ue_wrap::world_identity;
    return worldGeneration != 0 &&
           (WI::Generation() != worldGeneration || WI::CurrentWorldKind() != WI::WorldKind::Gameplay);
}

void QueueStart(const net::Config& cfg, uint32_t worldGeneration) {
    std::lock_guard<std::mutex> lk(g_pendMu);
    g_pending = cfg;
    g_pendingGeneration = worldGeneration;
    g_hasPending = true;
}

bool TakePendingStart(net::Config& out, uint32_t* worldGeneration) {
    std::lock_guard<std::mutex> lk(g_pendMu);
    if (!g_hasPending) return false;
    out = g_pending;
    if (worldGeneration) *worldGeneration = g_pendingGeneration;
    g_hasPending = false;
    return true;
}

void ArmDeferredAnnounce(const std::string& name, const std::string& world, bool locked, int directPort, bool listed, bool direct) {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    g_deferred = DeferredAnnounce{true, name, world, locked, directPort, listed, direct};
}

bool ArmDeferredAnnounceIfCurrent(const std::string& name, const std::string& world, bool locked, int directPort, bool listed, bool direct,
                                  uint64_t sessionGen, uint64_t hostGen) {
    std::lock_guard<std::mutex> lk(g_listingMu);
    if (!SessionStillCurrent(Announcer().Generation(), sessionGen, hostGen)) return false;
    ArmDeferredAnnounce(name, world, locked, directPort, listed, direct);
    return true;
}

void DisarmDeferredAnnounce() {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    g_deferred.armed = false;
}

bool PeekDeferredAnnounce(DeferredAnnounce& out) {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    if (!g_deferred.armed) return false;
    out = g_deferred;
    return true;
}

void SetArmedLocked(bool locked) {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    if (g_deferred.armed) g_deferred.locked = locked;
}

namespace {

// What the toggle says about a lobby that is not up, kept with the announce so a Retry makes the announce the host's toggle shows.
void SetArmedListed(bool listed) {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    if (g_deferred.armed) g_deferred.listed = listed;
}

// The kept announce, made now. The caller holds g_announceMu. The master is the one chosen now, never one kept: the switch or the tab
// may have changed since the start, and with services off at the start the Public address was hidden anyway.
void AnnounceArmed(bool showTick) {
    DeferredAnnounce d;
    uint32_t epoch = 0;
    uint64_t announcerGen = 0;
    {
        std::lock_guard<std::mutex> lk(g_listingMu);
        if (!PeekDeferredAnnounce(d)) {
            UE_LOGW("host_state: nothing is armed to announce -- no lobby is being hosted, or it is already announced");
            return;
        }
        if (Announcer().active()) {
            if (showTick) Announcer().SetListed(true);   // a lobby came up meanwhile: the Show shows it
            return;
        }
        // Read together, under the lock the lobby's end holds while it moves both: an end after this moves the epoch and the
        // announcer's generation, and Host() refuses to start on a generation that moved.
        epoch = g_sessionEpoch.load();
        announcerGen = Announcer().Generation();
    }
    const std::string master = coop::net::master_slots::Selected().url;
    const bool listed = showTick || d.listed;
    announceBegan.Call(master);
    // The network call, outside every lock the lobby's end takes.
    const lobby::HostInfo info =
        Announcer().Host(master, d.name, d.world, d.locked, listed, 8000, d.direct ? d.directPort : 0, announcerGen);
    {
        std::lock_guard<std::mutex> lk(g_listingMu);
        if (g_sessionEpoch.load() != epoch) {
            // The session ended while the announce was made: Host() did not start on the generation the end moved, or the end's own
            // Stop() cancelled the create, or retracted the lobby it had made.
            UE_LOGI("host_state: the session ended while the kept announce was made -- the answer is dropped");
            return;
        }
        if (info.ok) {
            DisarmDeferredAnnounce();
            g_listedState.store(listed, std::memory_order_relaxed);
            UE_LOGI("host_state: the kept announce is made -- lobby=%s %s (the master learns this host's address at THIS moment)",
                    lobby::LogId(info.lobbyId, listed).c_str(), listed ? "listed" : "hidden");
            return;
        }
        announceFailed.Call(info);
        g_listedState.store(false, std::memory_order_relaxed);
        SetArmedListed(false);
    }
    UE_LOGW("host_state: the kept announce was not made (%s) -- the lobby stays joinable by address",
            info.servicesOff ? "online services are off" : info.refusedStatus != 0 ? "the master refused" : "the master is unreachable");
    // A failure that may clear is retried by the announcer itself; the Players page says so.
    KeepTryingArmed(info, master);
    if (!showTick && !d.listed) return;   // a hidden host is told by the Players page's code line, not by a notice
    if (info.servicesOff) coop::host_notice::Say(l10n::T(coop::net::Describe(coop::net::EndReason::OnlineServicesOff).text));
    else if (info.refusedStatus != 0) coop::host_notice::SayRefused(info);
    else
        coop::host_notice::Say(l10n::T("Could not list the game -- the server list is unreachable. Friends can still use Join by IP."));
}

}  // namespace

void KeepTryingArmed(const lobby::HostInfo& info, const std::string& masterUrl) {
    if (info.ok || info.servicesOff || info.refusedStatus != 0) return;
    DeferredAnnounce d;
    if (!PeekDeferredAnnounce(d)) return;   // the session ended and disarmed it
    Announcer().KeepTrying(masterUrl, d.name, d.world, d.locked, d.listed, 8000, d.direct ? d.directPort : 0, info.gen);
}

void AnnounceFromArm(bool showTick) {
    if (coop::shutdown::IsShuttingDown()) return;
    std::lock_guard<std::mutex> one(g_announceMu);
    try {
        AnnounceArmed(showTick);
    } catch (const std::exception& e) {
        UE_LOGW("host_state: the kept announce threw: %s", ue_wrap::log::Text(e.what()).c_str());
    }
}

void SetListed(bool listed) {
    g_listedState.store(listed, std::memory_order_relaxed);  // the UI mirror, immediately
    // Everything else on a worker: the Players page calls this on the game thread, and lobby_announcer.h says Stop() must not run
    // there.
    std::thread([listed] {
        if (coop::shutdown::IsShuttingDown()) return;
        try {
            {
                std::lock_guard<std::mutex> lk(g_listingMu);
                if (Announcer().active()) {
                    // /v1/visibility is the flag: Hide does not take the lobby, or the host's address, off the master.
                    Announcer().SetListed(listed);
                    return;
                }
                // No lobby is on the master: Hide only changes what a later announce will be (the announcer's retry included),
                // and Show makes the kept announce.
                SetArmedListed(listed);
                Announcer().SetListed(listed);
            }
            if (listed) AnnounceFromArm(true);
        } catch (const std::exception& e) {
            UE_LOGW("host_state: listing transition worker exception: %s", ue_wrap::log::Text(e.what()).c_str());
        }
    }).detach();
}

bool ListedState() { return g_listedState.load(std::memory_order_relaxed); }

void EndHostedLobby() {
    // The epoch moves first, under the listing mutex: an announce that finishes after this finds it moved and applies nothing, and the
    // Stop() below cancels or retracts what it made. The end waits for no announce, only for a listing step.
    std::lock_guard<std::mutex> lk(g_listingMu);
    g_sessionEpoch.fetch_add(1);
    g_listedState.store(true, std::memory_order_relaxed);  // back to the no-lobby default
    lobbyEnded.Call();  // host_code drops the code with the lobby
    DisarmDeferredAnnounce();  // the lobby is over; a stale deferral must not outlive it and re-announce a world nobody hosts
    Announcer().Stop();  // POST /v1/leave + stop the heartbeat thread (kills the listing)
    coop::net::announce_facts::EndHosting();  // after the last beat: the next hosting starts from an empty snapshot
    UE_LOGI("host_state: EndHostedLobby -- lobby retired (/leave + heartbeat stopped)");
}

}  // namespace coop::host_state

namespace coop::host_notice {

namespace {
std::atomic<WindowSink> g_windowSink{nullptr};
std::mutex g_saidMu;
Said g_said;   // guarded by g_saidMu
}  // namespace

void SetWindowSink(WindowSink paint) { g_windowSink.store(paint, std::memory_order_release); }

Said SaidSoFar() {
    std::lock_guard<std::mutex> lk(g_saidMu);
    return g_said;
}

void Say(const std::string& text, host_state::HostStatusKind kind) {
    UE_LOGI("host_notice: %s", ue_wrap::log::Text(text).c_str());
    {
        std::lock_guard<std::mutex> lk(g_saidMu);
        if (kind == host_state::HostStatusKind::Failed) {
            ++g_said.failed;
            g_said.lastFailed = text;
        } else if (kind == host_state::HostStatusKind::Unlisted) {
            ++g_said.unlisted;
        }
    }
    // The window and the hint are the game thread's, whichever thread said the outcome.
    const bool failed = kind == host_state::HostStatusKind::Failed;
    ue_wrap::game_thread::Post([text, failed] {
        // While the host window is open the outcome is read on its status line, where the player is looking.
        if (const WindowSink paint = g_windowSink.load(std::memory_order_acquire); paint && paint(text, failed)) return;
        // Otherwise the hint feed says it: in the game's hint on the local player or, at the main menu where no player exists, on
        // the Start game screen; in the chat when the player's settings route it there.
        coop::hint_feed::Style st;
        st.level = failed ? 2 : 0;
        coop::hint_feed::Say(text, coop::hint_feed::Kind::HostNotice, st);
    });
}

std::string CouldNotStartText(const net::Refusal& r) {
    const auto& info = net::Describe(r.code);
    char text[1024];
    // A held UDP port is said by its own sentence alone, which names the port and the holder on one line and what to do on the
    // next.
    int port = 0;
    bool sameProgram = false;
    std::string program;
    if (r.code == net::EndReason::UdpPortInUse && net::ReadUdpPortDetail(r.detail, port, sameProgram, program)) {
        const char* const who = sameProgram    ? l10n::T("another copy of the game")
                                : program.empty() ? l10n::T("another program")
                                                  : program.c_str();
        l10n::Fmt(text, sizeof(text),
                  l10n::T("UDP port %1$u is used by %2$s.\nClose it, or change the port in Settings > Multiplayer: Hosting."),
                  static_cast<unsigned>(port), who);
        return text;
    }
    // A save another game hosts is said by its own sentence, in place of a connection code.
    if (r.code == net::EndReason::CouldNotStart && r.detail == net::kSaveHostedElsewhereDetail)
        return l10n::T("Could not start multiplayer: another copy of the game is hosting this save. Two games cannot host one save.");
    // A NAT traversal host whose player chose relay only and whose game the server list did not take: why, and what the player
    // can do.
    if (r.code == net::EndReason::CouldNotStart && r.detail == net::kRelayListSilentDetail)
        return l10n::T("Could not start multiplayer: the server list did not answer, so this game could only start with your IP "
                       "visible, and you chose Relay only. Try again in a minute, or change Route (ICE) in Settings > "
                       "Multiplayer: Connection.");
    if (r.code == net::EndReason::CouldNotStart && r.detail.rfind(net::kRelayListRefusedDetail, 0) == 0) {
        const std::string phrase = RefusalPhrase(r.detail.substr(std::strlen(net::kRelayListRefusedDetail)));
        if (phrase.empty())
            return l10n::T("Could not start multiplayer: the server list refused this game, so it could only start with your "
                           "IP visible, and you chose Relay only. To host anyway, change Route (ICE) in "
                           "Settings > Multiplayer: Connection.");
        l10n::Fmt(text, sizeof(text),
                  l10n::T("Could not start multiplayer: the server list refused this game (%s), so it could only start with "
                          "your IP visible, and you chose Relay only. To host anyway, change Route (ICE) in Settings > "
                          "Multiplayer: Connection."),
                  phrase.c_str());
        return text;
    }
    // A port Windows would not open is said with its number, in the shape of a held one.
    if (r.code == net::EndReason::CouldNotStart && r.detail.rfind(net::kUdpPortShutDetail, 0) == 0) {
        l10n::Fmt(text, sizeof(text),
                  l10n::T("Windows did not let the game open UDP port %s.\nChange the port in Settings > Multiplayer: Hosting."),
                  r.detail.c_str() + std::strlen(net::kUdpPortShutDetail));
        return text;
    }
    // Every other refusal is said by its code's own sentence; its detail is the log's (RefusalForLog).
    if (r.code == net::EndReason::CouldNotStart)
        return l10n::T("Could not start multiplayer: the network part did not start. Try again; if that does not help, restart the "
                       "game.");
    l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: %s"), l10n::T(info.text));
    // The code's id follows the sentence, untranslated, so what a player reads off the screen names the refusal.
    return std::string(text) + " (" + info.id + ")";
}

std::string RefusalForLog(const net::Refusal& r) {
    std::string out = std::string("[") + net::Describe(r.code).id + "] ";
    // The detail of a held port names another program, a personal value.
    return out + (r.code == net::EndReason::UdpPortInUse ? "another process holds the UDP port" : ue_wrap::log::Text(r.detail).c_str());
}

std::string WithHostAgain(std::string said) {
    said += '\n';
    said += l10n::T("To host again, leave to the main menu, open Start game and press Host this game.");
    return said;
}

void SayCouldNotStart(const net::Refusal& r) {
    Say(WithHostAgain(CouldNotStartText(r)), host_state::HostStatusKind::Failed);
}

std::string RefusalWord(const net::lobby::HostInfo& info) {
    return info.refusedWord.empty() ? std::to_string(info.refusedStatus) : info.refusedWord;
}

std::string RefusalPhrase(const std::string& word) {
    if (word == "blocked") return l10n::T("you are blocked there");
    if (word == "build-too-old") return l10n::T("this Multivoid build is too old, update it");
    return {};
}

bool RunRefusalPhraseSelftest() {
    // The last two are an answer with no phrase of its own, as the announcer hands it over (cut to its length), and another.
    const bool pass = RefusalPhrase("blocked") == l10n::T("you are blocked there") &&
                      RefusalPhrase("build-too-old") == l10n::T("this Multivoid build is too old, update it") &&
                      RefusalPhrase("this build is too old to host --").empty() && RefusalPhrase("bad-proof").empty();
    if (pass) UE_LOGI("host_notice refusal phrase selftest: 4/4 PASS");
    else UE_LOGE("host_notice refusal phrase selftest FAIL: a server list's answer is worded wrong");
    return pass;
}

void SayRefused(const net::lobby::HostInfo& info) {
    const std::string phrase = RefusalPhrase(RefusalWord(info));
    char text[256];
    const char* said = l10n::T("The server list refused to list this game.");
    if (!phrase.empty()) {
        l10n::Fmt(text, sizeof(text), l10n::T("The server list refused to list this game (%s)."), phrase.c_str());
        said = text;
    }
    Say(said, host_state::HostStatusKind::Unlisted);
}

void SayCancelled() {
    Say(l10n::T("Multiplayer cancelled: you left the world."), host_state::HostStatusKind::Failed);
}

void SayPlayingAlone() {
    Say(WithHostAgain(l10n::T("This game is not hosted: the world that loaded is not the one Multivoid was waiting for. You are "
                              "playing alone.")),
        host_state::HostStatusKind::Failed);
}

}  // namespace coop::host_notice
