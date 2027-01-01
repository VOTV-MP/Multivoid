// coop/creatures/npc_mirror_setups.cpp -- see npc_mirror_setups.h. Each function shows on a copy what the refused
// BeginPlay of its class would have, or arms what the pose drive runs for it. The onMirror that runs the whole set-up
// stands with the rows: it looks its row up.

#include "npc_mirror_setups.h"  // src-local: what the rows name

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/mirror_managers.h"     // NpcMirrors
#include "coop/element/npc.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/antibreather.h"
#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/creature_body.h"
#include "ue_wrap/actors/creature_voice.h"
#include "ue_wrap/actors/fossilhound.h"
#include "ue_wrap/actors/funguy.h"
#include "ue_wrap/actors/gore_slither.h"
#include "ue_wrap/actors/krampus.h"
#include "ue_wrap/actors/wisp.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace coop::npc_mirror_brain {
namespace {

using coop::element::NpcMirrors;  // canonical accessor (coop/element/mirror_managers.h)

// [dev], for the drill alone: the per-viewer kicks left out for a twin whose own BeginPlay ran.
uint32_t g_adoptedKickSkips = 0;

// The gamemode's list of every prop, which a prop's BeginPlay joins; -1 when it does not read.
int32_t AllPropsCount() {
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    return gamemode ? ue_wrap::field_io::ArrayPropertyNum(gamemode, L"allProps") : -1;
}

}  // namespace

bool SetUpFossilhound(void* actor, bool adopted) {
    // An adopted twin's own BeginPlay ran as the client's creature and already started the per-viewer loop.
    const bool ok = ue_wrap::fossilhound::ApplyBeginPlayPresentation(actor, adopted);
    if (adopted) ++g_adoptedKickSkips;
    return ok;
}

// A guest the Krampus meets is stabbed (the host's hit, delivered), so its arrival is said here too. He is not saved,
// so a joiner's copy is a spawned one and is warned as well, while he is there.
// Its mesh shows to its owner alone, whom the refused BeginPlay names: this machine's player, or nobody here sees it.
bool SetUpKrampus(void* actor, bool adopted) {
    static const bool ownerOff = coop::config::ResolveFlag(coop::config_registry::rows::krampus_owner_off);
    const bool shown = ownerOff || ue_wrap::krampus::ShowTo(actor, coop::players::Registry::Get().Local());
    return (adopted || ue_wrap::krampus::ShowArrivalHint(actor)) && shown;
}

// Every copy's: a twin's own count would bear a spawner as surely.
bool SetUpFunguy(void* actor, bool) { return ue_wrap::funguy::HoldStepCount(actor); }

// An adopted twin of either ran its own BeginPlay, which did both.
bool SetUpGoreSlither(void* actor, bool adopted) { return adopted || ue_wrap::gore_slither::SeedSquirmPhase(actor); }

bool SetUpAntibreather(void* actor, bool adopted) {
    return adopted || ue_wrap::antibreather::ApplyBeginPlayPresentation(actor);
}

// The Erie's BeginPlay turns its mesh with the actor and its graph hides the food once: a copy starts as that.
bool SetUpErie(void* actor, bool) {
    const bool turned = ue_wrap::creature_body::TurnMeshWithActor(actor);
    void* const food = ue_wrap::creature_body::ComponentOf(actor, L"cheesecube");
    return food && ue_wrap::engine::SetComponentVisible(food, false, false) && turned;
}

// The murder kerfur is a prop. A spawned copy's own BeginPlay is refused whole, so its parent's, the prop's, is run for
// it. A twin the client's save loaded ran its own: its theme, voice and roll are stopped, and `spikeMoved` is written
// true.
bool SetUpMurderfur(void* actor, bool adopted) {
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

// wisp_b's BeginPlay, refused on a mirror, leaves the body dark until it lands. An adopted twin ran its own, and
// its landing may already have lit it.
bool SetUpWispB(void* actor, bool adopted) { return adopted || ue_wrap::wisp::DarkenUnlandedWisp(actor); }

// BeginPlay, refused on a mirror, starts the montage on its hands. An adopted twin ran its own.
bool SetUpArirFollower(void* actor, bool adopted) { return adopted || ue_wrap::arir_follower::PlayHandsIdle(actor); }

// The pig beater's class gives it 1800 s of life, and a copy's own clock would end it alone, so the clock is taken off,
// an adopted twin's too; the host sends its end.
bool SetUpPigBeater(void* actor, bool adopted) {
    const bool played = SetUpArirFollower(actor, adopted);
    return ue_wrap::engine::SetActorLifeSpan(actor, 0.f) && played;
}

// The gun stealer's class gives it 600 s of life; a copy's clock is taken off, an adopted twin's too, and the host
// sends its end.
bool SetUpGunStealer(void* actor, bool) { return ue_wrap::engine::SetActorLifeSpan(actor, 0.f); }

// The wisps' landing replay: their landing gate reads a floor the parked movement never updates, so the pose drive
// replays that edge (the landing drive on the grounded edge) once the mirror is marked. A local shy despawn makes
// the host's later EntityDestroy a no-op.
void ArmWispLanding(coop::element::ElementId eid) {
    if (coop::element::Npc* el = NpcMirrors().Get(eid)) {
        el->MarkWispMirror();
    } else {
        // Unreachable after a successful install; a silent miss would be a mirror that never
        // fades in.
        UE_LOGW("npc-sync[client OnSpawn]: wisp mirror eid=%u not retrievable post-install -- "
                "landing drive NOT armed (mirror would stay faded-out)", eid);
    }
}

// A killer wisp's beams: its parked tick is what puts their ends at its limbs, so the pose drive does.
void ArmBeams(coop::element::ElementId eid) {
    if (coop::element::Npc* el = NpcMirrors().Get(eid)) el->MarkBeamMirror();
}

// The deer's floor: its ReceiveTick turns the mesh's SpringArm by the floor under it (CharacterMovement's
// CurrentFloor), which a parked movement tick never refreshes, so the pose drive asks the engine for it as the mirror
// moves.
void ArmDeerFloor(coop::element::ElementId eid) {
    if (coop::element::Npc* el = NpcMirrors().Get(eid)) {
        el->MarkFloorMirror();
    } else {
        // Unreachable after a successful install; a silent miss would be a mirror whose body keeps the lean of the
        // floor it spawned on.
        UE_LOGW("npc-sync[client OnSpawn]: deer mirror eid=%u not retrievable post-install -- floor refresh NOT armed",
                eid);
    }
}

// Each machine's own sounds, on its own waits, as the game rolls them. An adopted twin's are armed anew.
bool SetUpGray(void* actor, bool) { return ue_wrap::creature_voice::ArmGrayHum(actor); }
bool SetUpScoutBall(void* actor, bool) { return ue_wrap::creature_voice::ArmBallChatter(actor); }

uint32_t KickSkipCount() { return g_adoptedKickSkips; }

}  // namespace coop::npc_mirror_brain
