// harness/world_boot.cpp -- see harness/world_boot.h.

#include "harness/world_boot.h"

#include "harness/pump.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/dev/join_abort_drill.h"
#include "coop/items/inventory_wait.h"  // how long a silence about the inventory is
#include "coop/items/player_inventory_sync.h"
#include "coop/net/bulk/bulk_receive.h"
#include "coop/net/end_reason.h"
#include "coop/net/session.h"
#include "coop/save/save_transfer.h"
#include "coop/session/join_progress.h"
#include "coop/session/shutdown.h"
#include "coop/session/world_load_episode.h"
#include "coop/text/utf8_codec.h"
#include "ui/join_cover.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/game_mode.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace harness::world_boot {
namespace {

namespace GT  = ue_wrap::game_thread;
namespace cfg = coop::config;

// The process's one session object, read for its role and state and stopped when a join this
// module is driving cannot reach a world.
coop::net::Session& S() { return harness::session_runtime::Session(); }

// A join that reached this machine's own world load and could not finish it. Every exit from the
// boot below either has the host's world or has come through here: the reason is stashed for the
// modal, the join state goes (the cover with it, unless a world has to be left, which stays covered),
// the client session ends -- EndClientSession stops it, tears its coop state down and puts the player
// at the menu with the browser -- so the pump is not left running the full gameplay tick. The shape is
// the abort branch's, deliberately -- the difference between a player cancelling and a world refusing
// to load is what the dialog says, not what the harness does.
void FailJoinNoWorld_(coop::net::EndReason code, const char* detail) {
    const harness::pump::PhaseScope quiet(harness::pump::Phase::Off);  // no session tick between the steps
    coop::join_progress::Fail(code, detail);  // stash the notice and win the abort
    harness::session_runtime::CoverTheWayOut();
    coop::join_progress::Reset();             // this drains the abort flag too
    harness::session_runtime::EndClientSession("join could not load the host's world");
    ue_wrap::log::Flush();
}

// A join the player cancelled or the watchdog failed while this thread was still driving it, before the level open.
// Quiet first: no session tick may find the join active over a session the stop below has already driven to
// Disconnected, and fail it. The player is still at the menu here, so the end opens the browser at
// once. A link lost in the inventory wait comes through here too, but the pump has already ended that session and its
// flee reloads the menu: then this end does nothing, and no browser opens.
// `where` is a literal naming the wait; the log and the session's end both carry it.
void AbortJoin_(const char* where) {
    const harness::pump::PhaseScope quiet(harness::pump::Phase::Off);
    UE_LOGI("harness: %s", where);
    coop::join_progress::Reset();  // the join state goes, the cover with it; this drains the abort flag too
    harness::session_runtime::EndClientSession(where);
    ue_wrap::log::Flush();
}

// The new_game_rules row, "key=value;key=value", handed to the fresh boot so its blank save starts
// with those world rules. A rule is split at its first '='; one with no key or no '=' is named and
// skipped. A key the game's rules do not have is named by the engine when it writes the save.
void HandFreshGameRules() {
    const std::string raw = cfg::ResolveString(coop::config_registry::rows::new_game_rules);
    std::vector<std::pair<std::string, std::string>> rules;
    std::string applied;
    size_t pos = 0;
    while (pos <= raw.size() && !raw.empty()) {
        size_t end = raw.find(';', pos);
        if (end == std::string::npos) end = raw.size();
        std::string item = raw.substr(pos, end - pos);
        pos = end + 1;
        const size_t a = item.find_first_not_of(" \t");
        if (a == std::string::npos) continue;
        item = item.substr(a, item.find_last_not_of(" \t") - a + 1);
        const size_t eq = item.find('=');
        if (eq == std::string::npos || eq == 0) {
            UE_LOGW("harness: new game rule '%s' is not key=value; skipped", item.c_str());
            continue;
        }
        rules.emplace_back(item.substr(0, eq), item.substr(eq + 1));
        if (!applied.empty()) applied += ',';
        applied += item;
    }
    ue_wrap::engine::SetFreshGameRules(rules);
    if (!rules.empty()) UE_LOGI("harness: new game rules applied: %s", applied.c_str());
}

// The mode of a fresh New Game no caller named: story, the campaign the game itself opens on, unless the dev row
// new_game_mode asks a drill's world to start in Sandbox or Halloween.
int UnnamedFreshMode() {
    if (!cfg::MasterEnabled()) return ue_wrap::game_mode::kStory;
    const std::string mode = cfg::ResolveEnum(coop::config_registry::rows::new_game_mode);
    if (mode != "sandbox" && mode != "halloween") return ue_wrap::game_mode::kStory;
    UE_LOGI("harness: new_game_mode=%hs -- the fresh New Game starts in that mode", mode.c_str());
    return mode == "sandbox" ? ue_wrap::game_mode::kSandbox : ue_wrap::game_mode::kHalloween;
}

}  // namespace

