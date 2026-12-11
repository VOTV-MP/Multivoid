// ue_wrap/world/save_refusal.cpp -- see ue_wrap/world/save_refusal.h.

#include "ue_wrap/world/save_refusal.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/save_capture.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace ue_wrap::save_refusal {
namespace {

namespace R = ue_wrap::reflection;

// The byte and bit of disableSave on the gamemode class, resolved once; a class without the member says so once and stays out.
int32_t g_off = -1;
uint8_t g_mask = 0;
bool g_missing = false;

bool Resolve(void* gamemode) {
    if (g_missing) return false;
    if (g_off >= 0) return true;
    if (!R::FindBoolProperty(R::ClassOf(gamemode), L"disableSave", g_off, g_mask)) {
        g_off = -1;
        g_missing = true;
        UE_LOGE("save_refusal: mainGamemode_C.disableSave did not resolve -- the save cycle's switch is out of reach");
        return false;
    }
    return true;
}

}  // namespace

const char* Earlier(void* localPlayer) {
    UE_ASSERT_GAME_THREAD("save_refusal::Earlier");
    float dreaming = 0.f;
    if (!ue_wrap::vitals::Read(ue_wrap::vitals::Field::Dreaming, &dreaming)) return "dreaming could not be read";
    if (dreaming != 0.f) return "dreaming";
    const int mode = ue_wrap::game_mode::ReadLocal();
    if (mode < 0) return "the game mode could not be read";
    if (mode == ue_wrap::game_mode::kCustom) return "invalid mode";
    bool walking = false;
    if (!ue_wrap::puppet::ReadCharacterIsWalking(localPlayer, walking)) return "the player's movement mode could not be read";
    return walking ? nullptr : "mid air";
}

const char* Now(void* localPlayer) {
    UE_ASSERT_GAME_THREAD("save_refusal::Now");
    if (const char* why = Earlier(localPlayer)) return why;
    switch (ue_wrap::save_capture::GameEventState()) {
    case ue_wrap::save_capture::EventState::On:      return "an event is running";
    case ue_wrap::save_capture::EventState::Unknown: return "whether an event is running could not be read";
    default: break;
    }
    void* const gm = ue_wrap::world_singleton::Gamemode();
    if (!gm) return "there is no gamemode";
    bool off = false;
    if (!ReadDisableSave(gm, off)) return "disableSave could not be read";
    return off ? "disableSave is on" : nullptr;
}

bool ReadDisableSave(void* gamemode, bool& on) {
    UE_ASSERT_GAME_THREAD("save_refusal::ReadDisableSave");
    if (!gamemode || !Resolve(gamemode)) return false;
    on = (*(reinterpret_cast<const uint8_t*>(gamemode) + g_off) & g_mask) != 0;
    return true;
}

bool SetDisableSave(void* gamemode, bool on) {
    UE_ASSERT_GAME_THREAD("save_refusal::SetDisableSave");
    if (!gamemode || !Resolve(gamemode)) return false;
    uint8_t* const b = reinterpret_cast<uint8_t*>(gamemode) + g_off;
    if (on) *b |= g_mask; else *b &= static_cast<uint8_t>(~g_mask);
    return true;
}

}  // namespace ue_wrap::save_refusal
