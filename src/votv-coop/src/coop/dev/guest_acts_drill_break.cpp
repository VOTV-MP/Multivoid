// coop/dev/guest_acts_drill_break.cpp -- the guest's acts drill's break step (see coop/dev/guest_acts_drill.h): a radiation barrel
// the guest breaks makes the host's shards, and its lethal hit on a container written unbreakable asks nothing. The guest's hit is
// the game's own lethal call on the physicsImpact component of a prop it holds, as the break blast drill's is.

#include "guest_acts_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/director/aimed_grab.h"
#include "coop/net/session.h"
#include "coop/props/container_break.h"
#include "coop/props/prop_damage_gate.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstring>

namespace coop::dev::guest_acts_drill::detail::breaks {
namespace {

namespace CB = coop::props::container_break;
namespace DG = coop::props::prop_damage_gate;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;

constexpr const wchar_t* kBarrel = L"/Game/objects/prop_radBarrel.prop_radBarrel_C";
constexpr const wchar_t* kContainer = L"/Game/objects/prop_container.prop_container_C";
constexpr const wchar_t* kShard = L"prop_radCrystal_shard_C";
constexpr float kAheadCm = 250.f;
constexpr float kLethal = 100000.f;

void* ImpactOf(void* prop) {
    const int32_t off = prop ? R::FindPropertyOffset(R::ClassOf(prop), L"physicsImpact") : -1;
    void* comp = nullptr;
    if (off >= 0) std::memcpy(&comp, static_cast<const uint8_t*>(prop) + off, sizeof(comp));
    return comp && R::IsLive(comp) ? comp : nullptr;
}

// The component's `unbreakable` switch written true, on this peer's copy.
bool MakeUnbreakable(void* prop) {
    void* const comp = ImpactOf(prop);
    int32_t off = -1;
    uint8_t mask = 0;
    if (!comp || !R::FindBoolProperty(R::ClassOf(comp), L"unbreakable", off, mask)) return false;
    static_cast<uint8_t*>(comp)[off] |= mask;
    return true;
}

bool Lethal(void* prop) {
    void* const comp = ImpactOf(prop);
    void* const fn = comp ? R::FindDispatchFunction(R::ClassOf(comp), L"impactDamage", nullptr) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    f.Set<float>(L"damage", kLethal);
    f.Set<void*>(L"actor", Me());
    return ue_wrap::Call(comp, f);
}

// The guest's own physics grab on its copy where it lies: it authors the prop then.
bool Grab(void* prop) {
    void* const me = Me();
    void* const mesh = ue_wrap::prop::GetStaticMesh(prop);
    void* const handle = me ? E::ReadMainPlayerGrabHandle(me) : nullptr;
    void* const cls = R::FindClass(P::name::PhysicsHandleComponentClass);
    void* const fn = cls ? R::FindFunction(cls, P::name::GrabComponentAtLocationFn) : nullptr;
    ue_wrap::FVector at{};
    if (!mesh || !handle || !fn || !E::TryGetActorLocation(prop, at)) return false;
    ue_wrap::ParamFrame f(fn);
    f.Set<void*>(L"Component", mesh);
    f.Set<ue_wrap::FVector>(L"GrabLocation", at);
    return f.valid() && ue_wrap::Call(handle, f) && E::WriteMainPlayerGrabbingPair(me, prop, mesh) &&
           E::IsMainPlayerGrabbing(me, prop);
}

// ---- the host ----
enum class H : int { Lay, Bind, Held, Broken, Rest, Read, LayBox, BindBox, HeldBox, Kept };
ue_wrap::CachedObjRef g_prop;
uint32_t g_eid = 0, g_shards0 = 0, g_made = 0;

// The guest's row on the leg's prop: it holds it, so its hit is its own to author.
bool GuestAuthors(void* prop) {
    return coop::prop_drive_host::ClientSyncerOf(g_eid) == 1 || coop::remote_prop::IsDrivenBy(prop, 1);
}

// ---- the guest ----
enum class G : uint8_t { Idle, Grabbing, Shards, Judge };
G g_g = G::Idle;
uint64_t g_gMs = 0;
uint32_t g_gEid = 0, g_gShards0 = 0, g_gShards = 0, g_asked0 = 0, g_refused0 = 0;
unsigned long long g_whole0 = 0, g_judged = 0;
bool g_hit = false;

void Go(G g) {
    g_g = g;
    g_gMs = Now();
}

}  // namespace

bool Host(coop::net::Session& s, const Heard* heard) {
    void* const prop = g_prop.Alive() ? g_prop.Get() : nullptr;
    switch (static_cast<H>(Step())) {
    case H::Lay:
    case H::LayBox: {
        const bool box = static_cast<H>(Step()) == H::LayBox;
        if (!box) Phase("break");
        if (In() < kRestMs) return false;
        void* const laid = LayByGuest(box ? kContainer : kBarrel, kAheadCm, box ? 100.f : 0.f);
        if (!laid || (box && !MakeUnbreakable(laid))) { Miss(s, "the host could not lay its prop"); return false; }
        g_prop.Set(laid);
        Next(static_cast<int>(box ? H::BindBox : H::Bind));
        return false;
    }
    case H::Bind:
    case H::BindBox: {
        g_eid = EidOf(prop);
        if (g_eid == 0) return false;
        const bool box = static_cast<H>(Step()) == H::BindBox;
        Send(s, Word::Grab, g_eid);
        Next(static_cast<int>(box ? H::HeldBox : H::Held));
        return false;
    }
    case H::Held:
        if (!prop) { Miss(s, "the barrel was gone before the hit"); return false; }
        if (!GuestAuthors(prop)) return false;
        g_shards0 = CountOf(kShard);
        Send(s, Word::Hit, g_eid);
        Next(static_cast<int>(H::Broken));
        return false;
    case H::Broken:
        if (!prop) Next(static_cast<int>(H::Rest));
        return false;
    case H::Rest:
        if (In() < kRestMs) return false;
        g_made = CountOf(kShard) - g_shards0;
        UE_LOGI("%s break: the host's barrel broke, %u shard(s) in the host's world", kTag, g_made);
        if (g_made == 0) { Fail(s, "the barrel is gone and the host made no shards"); return false; }
        Send(s, Word::ReadShards, g_made);
        Next(static_cast<int>(H::Read));
        return false;
    case H::Read:
        if (heard && heard->word == Word::ShardsRead) Next(static_cast<int>(H::LayBox));
        return false;
    case H::HeldBox:
        if (!prop) { Miss(s, "the container was gone before the hit"); return false; }
        if (!GuestAuthors(prop)) return false;
        Send(s, Word::Whole, g_eid);
        Next(static_cast<int>(H::Kept));
        return false;
    case H::Kept:
        if (!heard || heard->word != Word::WholeKept) return false;
        if (!prop) { Fail(s, "the host's unbreakable container did not stand after the guest's hit"); return false; }
        return true;
    }
    return false;
}

void GuestWord(coop::net::Session& s, Word w, uint32_t value) {
    void* const copy = Copy(g_gEid);
    switch (w) {
    case Word::Grab:
        g_gEid = value;
        return Go(G::Grabbing);
    case Word::Hit:
        g_gShards0 = CountOf(kShard);
        g_refused0 = CB::RefusedAnswerCount();
        g_hit = true;
        if (!copy || !Lethal(copy)) GuestMiss(s, Why::NoHit);
        return;
    case Word::ReadShards:
        g_gShards = value;
        return Go(G::Shards);
    case Word::Whole:
        if (!copy || !MakeUnbreakable(copy)) return GuestMiss(s, Why::NoCopy);
        g_asked0 = CB::AskedCount();
        g_whole0 = DG::GetCounts().whole;
        if (!Lethal(copy)) return GuestMiss(s, Why::NoHit);
        g_judged = DG::GetCounts().whole - g_whole0;   // at once: a later bump of anything this peer moves counts as well
        return Go(G::Judge);
    default:
        return;
    }
}

void GuestTick(coop::net::Session& s) {
    if (g_hit && CB::RefusedAnswerCount() > g_refused0) {
        g_hit = false;
        GuestFail(s, Why::Refused);
        return Go(G::Idle);
    }
    switch (g_g) {
    case G::Idle:
        return;
    case G::Grabbing: {
        void* const copy = Copy(g_gEid);
        if (copy && Grab(copy)) {
            UE_LOGI("%s the guest holds eid=%u", kTag, g_gEid);
            return Go(G::Idle);
        }
        if (Now() - g_gMs > kGuestBoundMs) { GuestMiss(s, copy ? Why::NoGrab : Why::NoCopy); return Go(G::Idle); }
        return;
    }
    case G::Shards: {
        const uint32_t made = CountOf(kShard) - g_gShards0;
        if (made > g_gShards) { GuestFail(s, Why::ShardsMore); return Go(G::Idle); }
        if (made == g_gShards && !Copy(g_gEid)) {
            g_hit = false;
            Send(s, Word::ShardsRead, made);
            return Go(G::Idle);
        }
        if (Now() - g_gMs > kGuestBoundMs) {
            UE_LOGW("%s the guest reads %u of the host's %u shard(s)", kTag, made, g_gShards);
            GuestMiss(s, Why::NeverRead);
            return Go(G::Idle);
        }
        return;
    }
    case G::Judge: {
        if (Now() - g_gMs < kRestMs) return;
        coop::director::CallOnPlayer(Me(), L"dropGrabObject");   // the next steps want an empty hand
        const uint32_t asked = CB::AskedCount() - g_asked0;
        UE_LOGI("%s break: the guest's hit on the unbreakable container: judged %llu time(s), asked %u", kTag, g_judged, asked);
        if (g_judged == 0) GuestMiss(s, Why::NotJudged);
        else if (asked != 0) GuestFail(s, Why::Asked);
        else Send(s, Word::WholeKept);
        return Go(G::Idle);
    }
    }
}

void Reset() {
    g_prop.Reset();
    g_eid = g_shards0 = g_made = 0;
    g_g = G::Idle;
    g_gEid = g_gShards0 = g_gShards = g_asked0 = g_refused0 = 0;
    g_whole0 = g_judged = 0;
    g_hit = false;
}

}  // namespace coop::dev::guest_acts_drill::detail::breaks
