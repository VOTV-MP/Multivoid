// coop/dev/chat_drill_native_client.cpp -- the native arm on client 1: its join seed, its missing microphone, and after the
// host's last leg its bar's release and its leave with the bar open. See coop/dev/chat_drill_native.h.

#include "chat_drill_native_detail.h"

#include "coop/comms/chat_feed.h"
#include "coop/input/input_owner.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "ui/chat/chat_bar.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

namespace coop::dev::chat_drill_native::detail {
namespace {

namespace CF = coop::chat_feed;
namespace U  = ue_wrap::umg;
namespace WI = ue_wrap::world_identity;
namespace Dev = ui::pause_players::dev;
using ui::chat_lines::DrillRow;

constexpr uint64_t kHostBoundMs = 1800000;   // the host's legs and reds
constexpr size_t kSeedEnough = 20;           // rows that make the seed's spread worth judging

bool StoreHolds(const char* part) {
    bool found = false;
    CF::ForEachLine([&](const CF::LineView& v) { found = found || v.text.find(part) != std::string_view::npos; });
    return found;
}

// The history a joiner was seeded with: built a little a tick, in the lines' order.
bool JoinSeed() {
    size_t retained = 0;
    if (!WaitUntil("the seeded history to be built", [&] {
            retained = 0;
            CF::ForEachLine([&](const CF::LineView& v) { retained += v.live ? 0 : 1; });
            std::vector<DrillRow> history, live;
            ui::chat_lines::RowsForDrill(history, live);
            return !coop::join_progress::Active() && retained > 0 && history.size() == retained &&
                   !ui::chat_lines::ReadForDrill().rebuilding;
        }))
        return false;
    if (retained < kSeedEnough) return Invalid("the join seed held %zu lines, too few to judge its spread", retained);
    const Rows rows = ReadRows();
    const auto view = View();
    if (view.builtPeak > 2) return Failed("burst", "the join seed built %d history rows in one tick", view.builtPeak);
    bool ordered = true;
    Q([&] {
        for (size_t i = 0; i < rows.history.size(); ++i)
            ordered = ordered && (i == 0 || rows.history[i - 1].key < rows.history[i].key) &&
                      U::ChildAt(view.history, static_cast<int32_t>(i)) == rows.history[i].box;
        return true;
    });
    if (!ordered) return Failed("order", "the seeded history is not in the lines' order");
    Note("join_seed PASS: %zu rows, at most %d a tick", rows.history.size(), view.builtPeak);
    return true;
}

// The microphone word on the player's own card, wherever the list stands it.
std::wstring OwnCardMic() {
    namespace M = ui::pause_players::model;
    for (int rank = 0; const M::Entry* const e = M::At(rank); ++rank)
        if (e->isLocal) return Dev::CardMic(rank);
    return {};
}

// Joined with no microphone: the hint comes after the join's cover, and the player's own card says so. The cover takes every key
// until it has faded, the drill's Escape too, so the leg waits for it to be gone.
bool NoMicrophone() {
    if (!WaitUntil("the join's cover to go from the player's own world", [] {
            return !coop::join_progress::Active() && !coop::input::input_owner::CoverUp() &&
                   coop::players::Registry::Get().Local() != nullptr;
        }))
        return false;
    const char* const hint = "No microphone found";   // the start of the notice, in English as a rig's peers run
    if (!WithinFrames(900, [hint] { return coop::hint_feed::CountEmitted(hint) > 0; }))
        return Failed("no_hint", "no hint said that no microphone was found");
    if (!Press(VK_ESCAPE)) return false;
    if (!WithinFrames(120, [] { return ui::pause_menu_state::IsPauseMenuOpen(); }))
        return Invalid("the pause menu did not open for the Players page");
    bool ok = Click([] { return Dev::PlayersButton(); }, "the Players button");
    ok = ok && (WithinFrames(120, [] { return Dev::PageShownNow(); }) || Invalid("the Players page did not show"));
    if (ok) {
        ok = WithinFrames(120, [] { return OwnCardMic() == L"no microphone"; }) ||
             Failed("card", "the player's own card does not say there is no microphone");
    }
    ok = ClosePause() && ok;
    if (ok) Note("no_microphone PASS: the hint came and the own card says it");
    return ok;
}

// The release path of the bar, then a leave with the bar open.
bool Release() {
    if (!OpenBar()) return false;
    Q([] { ui::chat_bar::ReleaseForDrill(); return true; });
    if (!Frames(5)) return false;
    if (ui::chat_bar::IsOpen()) return Failed("release", "the released bar still reads open");
    bool owns = false;
    Q([&] { owns = coop::input::input_owner::OverlayOwnsText(); return true; });
    if (owns) return Failed("release", "the released bar still owns the keyboard");
    if (!ReopenBar("t_dead_after_release") || !CloseBar()) return false;
    Note("release_direct PASS: the bar released by its own path reads shut, holds no keyboard, and opens again");

    unsigned releases = 0;
    Q([&] { releases = ui::chat_bar::ReleasesForDrill(); return true; });
    if (!OpenBar()) return false;
    uint32_t world = 0;
    StopWatchingWorld();
    if (!Q([&] {
            world = WI::Generation();
            return ue_wrap::engine::ReturnToMainMenu();
        }))
        return Invalid("the leave to the main menu could not be called");
    if (!WaitUntil("the world to change and the bar to be shut",
                   [world] { return WI::Generation() != world && !ui::chat_bar::IsOpen(); }))
        return false;
    bool released = false;
    Q([&] { released = ui::chat_bar::ReleasesForDrill() != releases; return true; });
    if (released) Note("release PASS: the screen released the bar at the leave");
    else Note("release INVALID: the session's end closed the bar before the screen released it");
    return true;
}

bool HostLegs() { return WaitUntil("the host's last leg", [] { return StoreHolds(kHostDone); }, kHostBoundMs); }

}  // namespace

void RunClient() {
    struct Step {
        const char* name;
        bool (*run)();
    };
    static const Step kSteps[] = {{"join_seed", &JoinSeed}, {"no_microphone", &NoMicrophone}, {"host_legs", &HostLegs},
                                  {"release", &Release}};
    for (const Step& step : kSteps) {
        ClearReason();
        if (!step.run()) return Verdict(step.name);
    }
    Verdict(nullptr);
}

}  // namespace coop::dev::chat_drill_native::detail
