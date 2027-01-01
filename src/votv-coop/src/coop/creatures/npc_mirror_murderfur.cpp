// coop/creatures/npc_mirror_murderfur.cpp -- see npc_mirror_murderfur.h.

#include "npc_mirror_murderfur.h"

#include "ue_wrap/actors/creature_body.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace coop::npc_mirror_murderfur {
namespace {

// The gamemode's list of every prop, which a prop's BeginPlay joins; -1 when it does not read.
int32_t AllPropsCount() {
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    return gamemode ? ue_wrap::field_io::ArrayPropertyNum(gamemode, L"allProps") : -1;
}

}  // namespace

// The murder kerfur is a prop. A spawned copy's own BeginPlay is refused whole, so its parent's, the prop's, is run for
// it. A twin the client's save loaded ran its own: its theme, voice and roll are stopped, and `spikeMoved` is written
// true.
bool SetUp(void* actor, bool adopted) {
    if (!adopted) {
        const int32_t before = AllPropsCount();
        const bool ran = ue_wrap::creature_body::RunParentBeginPlay(actor);
        UE_LOGI("npc_mirror_brain: murder kerfur copy, prop BeginPlay ran=%d, allProps %d -> %d", ran ? 1 : 0, before,
                AllPropsCount());
        return ran;
    }
    bool ran = true;
    for (const wchar_t* sound : {L"murderfurThemePlaceholder", L"murderfurVoice_cue", L"roll"}) {
        void* const audio = ue_wrap::creature_body::ComponentOf(actor, sound);
        ran = audio && ue_wrap::component_calls::SetActive(audio, false, false) && ran;
    }
    return ue_wrap::field_io::WriteBoolProperty(actor, L"spikeMoved", true) && ran;
}

}  // namespace coop::npc_mirror_murderfur
