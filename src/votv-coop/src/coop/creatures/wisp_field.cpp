// coop/creatures/wisp_field.cpp -- see coop/creatures/wisp_field.h.

#include "coop/creatures/wisp_field.h"

#include "coop/element/death_seam.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // Local, IsPuppetBody

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_component.h"      // SetCharacterGravityScale
#include "ue_wrap/engine/engine_physics.h"        // SetComponentEnableGravity
#include "ue_wrap/engine/engine_playerragdoll.h"  // GetLocalRagdollBodyMesh
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace coop::wisp_field {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace PL = coop::players;

UE_FACT_FN(kRowFieldBegin, "wisp_field", L"wisp_blu_C",
           L"BndEvt__wisp_blu_agravSphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFieldEnd, "wisp_field", L"wisp_blu_C",
           L"BndEvt__wisp_blu_agravSphere_K2Node_ComponentBoundEvent_4_ComponentEndOverlapSignature__DelegateSignature",
           Declared);
constexpr int kBeginTag = 0x57464247;  // 'WFBG'
constexpr int kEndTag   = 0x57464544;  // 'WFED'

std::atomic<coop::net::Session*> g_session{nullptr};

// CLIENT: a part of this machine's own body that a copy's field took out of gravity, held so the copy's end gives
// it back where no end of overlap did. A free slot has no copy.
struct Held {
    ue_wrap::CachedObjRef copy;  // the wisp
    ue_wrap::CachedObjRef body;  // the own player, or his ragdoll
    ue_wrap::CachedObjRef part;  // the component that left gravity
};
constexpr size_t kMaxHeld = 8;
Held g_held[kMaxHeld];

// The two stubs' own parameter offsets.
struct Params {
    R::ParamOffset actor{L"OtherActor"};
    R::ParamOffset part{L"OtherComp"};
};
Params g_beginParams;
Params g_endParams;

void* ReadObject(const sg::Call& call, R::ParamOffset& param) {
    const int32_t off = param.Of(call.function);
    void* out = nullptr;
    if (off >= 0 && call.locals) std::memcpy(&out, call.locals + off, sizeof(out));
    return out;
}

bool IsOwnBody(void* actor, void* part) {
    void* const own = PL::Registry::Get().Local();
    if (!own || !actor) return false;
    return actor == own || (part && part == ue_wrap::engine::GetLocalRagdollBodyMesh(own));
}

void Hold(void* copy, void* body, void* part) {
    Held* slot = nullptr;
    for (Held& h : g_held) {
        if (h.copy.Raw() == copy && h.part.Raw() == part) return;
        if (!slot && !h.copy.Alive()) slot = &h;
    }
    if (!slot) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGW("wisp_field: more parts inside fields than the record holds -- a copy that ends around one of them "
                    "gives its gravity back only by its own end of overlap");
        }
        return;
    }
    slot->copy.Set(copy);
    slot->body.Set(body);
    slot->part.Set(part);
}

void Let(void* copy, void* part) {
    for (Held& h : g_held)
        if (h.copy.Raw() == copy && h.part.Raw() == part) h = Held{};
}

// The end stub's own two writes: the part falls again, and a character has its gravity scale back.
void GiveBack(Held& h) {
    if (h.part.Alive()) ue_wrap::engine::SetComponentEnableGravity(h.part.Raw(), true);
    if (h.body.Alive()) ue_wrap::engine::SetCharacterGravityScale(h.body.Raw(), 1.f);  // a ragdoll is no character
    h = Held{};
}

sg::Verdict OnFieldPre(const sg::Call& call) {
    const bool begin = call.tag == kBeginTag;
    Params& params = begin ? g_beginParams : g_endParams;
    void* const actor = ReadObject(call, params.actor);
    void* const part = ReadObject(call, params.part);
    auto* const s = g_session.load(std::memory_order_acquire);
    if (s && s->running() && s->role() == coop::net::Role::Client) {
        if (!IsOwnBody(actor, part)) return sg::Verdict::Cancel;
        if (begin)
            Hold(call.object, actor, part);
        else
            Let(call.object, part);
        return sg::Verdict::Run;
    }
    return actor && PL::Registry::Get().IsPuppetBody(actor) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// A copy's end, after the engine's own: an end of overlap the engine sent has already cleared its records.
void OnNpcEnd(const EL::death_seam::Death& death) {
    UE_ASSERT_GAME_THREAD("wisp_field::OnNpcEnd");
    for (Held& h : g_held) {
        if (!h.copy.Raw() || h.copy.Raw() != death.actor) continue;
        GiveBack(h);
        UE_LOGI("wisp_field: the blue wisp's copy ended around this player with no end of overlap -- its gravity given "
                "back");
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    // A refusal is final for this game build: one attempt, the outcome said once. npc_mirror_brain installs the seam.
    EL::death_seam::Subscribe(EL::ElementType::Npc, &OnNpcEnd);
    const bool begin = sg::WatchName(kRowFieldBegin, kBeginTag, &OnFieldPre, nullptr);
    const bool end = sg::WatchName(kRowFieldEnd, kEndTag, &OnFieldPre, nullptr);
    if (!begin || !end)
        UE_LOGE("wisp_field: a watch on the blue wisp's field was refused (begin=%d end=%d) -- its field takes every "
                "body on every machine", begin ? 1 : 0, end ? 1 : 0);
}

void OnDisconnect() {
    for (Held& h : g_held)
        if (h.copy.Raw()) GiveBack(h);
}

}  // namespace coop::wisp_field
