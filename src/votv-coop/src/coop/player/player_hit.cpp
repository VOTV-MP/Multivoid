// coop/player/player_hit.cpp -- see coop/player/player_hit.h.

#include "coop/player/player_hit.h"

#include "coop/creatures/family_prop.h"  // CopyOf: the hit's source on this machine
#include "coop/element/element.h"
#include "coop/element/player.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/obj_keyed_cache.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_player_verbs.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>

namespace coop::player_hit {
namespace {

namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace EN = ue_wrap::engine;
namespace EL = coop::element;

std::atomic<coop::net::Session*> g_session{nullptr};

// punch's `bn1` across the wire: the six names the game's own call sites pass, in the wire's order.
constexpr const wchar_t* kBones[coop::net::kPlayerHitBoneCount] = {L"None", L"chest", L"head", L"pelvis", L"torso",
                                                                   L"lowlegs"};

constexpr float kMaxComponent = 1e7f;  // a world coordinate or an impulse; far past any legitimate one

int  g_applyDepth = 0;  // game thread
uint32_t g_applied = 0;
uint32_t g_appliedWalker = 0;
uint32_t g_droppedNoBody = 0;
uint32_t g_droppedSource = 0;
uint32_t g_failedApplies = 0;
uint32_t g_refusedSends = 0;
bool g_boneSaid = false;
bool g_noneSaid = false;                          // the first hit with no source creature has been said
ue_wrap::ObjKeyedCache<bool, 24> g_appliedSaid;   // the source classes whose first applied hit has been said

// Why Deliver sent nothing: counted every time (RefusedSendCount), said on the first of each reason.
enum class RefusedWhy : uint8_t { SessionUnset, BadSlot, NoPlayerElement, SessionRefused, Count };
bool g_refusedSaid[static_cast<size_t>(RefusedWhy::Count)] = {};

// Always false, so a refusing branch of Deliver reads `return Refused(...)`.
bool Refused(RefusedWhy why, uint8_t slot) {
    ++g_refusedSends;
    bool& said = g_refusedSaid[static_cast<size_t>(why)];
    if (said) return false;
    said = true;
    switch (why) {
    case RefusedWhy::SessionUnset:
        UE_LOGW("player_hit: Deliver but the session is unset -- the hit is lost (counted from here)");
        break;
    case RefusedWhy::BadSlot:
        UE_LOGW("player_hit: Deliver invalid slot=%u -- the hit is lost (counted from here)",
                static_cast<unsigned>(slot));
        break;
    case RefusedWhy::NoPlayerElement:
        UE_LOGW("player_hit: Deliver slot=%u has no Player Element yet (peer not fully identified) -- the hit is "
                "lost (counted from here)", static_cast<unsigned>(slot));
        break;
    default:
        // The session refused the send: the slot is not world-ready, or its backlog dropped it.
        UE_LOGW("player_hit: the session refused a PlayerHit send to slot=%u -- the hit is lost (counted from here)",
                static_cast<unsigned>(slot));
        break;
    }
    return false;
}

bool FiniteWithin(const float (&v)[3]) {
    for (const float c : v)
        if (!std::isfinite(c) || std::fabs(c) > kMaxComponent) return false;
    return true;
}

// The format check of OnReceived: the host authors the hit, so nothing here weighs its size.
bool WellFormed(const coop::net::PlayerHitPayload& p) {
    return (p.verb == coop::net::kPlayerHitVerbAddDamage || p.verb == coop::net::kPlayerHitVerbPunch ||
            p.verb == coop::net::kPlayerHitVerbForceDrop || p.verb == coop::net::kPlayerHitVerbPlain ||
            p.verb == coop::net::kPlayerHitVerbKnockDown || p.verb == coop::net::kPlayerHitVerbPlainBlood) &&
           p.bone < coop::net::kPlayerHitBoneCount && p.cue < coop::net::kPlayerHitCueCount && std::isfinite(p.damage) &&
           p.damage >= 0.f &&
           FiniteWithin(p.v0) && FiniteWithin(p.v1) && FiniteWithin(p.v2);
}

ue_wrap::FVector Vec(const float (&v)[3]) { return ue_wrap::FVector{v[0], v[1], v[2]}; }

// A hit's 2D sound, as its maker's own call plays it, as a UI sound: the asset, at what volume and pitch, and what has
// become of it here. Each asset's class is loaded wherever its maker stands, as one must for its hit.
struct Cue {
    uint8_t        id;
    const wchar_t* asset;
    const wchar_t* cls;     // the asset's class
    float          volume;
    float          pitch;
    ue_wrap::CachedObjRef sound{};   // found at its first use, held while it lives
    bool           lostSaid = false;
    uint32_t       played = 0;
};
Cue g_cues[] = {
    {coop::net::kPlayerHitCueWalker, L"break_flesh_3", L"SoundWave", 1.f, 1.f},
    {coop::net::kPlayerHitCueStab, L"stab_cue", L"SoundCue", 1.f, 1.f},
    {coop::net::kPlayerHitCueSlap, L"impact_bodyH_slap_Cue", L"SoundCue", 1.f, 0.8f},
    {coop::net::kPlayerHitCueSlapPlain, L"impact_bodyH_slap_Cue", L"SoundCue", 1.f, 1.f},
};

Cue* CueById(uint8_t id) {
    for (Cue& c : g_cues)
        if (c.id == id) return &c;
    return nullptr;
}

void PlayCue(void* body, uint8_t id) {
    Cue* const cue = CueById(id);
    if (!cue) return;
    // The asset is read at its use, here, and held while it lives; one that is missing is asked for again at the next hit.
    if (!cue->sound.Alive()) cue->sound.Set(R::FindObject(cue->asset, cue->cls));
    void* const sound = cue->sound.Get();
    if (!sound) {
        if (!cue->lostSaid) {
            cue->lostSaid = true;
            UE_LOGW("player_hit: the hit sound %ls is not loaded here -- not played", cue->asset);
        }
        return;
    }
    EN::PlaySound2D(body, sound, cue->volume, cue->pitch, 0.f, true);
    ++cue->played;
}

struct ApplyScope {
    ApplyScope() { ++g_applyDepth; }
    ~ApplyScope() { --g_applyDepth; }
};

// A creature asks for what this machine's own player holds: the game's own forceDrop, which drops nothing from an empty
// hand. A player lying down is not robbed, as the creature's own code passes them by. The drop reaches the host by the
// same lane as every guest's drop.
void LetGo(void* body) {
    bool lying = false, dead = false;
    if (EN::ReadMainPlayerRagdollState(body, lying, dead) && (lying || dead)) {
        UE_LOGI("[HIT] asked to let go of what this player holds -- they lie down, nothing is dropped");
        return;
    }
    bool ran = false;
    {
        const ApplyScope scope;
        ran = EN::InvokeMainPlayerForceDrop(body);
    }
    UE_LOGI("[HIT] asked to let go of what this player holds (forceDrop ran=%d)", ran ? 1 : 0);
}

// The verb on this machine's own player. Game thread.
void Apply(const coop::net::PlayerHitPayload& p) {
    auto& reg = coop::players::Registry::Get();
    const EL::ElementId localEid = reg.LocalPlayerElementId();
    // PlayerHit is sent point-to-point to our slot, so it is ours; the check guards a fan-out or relay bug. A
    // definite mismatch against a valid local id drops; an id not allocated yet (the boot window) does not.
    if (localEid != EL::kInvalidId && p.targetElementId != localEid) {
        UE_LOGW("player_hit: hit targetEid=%u != our localEid=%u -- dropping (not addressed to us)", p.targetElementId,
                localEid);
        return;
    }
    void* const body = reg.Local();
    if (!body || !R::IsLive(body)) {
        if (++g_droppedNoBody == 1) UE_LOGW("player_hit: a hit but no live local player to apply it to -- dropped");
        return;
    }
    if (p.verb == coop::net::kPlayerHitVerbForceDrop) {
        LetGo(body);
        return;
    }
    if (p.verb == coop::net::kPlayerHitVerbKnockDown) {
        const ApplyScope scope;
        const bool fell = EN::SetMainPlayerRagdollMode(body, /*ragdoll=*/true, /*passOut=*/false, /*death=*/false);
        if (fell) ++g_applied; else ++g_failedApplies;
        UE_LOGI("[HIT] applied verb=knock-down ok=%d", fell ? 1 : 0);
        return;
    }
    // addDamage's `actor` and the damage verb's `source` are the creature's copy on this machine, so the Blueprint's
    // null-vs-valid branch is kept. A source whose copy is not resolved (the joiner's adoption window, a hidden mirror,
    // a creature gone before the hit arrived) drops the hit rather than run the other branch.
    void* source = nullptr;
    if (p.sourceEid != 0) {
        source = coop::family_prop::CopyOf(p.sourceEid);
        if (!source) {
            if (++g_droppedSource == 1)
                UE_LOGW("player_hit: a hit from creature eid=%u whose mirror is not resolved -- dropped", p.sourceEid);
            return;
        }
    }
    bool ok = false;
    {
        const ApplyScope scope;
        if (p.verb == coop::net::kPlayerHitVerbAddDamage)
            ok = EN::InvokeAddDamage(body, source, p.damage, Vec(p.v0));
        else if (p.verb == coop::net::kPlayerHitVerbPlain || p.verb == coop::net::kPlayerHitVerbPlainBlood)
            ok = EN::InvokeAddPlayerDamage(body, p.damage, /*blood=*/p.verb == coop::net::kPlayerHitVerbPlainBlood, Vec(p.v0),
                                           source);
        else
            ok = EN::InvokePunch(body, Vec(p.v0), Vec(p.v1), kBones[p.bone], p.damage, Vec(p.v2));
    }
    if (ok) {
        ++g_applied;
        if (p.cue == coop::net::kPlayerHitCueWalker) ++g_appliedWalker;
    } else if (++g_failedApplies == 1) {
        UE_LOGW("player_hit: the verb did not run on the local player");
    }
    PlayCue(body, p.cue);
    // The first hit of a source class says what it was; the rest are counted (g_applied).
    void* const sourceClass = source ? R::ClassOf(source) : nullptr;
    const bool first = source ? !g_appliedSaid.Find(sourceClass) : !g_noneSaid;
    if (!first) return;
    if (source) g_appliedSaid.Insert(sourceClass, true); else g_noneSaid = true;
    UE_LOGI("[HIT] applied verb=%s damage=%.2f source=%ls ok=%d (first of its source class; the rest are counted)",
            p.verb == coop::net::kPlayerHitVerbAddDamage ? "addDamage"
            : p.verb == coop::net::kPlayerHitVerbPlain   ? "damage"
            : p.verb == coop::net::kPlayerHitVerbPlainBlood ? "damage, blood"
                                                         : "punch",
            p.damage,
            source ? R::ClassNameOf(source).c_str() : L"none", ok ? 1 : 0);
}

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

bool Deliver(uint8_t slot, const coop::net::PlayerHitPayload& payload) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return Refused(RefusedWhy::SessionUnset, slot);
    if (slot == 0 || slot >= coop::players::kMaxPeers) return Refused(RefusedWhy::BadSlot, slot);
    coop::element::Player* victim = coop::players::Registry::Get().GetPlayerElement(slot);
    if (!victim) return Refused(RefusedWhy::NoPlayerElement, slot);
    coop::net::PlayerHitPayload p = payload;
    p.targetElementId = victim->GetId();
    p.pad = 0;
    if (s->SendReliableToSlot(slot, coop::net::ReliableKind::PlayerHit, &p, sizeof(p), /*senderSlot=*/0)) return true;
    return Refused(RefusedWhy::SessionRefused, slot);
}

bool DeliverForceDrop(uint8_t slot) {
    coop::net::PlayerHitPayload p{};
    p.verb = coop::net::kPlayerHitVerbForceDrop;
    return Deliver(slot, p);
}

void OnReceived(const uint8_t* data, size_t len) {
    if (len < sizeof(coop::net::PlayerHitPayload)) {
        UE_LOGW("player_hit: PlayerHit payload too short (%zu < %zu)", len, sizeof(coop::net::PlayerHitPayload));
        return;
    }
    coop::net::PlayerHitPayload p{};
    std::memcpy(&p, data, sizeof(p));
    if (!WellFormed(p)) {
        UE_LOGW("player_hit: dropping a malformed hit (verb=%u bone=%u damage=%.3f)", static_cast<unsigned>(p.verb),
                static_cast<unsigned>(p.bone), p.damage);
        return;
    }
    GT::Post([p] { Apply(p); });
}

uint8_t BoneIndex(const std::wstring& name) {
    for (uint8_t i = 0; i < coop::net::kPlayerHitBoneCount; ++i)
        if (_wcsicmp(name.c_str(), kBones[i]) == 0) return i;
    if (!g_boneSaid) {
        g_boneSaid = true;
        UE_LOGW("player_hit: punch bone '%ls' is not in the wire's table -- sent as None", name.c_str());
    }
    return 0;
}

bool InApply() { return g_applyDepth > 0; }

uint32_t AppliedCount() { return g_applied; }

uint32_t AppliedWalkerCount() { return g_appliedWalker; }

uint32_t CuePlayedCount(uint8_t cue) {
    const Cue* const c = CueById(cue);
    return c ? c->played : 0;
}

uint32_t RefusedSendCount() { return g_refusedSends; }


}  // namespace coop::player_hit
