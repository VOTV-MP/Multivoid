// coop/world/greenfire_sync.cpp -- see coop/world/greenfire_sync.h.
//
// 0.9.0n. greenfire_C::extinguishFire enters its graph at 5152: with `exts` above zero it takes one off, and at zero turns
// the collision off and runs the ending (two rounds of ten explosion_C, prop_greenfireStone_C, the spawner's end and its own),
// else it scales the flame by what is left.

#include "coop/world/greenfire_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstring>

namespace coop::greenfire_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowExtinguish, "greenfire_sync", L"greenfire_C", L"extinguishFire", Declared);
constexpr int kTag = 0x47524631;      // "GRF1"
constexpr int32_t kTouches = 240;     // a whole fire
constexpr int32_t kSayEvery = 8;

std::atomic<N::Session*> g_session{nullptr};
bool g_watched = false;
bool g_applying = false;   // CLIENT: the host's touch is being run on the copy
uint32_t g_cues = 0;

N::Session* Live(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

int32_t* TouchesOf(void* fire) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(fire), L"exts");
    return off < 0 ? nullptr : reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(fire) + off);
}

sg::Verdict OnPre(const sg::Call& c) {
    return c.tag == kTag && !g_applying && Live(N::Role::Client) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void OnPost(const sg::Call& c) {
    N::Session* const s = Live(N::Role::Host);
    if (c.tag != kTag || !s || !s->connected() || !c.object) return;
    const int32_t* const at = TouchesOf(c.object);
    if (!at || (*at > 0 && *at % kSayEvery != 0)) return;
    N::EventCuePayload p{};
    p.cueId = kCueGreenfire;
    p.x = static_cast<float>(*at > 0 ? *at : 0);
    if (s->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p)) && (g_cues++ == 0 || *at <= 0))
        UE_LOGI("greenfire: HOST %d touches left, sent", *at);
}

struct Found { void* actor = nullptr; };

void* LiveOne(const wchar_t* cls) {
    void* const c = OI::ClassByName(cls);
    Found f;
    if (c)
        OI::ForEachInstance(c, [](void* ctx, void* o, int32_t) {
            if (R::IsLive(o) && !R::IsDefaultObject(o)) static_cast<Found*>(ctx)->actor = o;
        }, &f);
    return f.actor;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    Tick();
}

void Tick() {
    if (g_watched) return;
    g_watched = sg::WatchName(kRowExtinguish, kTag, &OnPre, &OnPost);
    if (g_watched) UE_LOGI("greenfire: the green fire's extinguishing is watched (the host's count is everyone's)");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueGreenfire) return false;
    if (!Live(N::Role::Client) || !std::isfinite(p.x) || p.x < 0.f || p.x > static_cast<float>(kTouches)) return true;
    const int32_t left = static_cast<int32_t>(p.x);
    void* const fire = LiveOne(L"greenfire_C");
    int32_t* const at = fire ? TouchesOf(fire) : nullptr;
    if (at) {
        *at = left + 1;   // the touch run below takes it
        g_applying = true;
        const bool ran = ue_wrap::prop::CallExtinguishFire(fire);
        g_applying = false;
        if (g_cues++ == 0 || left == 0) UE_LOGI("greenfire: CLIENT %d touches left (ran %d)", left, ran ? 1 : 0);
    } else if (left == 0) {
        void* const spawner = LiveOne(L"greenFireSpawner_C");
        if (spawner) ue_wrap::engine::DestroyActor(spawner);
        UE_LOGI("greenfire: CLIENT the host's fire is out; none burned here (spawner %d)", spawner ? 1 : 0);
    }
    return true;
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    g_applying = false;
    g_cues = 0;
}

}  // namespace coop::greenfire_sync