bool BootStorySaveBlocking(bool forceFresh, const wchar_t* slotOverride, int forceGameMode) {
    // ONE world load at a time, whoever asks. Two threads can reach this now -- the TimelineThread
    // driving a join, and the menu-autoload worker -- and two concurrent loads do not corrupt each
    // other's state (nothing here is static) but they do race the engine's `open` and the host-slot
    // string behind it. A second entrant is refused by name rather than left to an undefined
    // window, which is the answer this owes under the mid-activity-join rule.
    static std::atomic<bool> s_loading{false};
    bool idle = false;
    if (!s_loading.compare_exchange_strong(idle, true, std::memory_order_acq_rel)) {
        UE_LOGW("harness: a world load is already running -- refusing a second one ('%ls')",
                slotOverride ? slotOverride : L"<configured slot>");
        return false;
    }
    struct Release { ~Release() { s_loading.store(false, std::memory_order_release); } } _r;

    // A blank New Game is the deterministic baseline the host's snapshot mirrors onto; chosen by
    // `forceFresh`, by VOTVCOOP_FRESH=1 (the test launcher sets it for the client) or by the
    // fresh_boot ini row.
    const bool freshBoot =
        !slotOverride && (forceFresh || cfg::ResolveFlag(coop::config_registry::rows::fresh_boot));
    // A blank New Game has no slot file, so nothing names its mode but the caller. A slot boot derives
    // its own and wants -1.
    const int freshMode = ue_wrap::game_mode::IsValid(forceGameMode) ? forceGameMode
                          : freshBoot                                ? UnnamedFreshMode()
                                                                     : ue_wrap::game_mode::kStory;
    // The save slot: an explicit override, else the VOTVCOOP_SAVE / ini `save` row (the test
    // launcher pins the host's per run), else the default.
    std::wstring slot;
    if (slotOverride) {
        slot = slotOverride;
    } else {
        // VOTVCOOP_SAVE rides the row inside ResolveString.
        std::string slotA = cfg::ResolveString(coop::config_registry::rows::save);
        slot = coop::text::FromUtf8Lossy(slotA.data(), slotA.size());  // the config is UTF-8: a Cyrillic slot stays one
    }
    if (freshBoot) {
        UE_LOGI("harness: target FRESH New Game (blank save) in mode %d (%s)", freshMode,
                ue_wrap::game_mode::NameOrOrdinal(freshMode).c_str());
        HandFreshGameRules();
    } else
        UE_LOGI("harness: target SAVE slot '%s' (its name carries its mode)", ue_wrap::log::Text(slot).c_str());
    // Between asks the game thread runs the join cover's tick, so its line and bar keep moving while the world comes
    // up. One tick waits at a time: a blocking load drains none until it ends.
    auto tickWaiting = std::make_shared<std::atomic<bool>>(false);
    for (int i = 0; i < 80; ++i) {  // ~120 s cap (boot + omega + level load)
        if (coop::shutdown::IsShuttingDown()) {
            UE_LOGI("harness: BootStorySaveBlocking aborting -- shutdown signaled");
            return false;
        }
        auto st = std::make_shared<std::atomic<int>>(0);  // 0 pending,1 retry,2 ok
        GT::Post([slot, st, freshBoot, forceGameMode, freshMode] {
            const bool inGame =
                freshBoot ? ue_wrap::engine::StartFreshGame(freshMode)
                          : ue_wrap::engine::LoadStorySave(slot.c_str(), forceGameMode);
            st->store(inGame ? 2 : (ue_wrap::engine::LoadRefused() ? 3 : 1));
        });
        // Shutdown-aware: a posted task that
        // the game thread never drains -- which is every moment of a blocking level load -- held
        // this thread for as long as it lasted, teardown included.
        while (st->load() == 0 && !coop::shutdown::IsShuttingDown()) ::Sleep(5);
        if (st->load() == 2) {
            return true;
        }
        if (st->load() == 3) {
            // The reason is the engine layer's error line; waiting out the cap would only hide it.
            UE_LOGE("harness: the world load was REFUSED for '%s' (fresh_boot=%d) -- see the engine_save error above",
                    ue_wrap::log::Text(slot).c_str(), freshBoot ? 1 : 0);
            return false;
        }
        for (int step = 0; step < 30 && !coop::shutdown::IsShuttingDown(); ++step) {   // 1500 ms to the next ask
            if (!tickWaiting->exchange(true)) {
                GT::Post([tickWaiting] {
                    ui::join_cover::Tick();
                    tickWaiting->store(false);
                });
            }
            ::Sleep(50);
        }
    }
    UE_LOGW("harness: did not reach gameplay in time (fresh_boot=%d, '%s')", freshBoot ? 1 : 0, ue_wrap::log::Text(slot).c_str());
    return false;
}

