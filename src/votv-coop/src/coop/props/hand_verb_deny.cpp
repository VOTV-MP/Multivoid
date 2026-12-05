// coop/props/hand_verb_deny.cpp -- see coop/props/hand_verb_deny.h. The cue's shape is chip_scrap_sync's.

#include "coop/props/hand_verb_deny.h"

#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_audio.h"

namespace coop::hand_verb_deny {
namespace {

constexpr const wchar_t* kDenyCue = L"SoundWave /Game/audio/interface/use_deny.use_deny";
constexpr uint64_t kRetryMs = 10000;

ue_wrap::CachedObjRef g_cue;
uint64_t g_tryMs = 0;
bool g_missSaid = false;

void* Cue() {
    if (void* const held = g_cue.Get()) return held;
    const uint64_t now = coop::net::NowMs();
    if (now < g_tryMs) return nullptr;
    g_tryMs = now + kRetryMs;
    void* const cue = ue_wrap::engine::FindSound(kDenyCue);
    if (cue) {
        g_cue.Set(cue);
        return cue;
    }
    if (!g_missSaid) {
        g_missSaid = true;
        UE_LOGW("hand_verb_deny: the refusal cue '%ls' is not loaded -- refusals are silent until it is (said once)", kDenyCue);
    }
    return nullptr;
}

}  // namespace

void Deny(coop::net::Session& s, uint8_t slot) {
    namespace RF = coop::requester_feedback;
    void* const ctx = coop::players::Registry::Get().Local();
    if (!ctx || RF::Refused() || !RF::Ready() || !s.IsSlotWorldReady(slot)) return;
    void* const cue = Cue();
    if (!cue) return;
    RF::Scope feedback(slot, 0);
    ue_wrap::engine::PlaySound2D(ctx, cue, 1.f, 1.f, 0.f, true);
}

}  // namespace coop::hand_verb_deny
