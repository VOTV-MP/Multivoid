// coop/dev/away_drill_read.cpp -- see coop/dev/away_drill_detail.h. What a plate on this screen holds of the away mark, read
// from the widgets the composer made, and the view turned to it.

#include "away_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/player/nameplate.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ui/game_icons.h"
#include "ui/nameplate_compose.h"
#include "ui/nameplate_widget.h"

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/slate_brush.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/world_identity.h"

#include <cmath>
#include <cstdint>
#include <optional>

namespace coop::dev::away_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace NC = ui::nameplate_compose;

constexpr uint8_t kCollapsed = 1, kHidden = 2;
constexpr uint32_t kPlacedTicks = 2;   // ticks the plate has been placed and visible since it was built

coop::nameplate::Snapshot g_snap;      // game thread only: too large to sit on the stack every tick

bool Near(float a, float b) { return std::fabs(a - b) < 0.001f; }

}  // namespace

Mark ReadMark(int slot, const char*& why) {
    why = "";
    coop::nameplate::GetSnapshot(g_snap);
    const coop::nameplate::Plate* plate = nullptr;
    for (int i = 0; i < g_snap.count; ++i)
        if (g_snap.plates[i].slot == slot) plate = &g_snap.plates[i];
    ui::nameplate_widget::Parts parts;
    if (!plate || !plate->onScreen || plate->alpha <= 0.02f) {
        why = "plate of the other player on this screen";
        return Mark::NotInView;
    }
    if (!ui::nameplate_widget::PartsOf(slot, parts) || parts.shownTicks < kPlacedTicks) {
        why = "plate widget of the other player placed and shown";
        return Mark::NotInView;
    }
    const std::optional<uint8_t> rootVis = U::WidgetVisibility(parts.root);
    if (!rootVis) { why = "the plate's visibility could not be read"; return Mark::Unreadable; }
    if (*rootVis == kCollapsed || *rootVis == kHidden) {
        why = "visible plate of the other player";
        return Mark::NotInView;
    }
    if (!parts.awayBox || !parts.away) { why = "the plate has no away mark though this peer's style shows it"; return Mark::Wrong; }
    const std::optional<uint8_t> boxVis = U::WidgetVisibility(parts.awayBox);
    if (!boxVis) { why = "the mark's visibility could not be read"; return Mark::Unreadable; }
    if (*boxVis == kCollapsed || *boxVis == kHidden) return Mark::Absent;
    ue_wrap::slate_brush::ImageCell cell;
    if (!ue_wrap::slate_brush::ReadImageCell(parts.away, cell)) { why = "the mark's brush could not be read"; return Mark::Unreadable; }
    void* const sheet = ui::game_icons::Texture(ui::game_icons::Icon::EmojiSheet);
    if (!sheet || cell.resource != sheet) { why = "the mark's image does not hold the game's emoji sheet"; return Mark::Wrong; }
    if (!cell.regionValid || !Near(cell.u0, NC::kAwayU0) || !Near(cell.v0, NC::kAwayV0) || !Near(cell.u1, NC::kAwayU1) ||
        !Near(cell.v1, NC::kAwayV1)) {
        why = "the mark's image does not show the computer's cell";
        return Mark::Wrong;
    }
    return Mark::Shown;
}

void LookAtPlate(int slot) {
    void* const me = coop::players::Registry::Get().Local();
    coop::RemotePlayer* const other = coop::players::Registry::Get().Puppet(slot);
    void* const controller = ue_wrap::world_identity::LocalController();
    ue_wrap::FVector eye{}, anchor{};
    if (!me || !other || !other->valid() || !controller || !E::ReadMainPlayerCameraLocation(me, eye) ||
        !other->TryGetPlateAnchor(anchor))
        return;
    E::SetControlRotation(controller, coop::director::LookAt(eye, anchor));
}

}  // namespace coop::dev::away_drill::detail
