// coop/cheats/creature_press.cpp -- see coop/cheats/creature_press.h.

#include "coop/cheats/creature_press.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/menu_click.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/level_visit.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/spawn_menu.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::cheats::creature_press {
namespace {

namespace R = ue_wrap::reflection;

constexpr uint64_t kSayEveryMs = 5000;

uint64_t g_saidAt = 0;  // when the hint was last said

// The spawn tool (the class of the object whose code bears the creature, or a child of it).
bool IsSpawnTool(void* source) {
    if (!source) return false;
    int hops = 0;
    for (void* cls = R::ClassOf(source); cls && hops < 16; cls = R::SuperStructOf(cls), ++hops)
        if (R::NameEquals(R::NameOf(cls), L"tool_spawn_C")) return true;
    return false;
}

// The spawn menu's press runs in the gamemode's spawn verb.
bool IsSpawnVerb(void* function) {
    if (!function || !R::NameEquals(R::NameOf(function), L"spawnPropThroughGamemode")) return false;
    void* cls = R::OuterOf(function);
    return cls && R::NameEquals(R::NameOf(cls), L"mainGamemode_C");
}

// The row the spawn tool spawns: the pick of this world's spawn menu.
bool ToolRow(R::FName& row) {
    return ue_wrap::spawn_menu::ReadToolRow(ue_wrap::spawn_menu::Widget(), row) && row.ComparisonIndex != 0;
}

// The red arm (dev row cheat_creature_ask_off=gun): the spawn tool's refused press is not asked of the host.
bool GunAskOff() {
    static const bool off = coop::config::ResolveEnum(coop::config_registry::rows::cheat_creature_ask_off) == "gun";
    return off;
}

// A refusal line, at most once in 5 s.
void Tell(const std::string& line) {
    const uint64_t now = ::GetTickCount64();
    if (g_saidAt != 0 && now - g_saidAt < kSayEveryMs) return;
    g_saidAt = now;
    coop::hint_feed::Say(line, coop::hint_feed::Kind::Refusal);
}

}  // namespace

bool Pressed(void* source, const ue_wrap::ufunction_hook::CallerFrame& frame) {
    return IsSpawnVerb(frame.function) || IsSpawnTool(source);
}

void OnRefusedBirth(void* creatureClass, void* source, const ue_wrap::ufunction_hook::CallerFrame& frame,
                    const ue_wrap::FTransform* at) {
    if (!Pressed(source, frame)) return;
    // In another map nothing is asked, and a menu's creature is born by the shared world's gamemode, so it is refused.
    if (coop::level_visit::Visiting()) {
        Status s;
        s.valid = true;
        s.reason = coop::net::CheatReason::NotReady;
        Tell(StatusLine(s));
        return;
    }
    R::FName row{};
    if (at && IsSpawnTool(source) && !GunAskOff() &&
        coop::session::local_grants::Has(coop::permissions::grants::Projected::Cheats) && ToolRow(row)) {
        if (!CanAsk()) {
            Tell(StatusLine(HeldBack()));
            UE_LOGI("creature-press: this player's spawn tool is held back here (not ready, or too many at once)");
            return;
        }
        const std::string name = coop::cheats::menu_click::RowName(row);
        UE_LOGI("creature-press: this player's spawn tool is asked of the host for '%s' at (%.0f, %.0f, %.0f)",
                name.c_str(), at->TX, at->TY, at->TZ);
        SpawnItemAt(name, ue_wrap::FVector{at->TX, at->TY, at->TZ},
                    ue_wrap::engine::QuatToRotator(at->RotX, at->RotY, at->RotZ, at->RotW).Yaw);
        return;
    }
    Tell(std::string(l10n::T("Only the host's game can make creatures here.")));
    UE_LOGI("creature-press: told the player that '%ls' is the host's to make",
            R::ToString(R::NameOf(creatureClass)).c_str());
}

}  // namespace coop::cheats::creature_press
