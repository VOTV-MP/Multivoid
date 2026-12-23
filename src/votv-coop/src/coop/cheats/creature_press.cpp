// coop/cheats/creature_press.cpp -- see coop/cheats/creature_press.h.

#include "coop/cheats/creature_press.h"

#include "coop/notice/hint_feed.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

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

}  // namespace

bool Pressed(void* source, const ue_wrap::ufunction_hook::CallerFrame& frame) {
    return IsSpawnVerb(frame.function) || IsSpawnTool(source);
}

void Refused(void* creatureClass, void* source, const ue_wrap::ufunction_hook::CallerFrame& frame) {
    if (!Pressed(source, frame)) return;
    const uint64_t now = ::GetTickCount64();
    if (g_saidAt != 0 && now - g_saidAt < kSayEveryMs) return;
    g_saidAt = now;
    coop::hint_feed::Say(std::string(l10n::T("Only the host's game can make creatures here.")),
                         coop::hint_feed::Kind::Refusal);
    UE_LOGI("creature-press: told the player that '%ls' is the host's to make",
            R::ToString(R::NameOf(creatureClass)).c_str());
}

}  // namespace coop::cheats::creature_press