void DriveMenuModeJoinWorldBoot() {
    namespace ST = coop::save_transfer;
    // NO CLOCK ON THIS LOOP. It ends when the transfer reaches a state, when the player cancels,
    // when the link dies -- or when join_progress's phase watchdog fails the join by name and sets
    // the abort this loop drains. The 120 s cap that used to sit here answered a transfer that was
    // merely SLOW by booting a fresh world and finishing the join in it, telling the player
    // nothing: it declared the host's save "unavailable/failed" while the host was still streaming
    // it, and the joiner ended up standing in a world that was not the host's.
    bool aborted = false;
    {
        // The transfer lives in the session tick (the connect edge sends the Request, event_feed delivers Begin,
        // the host pumps chunks), so the frames run it during this wait: without it the join stands at
        // "Connecting".
        const harness::pump::PhaseScope pumped(harness::pump::Phase::Menu);
        for (;;) {
            const ST::ClientState st = ST::GetClientState();
            if (st == ST::ClientState::ReadySlotWritten ||
                st == ST::ClientState::NoSaveAvailable ||
                st == ST::ClientState::Failed) break;
            if (coop::shutdown::IsShuttingDown()) return;
            if (coop::join_progress::TakeAbortRequest()) { aborted = true; break; }
            if (!coop::join_progress::Active()) { aborted = true; break; }  // the cover came down
            if (!S().running()) { aborted = true; break; }                  // connect died
            // Feed the join's cover the download's real progress, polled here (this loop runs at ~60
            // Hz on the timeline thread for the whole transfer) rather than pushed from the chunk sink,
            // so the net thread gains no per-chunk work. Without it the longest phase of a join, ~17 s
            // at 1 MB/s, showed a marquee.
            {
                uint32_t doneB = 0, totalB = 0;
                coop::save_transfer::GetProgress(doneB, totalB);
                coop::join_progress::NoteDownload(doneB, totalB);
            }
            harness::pump::TickWatchdogs();
            ::Sleep(16);  // ~60 Hz, same cadence as the play loop
        }
    }
    if (aborted) {
        AbortJoin_("menu-mode join aborted during the save transfer");
        return;
    }
    // The blob is in, or there was none. Everything past here is the engine loading a world, 30-60
    // s with nothing reporting progress: say so, and drop the byte bar, which pegged at 100% reads
    // as a hang.
    coop::join_progress::BeginWorldLoad();
    // The load holds the game thread from its first call, so the cover says it before that call and a few frames
    // draw it: otherwise the panel stands on the finished download for the whole load.
    GT::RunAndWait([](std::atomic<int>& done) { ui::join_cover::Tick(); done.store(1); });
    ::Sleep(100);
    // Wait, the session tick running, for the host's per-player inventory blob before the load, so the
    // pre-materialise hook has this client's inventory at load time. The host pushes it the moment
    // our guid arrives, so it has almost always landed during the transfer wait; this is the safety
    // barrier.
    // True to go on with the load. False means the join is over: cancelled or failed and torn down here, or the
    // process is shutting down.
    auto waitForApplyBlob = []() -> bool {
        namespace PIS = coop::player_inventory_sync;
        namespace BK = coop::net::bulk;
        if (PIS::HasPendingApply()) return true;
        const harness::pump::PhaseScope pumped(harness::pump::Phase::Menu);  // the profile arrives in the session tick
        ULONGLONG heardAt = ::GetTickCount64();  // the wait's start, then each look that found more of the profile than before
        uint64_t mostBytes = 0, sawBytes = 0, sawTotal = 0;
        const bool deaf = coop::dev::join_abort_drill::WaitIgnoresAbort();  // [dev] the drill's red
        while (!PIS::HasPendingApply()) {
            if (coop::shutdown::IsShuttingDown()) return false;
            // The frames are alive in this wait, so the cover's Cancel and a watchdog's Fail are heard
            // here: the transfer loop's three questions, in its order.
            const bool heard = !deaf && coop::join_progress::TakeAbortRequest();
            if (heard || !coop::join_progress::Active() || !S().running()) {
                coop::dev::join_abort_drill::OnInventoryWaitEnded(heard);  // [dev]
                AbortJoin_("menu-mode join aborted during the wait for the inventory");
                return false;
            }
            // The host sends this the moment the slot's guid arrives and retries every tick on a
            // refusal, and it always has something to send -- the stored profile, its file, or the
            // starter kit, never another player's. So a blob that never arrives is a host that is
            // not doing what it owes, and the bound says so by name. The bound is on silence: a
            // profile that is still arriving is waited for. It used to load ANYWAY and let
            // the apply hook empty the host's items out of the save object: the player walked into
            // the world with someone else's emptied inventory and was told nothing, and this
            // session then reported no inventory back.
            uint64_t bytes = 0, total = 0;  // both zero with no profile stream open
            if (BK::ReceiveProgress(BK::kTypeProfile, bytes, total)) {
                if (bytes > mostBytes) {
                    mostBytes = bytes;
                    heardAt = ::GetTickCount64();
                    coop::join_progress::NoteProfileBytes();
                }
                sawBytes = bytes;
                sawTotal = total;
            }
            constexpr auto kSilence = coop::inventory_wait::kJoinerSilence;
            constexpr auto kSilenceMs = std::chrono::duration_cast<std::chrono::milliseconds>(kSilence).count();
            if (::GetTickCount64() - heardAt > static_cast<ULONGLONG>(kSilenceMs)) {
                coop::dev::join_abort_drill::OnInventoryBoundExpired();  // [dev] the drill's failure
                const long long secs = static_cast<long long>(kSilence.count());
                char came[96];
                std::snprintf(came, sizeof(came), "no inventory arrived in %llds", secs);
                if (sawTotal != 0)
                    std::snprintf(came, sizeof(came), "%llu of %llu bytes of the inventory came, then nothing for %llds",
                                  static_cast<unsigned long long>(sawBytes), static_cast<unsigned long long>(sawTotal), secs);
                const std::string detail = std::string(came) +
                    ", and loading without it would put you in the world with an emptied inventory";
                FailJoinNoWorld_(coop::net::EndReason::ProfileNotSent, detail.c_str());
                return false;
            }
            harness::pump::TickWatchdogs();
            ::Sleep(16);
        }
        UE_LOGI("harness: inventory apply blob ready -- proceeding to load the world");
        return true;
    };

    // Arm the world-load episode before the boot that triggers the game's loadObjects pre-delete:
    // during that load the destroy seam suppresses the keyed-prop destroys this client's world
    // rebuild churns, which would otherwise reach the host and destroy its authoritative copies by
    // key (a bare join once emptied the host from 3,345 keyed props to 1,255).
    // join_membership_sweep ends the episode at load-tail quiescence. The sole, client-only arm
    // site, causally before the burst on every path.
    coop::world_load_episode::Arm();

    if (ST::GetClientState() == ST::ClientState::ReadySlotWritten) {
        // Load the host's world from the downloaded slot; ResetCachedSave first, so a rejoin in
        // this process does not re-register a stale cached save. The slot is per pid; the mode came
        // over the wire.
        const std::wstring slot = ST::CoopSlotName();
        const int mode = static_cast<int>(ST::ReceivedGameMode());
        UE_LOGI("harness: save received -- loading coop slot '%s' (mode=%d)", ue_wrap::log::Text(slot).c_str(), mode);
        auto rst = std::make_shared<std::atomic<int>>(0);
        GT::Post([rst] { ue_wrap::engine::ResetCachedSave(); rst->store(1); });
        while (rst->load() == 0 && !coop::shutdown::IsShuttingDown()) ::Sleep(5);
        if (!waitForApplyBlob()) return;
        coop::player_inventory_sync::BeginJoinApply();
        // No abort is read inside the boot: a cancel after the level open would race the travel; the play loop answers it.
        if (!BootStorySaveBlocking(/*forceFresh=*/false, slot.c_str(), mode)) {
            // NOT a fresh boot. The world we were given is the world this join is about, and an
            // engine that will not load it has ended the join, not changed its subject.
            FailJoinNoWorld_(coop::net::EndReason::WorldWouldNotLoad,
                             "the engine did not reach gameplay with the world the host sent");
        }
        return;
    }
    if (ST::GetClientState() == ST::ClientState::NoSaveAvailable) {
        // The one legitimate fresh boot: the host HAS no save, said so, and a blank world is the
        // correct answer rather than a substitute for one. (ArmBeginNoSave_ sends this on purpose.)
        const int freshMode = static_cast<int>(ST::ReceivedGameMode());
        UE_LOGI("harness: the host has no save -- fresh-booting the ephemeral baseline in the "
                "host's mode %d, as asked", freshMode);
        if (!waitForApplyBlob()) return;
        coop::player_inventory_sync::BeginJoinApply();
        // No abort is read inside the boot: a cancel after the level open would race the travel; the play loop answers it.
        if (!BootStorySaveBlocking(/*forceFresh=*/true, /*slotOverride=*/nullptr, freshMode))
            FailJoinNoWorld_(coop::net::EndReason::WorldWouldNotLoad,
                             "the engine did not reach gameplay with a fresh world");
        return;
    }
    // ClientState::Failed: the Save stream ended without the slot written -- a refused Begin, a CRC mismatch, a failed
    // slot write, an abort (the save_transfer line above names which). A stream ended by the link or the session never
    // reaches here: the link-close notice or the stop ends the join. This used to fresh-boot too, under a log line that
    // blamed the host.
    FailJoinNoWorld_(coop::net::EndReason::WorldUnusable,
                     "the world did not arrive in a usable state (the save_transfer log line names the cause)");
}

}  // namespace harness::world_boot
