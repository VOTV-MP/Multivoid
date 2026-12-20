// coop/dev/nameplate_drill_layout.cpp -- the nameplate drill's check of where the lines of a plate stand. See
// nameplate_drill_detail.h (CheckLayout).

#include "nameplate_drill_detail.h"

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <cmath>
#include <cstdio>

namespace coop::dev::nameplate_drill::detail {
namespace {

namespace PS = coop::plate_style;
namespace U  = ue_wrap::umg;

constexpr float kCentreTolPx = 2.f;   // how far a line's centre may sit from the plate's
constexpr float kLineTolPx = 2.f;     // how far the items of one line may sit from each other vertically
constexpr float kEdgeSlackPx = 1.f;   // the touching edges of two lines

struct Rc {
    float l = 0.f, t = 0.f, r = 0.f, b = 0.f;
    float Cx() const { return (l + r) * 0.5f; }
    float Cy() const { return (t + b) * 0.5f; }
};

// The widget's rect in absolute desktop space; false for a missing widget or one that holds no geometry (collapsed).
bool RectOf(void* w, Rc& rc) {
    ue_wrap::FVector2D tl{}, sz{};
    if (!w || !U::WidgetScreenRect(w, tl, sz) || sz.X <= 0.f || sz.Y <= 0.f) return false;
    rc = Rc{tl.X, tl.Y, tl.X + sz.X, tl.Y + sz.Y};
    return true;
}

bool Collapsed(void* w) { return w && ue_wrap::umg::WidgetVisibility(w).value_or(0xFF) == 1; }

bool Say(char* why, size_t n, const char* what, bool& invalid, bool unread) {
    invalid = unread;
    std::snprintf(why, n, unread ? "the %s's rect could not be read" : "%s", what);
    return false;
}

}  // namespace

bool CheckLayout(const ui::nameplate_widget::Parts& p, const PS::PlateSpec& spec, bool& invalid, char* why, size_t n) {
    invalid = false;
    const PS::Place place = PS::EffectivePlace(spec);
    Rc plate, name;
    if (!RectOf(p.root, plate)) return Say(why, n, "plate", invalid, true);
    if (!RectOf(p.nameRow, name)) return Say(why, n, "name line", invalid, true);
    const float cx = plate.Cx();
    if (std::fabs(name.Cx() - cx) > kCentreTolPx) return Say(why, n, "the name line is not centred on the plate", invalid, false);

    Rc stats;
    const bool hasStats = p.stats && RectOf(p.stats, stats);
    if (p.stats && !hasStats && !Collapsed(p.stats) && (p.foodText || p.sleepText))
        return Say(why, n, "stats row", invalid, true);
    if (hasStats && std::fabs(stats.Cx() - cx) > kCentreTolPx)
        return Say(why, n, "the stats row is not centred on the plate", invalid, false);

    if (place == PS::Place::Stats) {
        if (!p.healthBox) return Say(why, n, "the health item is not in the stats row", invalid, false);
        if (Collapsed(p.healthBox)) {
            // Hurt at full health: the heart and the number are in the collapsed item, so the first thing in the row is hunger.
            if (!p.foodText && !p.sleepText) return true;
            if (!hasStats) return Say(why, n, "the stats row", invalid, true);
            return true;
        }
        Rc heart, num, food, sleep;
        if (!p.healthHeart) return Say(why, n, "the health item has no heart", invalid, false);
        if (!RectOf(p.healthHeart, heart)) return Say(why, n, "heart", invalid, true);
        if (!RectOf(p.healthText, num)) return Say(why, n, "health number", invalid, true);
        if (!hasStats) return Say(why, n, "stats row", invalid, true);
        const bool hasFood = p.foodText && RectOf(p.foodText, food);
        const bool hasSleep = p.sleepText && RectOf(p.sleepText, sleep);
        if (heart.r > num.l + kEdgeSlackPx) return Say(why, n, "the heart is not left of the number", invalid, false);
        if (std::fabs(heart.Cy() - num.Cy()) > kLineTolPx) return Say(why, n, "the heart is not on the number's line", invalid, false);
        const Rc* last = &num;
        if (hasFood) {
            if (num.r > food.l + kEdgeSlackPx) return Say(why, n, "the number is not left of hunger", invalid, false);
            if (std::fabs(num.Cy() - food.Cy()) > kLineTolPx) return Say(why, n, "the number is not on hunger's line", invalid, false);
            last = &food;
        }
        if (hasSleep) {
            if (last->r > sleep.l + kEdgeSlackPx) return Say(why, n, "sleep is not right of the items before it", invalid, false);
            if (std::fabs(num.Cy() - sleep.Cy()) > kLineTolPx) return Say(why, n, "the number is not on sleep's line", invalid, false);
        }
        return true;
    }

    // The health has its own line: above or below the name, or under the stats row (below the name with no stats).
    Rc health;
    const bool hasHealth = p.healthBox && !Collapsed(p.healthBox);
    if (hasHealth) {
        if (!RectOf(p.healthBox, health)) return Say(why, n, "health line", invalid, true);
        if (std::fabs(health.Cx() - cx) > kCentreTolPx) return Say(why, n, "the health line is not centred on the plate", invalid, false);
    }
    switch (place) {
    case PS::Place::Above:
        if (hasHealth && health.b > name.t + kEdgeSlackPx) return Say(why, n, "the health is not over the name", invalid, false);
        if (hasStats && stats.t < name.b - kEdgeSlackPx) return Say(why, n, "the stats row is not under the name", invalid, false);
        break;
    case PS::Place::Below:
        if (hasHealth && name.b > health.t + kEdgeSlackPx) return Say(why, n, "the health is not under the name", invalid, false);
        if (hasHealth && hasStats && health.b > stats.t + kEdgeSlackPx)
            return Say(why, n, "the stats row is not under the health", invalid, false);
        break;
    case PS::Place::UnderStats:
        if (hasStats && name.b > stats.t + kEdgeSlackPx) return Say(why, n, "the stats row is not under the name", invalid, false);
        if (hasHealth && hasStats && stats.b > health.t + kEdgeSlackPx)
            return Say(why, n, "the health is not under the stats row", invalid, false);
        if (hasHealth && !hasStats && name.b > health.t + kEdgeSlackPx)
            return Say(why, n, "the health is not under the name", invalid, false);
        break;
    case PS::Place::Stats:
        break;
    }
    return true;
}

}  // namespace coop::dev::nameplate_drill::detail
