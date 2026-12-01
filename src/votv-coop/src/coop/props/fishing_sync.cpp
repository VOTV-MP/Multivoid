// coop/props/fishing_sync.cpp -- see coop/props/fishing_sync.h.
//
// 0.9.0n prop_fishingRod_C: playerHandUse_LMB (no line out) binds the scroll wheel, sets `length` 2000, spawns a
// fishingRodString_C at its `end` with `vel` (the camera's forward x 1500), `rod`, `chance` (its lure), `luck`, `bait`
// and `eat`, sets `string`, runs the line's setLength, attaches the line's root to its StaticMesh and plays `test`. The
// wheel adds or takes 25 from `length` and runs upd (clamped, setLength on the line). playerHandUse_RMB destroys a line
// out (unbind, `test` reversed); with none and no bait, a blocking hit on a prop_fishbait_C copies its exponent, eat and
// lure into luck, eat and lure and its name into `bait` and destroys it; with bait, it spawns the bait back as props at
// the player and clears `bait`. fishingRodString_C: BeginPlay flings its float and hook at `vel` and shows the bait's
// mesh on `baitmesh`; ReceiveTick, while no catch hangs on it and its float and hook are under water, rolls `chance` for
// a catch (a prop at `hookend`, unsaved for 30-60 s, the hook clipped to it through `buoy2hook`, setHookLoc and
// `hookcomp`) and `eat` for the bait (cleared on line and rod, the mesh off). Its ReceiveDestroyed keeps the catch (saved,
// no lifespan); Dest, bound to the catch's destroy, frees the hook. The rod's `player` is read by the catch roll.

#include "coop/props/fishing_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_timeline.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::fishing_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace HI = coop::hand_item;

UE_FACT_FN(kRowRodRmb, "fishing_sync", L"prop_fishingRod_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowLineTick, "fishing_sync", L"fishingRodString_C", L"ReceiveTick", Declared);
constexpr int kTagRodRmb = 0x46495331, kTagLineTick = 0x46495332;   // 'FIS'
constexpr const wchar_t* kRod = L"prop_fishingRod_C";
constexpr const wchar_t* kLine = L"fishingRodString_C";
constexpr const wchar_t* kBaitProp = L"prop_fishbait_C";
constexpr float kReachCm = 400.f;        // a bait a client loads lies this near its body on the host
constexpr uint64_t kLengthGapMs = 100;   // a wheel's run of length changes is told at most this often, the last always
constexpr uint64_t kWaitMs = 4000;       // a word about a rod whose mirror or catch is not here yet waits this long
constexpr int kAsksPerSecond = 40;
constexpr float kMaxSpeed = 20000.f, kMaxLength = 100000.f, kMaxFigure = 1.0e6f;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }
bool Live() { return IsClient() && g_session->connected(); }
uint8_t OwnSlot() { return coop::players::Registry::Get().LocalPeerId(); }

// ---- fields ---------------------------------------------------------------------------------------------------------

bool IsClass(void* o, const wchar_t* cls) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), cls); }
bool IsKind(void* o, const wchar_t* cls) {
    if (!o || !R::IsLive(o)) return false;
    for (void* c = R::ClassOf(o); c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), cls)) return true;
    return false;
}
template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}
void* Obj(void* o, const wchar_t* name) {
    void* const* p = Field<void*>(o, name);
    void* const v = p ? *p : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}
void SetObj(void* o, const wchar_t* name, void* v) {
    if (void** p = Field<void*>(o, name)) *p = v;
}
float Fl(void* o, const wchar_t* name) {
    const float* p = Field<float>(o, name);
    return p ? *p : 0.f;
}
void SetFl(void* o, const wchar_t* name, float v) {
    if (float* p = Field<float>(o, name)) *p = v;
}
void Run0(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(o ? R::FindDispatchFunctionCached(R::ClassOf(o), fn) : nullptr);
    if (f.valid()) ue_wrap::Call(o, f);
}
uint32_t EidOf(void* o) {
    const EL::ElementId eid = o ? EL::Registry::Get().EidForActor(o) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}
void* BodyOf(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// A rod's bait: its prop row (empty for none) and the three figures the line rolls with.
struct Bait {
    std::string row;
    float luck = 0.f, eat = 0.f, lure = 0.f;
    bool operator==(const Bait& o) const { return row == o.row && luck == o.luck && eat == o.eat && lure == o.lure; }
    bool operator!=(const Bait& o) const { return !(*this == o); }
};

std::string RowOf(const R::FName* n) {
    std::string out;
    if (!n || n->ComparisonIndex == 0) return out;
    for (wchar_t ch : R::ToString(*n)) {
        if (out.size() + 1 >= static_cast<size_t>(N::kFishBaitChars)) break;
        if ((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9') || ch == L'_')
            out.push_back(static_cast<char>(ch));
    }
    return out == "None" ? std::string() : out;
}
Bait ReadBait(void* rod) {
    Bait b;
    b.row = RowOf(Field<R::FName>(rod, L"bait"));
    b.luck = Fl(rod, L"luck");
    b.eat = Fl(rod, L"eat");
    b.lure = Fl(rod, L"lure");
    return b;
}
void WriteName(void* o, const wchar_t* field, const std::string& row) {
    R::FName* const n = Field<R::FName>(o, field);
    if (!n) return;
    *n = row.empty() ? R::FName{0, 0} : ue_wrap::fname_utils::StringToFName(std::wstring(row.begin(), row.end()));
}
// The bait on the rod and, while a line is out, on the line (its `chance` is the rod's lure); a bait gone takes the
// line's bait mesh with it, as the line's own eaten roll does.
void ApplyBait(void* rod, const Bait& b) {
    WriteName(rod, L"bait", b.row);
    SetFl(rod, L"luck", b.luck);
    SetFl(rod, L"eat", b.eat);
    SetFl(rod, L"lure", b.lure);
    void* const line = Obj(rod, L"string");
    if (!line) return;
    WriteName(line, L"bait", b.row);
    SetFl(line, L"luck", b.luck);
    SetFl(line, L"eat", b.eat);
    SetFl(line, L"chance", b.lure);
    if (b.row.empty())
        if (void* const mesh = Obj(line, L"baitmesh")) E::ClearStaticMesh(mesh);
}
void PutBait(N::FishPayload& p, const Bait& b) {
    std::memset(p.bait, 0, sizeof(p.bait));
    std::memcpy(p.bait, b.row.data(), b.row.size() < sizeof(p.bait) ? b.row.size() : sizeof(p.bait) - 1);
    p.luck = b.luck;
    p.eat = b.eat;
    p.lure = b.lure;
}
Bait BaitOf(const N::FishPayload& p) {
    Bait b;
    b.row.assign(p.bait, strnlen(p.bait, sizeof(p.bait)));
    b.luck = p.luck;
    b.eat = p.eat;
    b.lure = p.lure;
    return b;
}

// ---- the line ---------------------------------------------------------------------------------------------------------

bool CompPose(void* comp, ue_wrap::FVector& at, ue_wrap::FRotator& rot) {
    ue_wrap::ParamFrame fl(comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"K2_GetComponentLocation") : nullptr);
    ue_wrap::ParamFrame fr(comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"K2_GetComponentRotation") : nullptr);
    if (!fl.valid() || !fr.valid() || !ue_wrap::Call(comp, fl) || !ue_wrap::Call(comp, fr)) return false;
    at = fl.Get<ue_wrap::FVector>(L"ReturnValue");
    rot = fr.Get<ue_wrap::FRotator>(L"ReturnValue");
    return true;
}
// K2_AttachToComponent with the game's own rules here (keep world, welded).
bool AttachTo(void* comp, void* parent) {
    ue_wrap::ParamFrame f(comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"K2_AttachToComponent") : nullptr);
    return f.valid() && f.Set<void*>(L"Parent", parent) && f.Set<uint8_t>(L"LocationRule", 1) &&
           f.Set<uint8_t>(L"RotationRule", 1) && f.Set<uint8_t>(L"ScaleRule", 1) && f.Set<bool>(L"bWeldSimulatedBodies", true) &&
           ue_wrap::Call(comp, f);
}
void SetLength(void* line, float length) {
    ue_wrap::ParamFrame f(line ? R::FindDispatchFunctionCached(R::ClassOf(line), L"setLength") : nullptr);
    if (f.valid() && f.Set<float>(L"len", length)) ue_wrap::Call(line, f);
}

// The rod's own cast, made on a rod no hand here uses: the line flung from its tip at `vel`, at `length`, with the
// rod's bait, attached to it, the rod's `test` played. The scroll wheel is not bound: that is the holder's.
void* CastLine(void* rod, const ue_wrap::FVector& vel, float length) {
    void* const end = Obj(rod, L"end");
    void* const mesh = Obj(rod, L"StaticMesh");
    void* const cls = ue_wrap::object_index::ClassByName(kLine);
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!end || !mesh || !cls || !CompPose(end, at, rot)) return nullptr;
    void* const line = E::BeginDeferredSpawn(cls, at, rot, 0);
    if (!line) return nullptr;
    if (ue_wrap::FVector* v = Field<ue_wrap::FVector>(line, L"vel")) *v = vel;
    SetObj(line, L"rod", rod);
    const R::FName* const rodBait = Field<R::FName>(rod, L"bait");
    if (R::FName* n = Field<R::FName>(line, L"bait"); n && rodBait) *n = *rodBait;
    SetFl(line, L"chance", Fl(rod, L"lure"));
    SetFl(line, L"luck", Fl(rod, L"luck"));
    SetFl(line, L"eat", Fl(rod, L"eat"));
    if (!E::FinishDeferredSpawn(line, at, rot)) return nullptr;
    SetObj(rod, L"string", line);
    SetFl(rod, L"length", length);
    SetLength(line, length);
    AttachTo(Obj(line, L"root"), mesh);
    if (void* const t = Obj(rod, L"test")) ue_wrap::engine_timeline::PlayFromStart(t);
    return line;
}

// The rod's own reel-in: its line destroyed (the line's ReceiveDestroyed keeps a catch on it), `test` reversed.
void ReelIn(void* rod) {
    if (void* const line = Obj(rod, L"string")) E::DestroyActor(line);
    SetObj(rod, L"string", nullptr);
    if (void* const t = Obj(rod, L"test")) ue_wrap::engine_timeline::ReverseFromEnd(t);
}

// The line's own catch, on a catch this peer did not roll: the hook clipped to the caught prop's body as the line's
// tick clips it.
bool HangCatch(void* line, void* fish) {
    void* const c = E::RootComponentOf(fish);
    void* const buoy = Obj(line, L"buoycomp");
    void* const hook = Obj(line, L"hookcomp");
    void* const joint = Obj(line, L"buoy2hook");
    if (!c || !buoy || !hook || !joint) return false;
    SetObj(line, L"catched", fish);
    SetObj(line, L"c", c);
    {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(joint), L"SetConstrainedComponents"));
        if (f.valid() && f.Set<void*>(L"Component1", buoy) && f.Set<void*>(L"Component2", c)) ue_wrap::Call(joint, f);
    }
    {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(joint), L"SetConstraintReferencePosition"));
        if (f.valid() && f.Set<uint8_t>(L"Frame", 0) && f.Set<ue_wrap::FVector>(L"RefPosition", ue_wrap::FVector{0.f, 0.f, -13.5f}))
            ue_wrap::Call(joint, f);
    }
    Run0(line, L"setHookLoc");
    AttachTo(hook, c);
    if (void* const cable = Obj(line, L"cbuoytohook"))
        if (const ue_wrap::FVector* endAt = Field<ue_wrap::FVector>(cable, L"EndLocation")) {
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(hook), L"K2_SetRelativeLocation"));
            if (f.valid() && f.Set<ue_wrap::FVector>(L"NewLocation", *endAt)) ue_wrap::Call(hook, f);
        }
    E::SetComponentCollisionEnabled(hook, 0);
    return true;
}
// The line's own Dest, for a catch that went: the hook freed.
void FreeHook(void* line) {
    ue_wrap::ParamFrame f(line ? R::FindDispatchFunctionCached(R::ClassOf(line), L"Dest") : nullptr);
    if (f.valid()) ue_wrap::Call(line, f);
}

// ---- state --------------------------------------------------------------------------------------------------------------

// This player's own rod as last told.
struct Own {
    void* rod = nullptr;
    void* line = nullptr;
    float length = 0.f;       // as last told
    bool lengthOwed = false;
    uint64_t lengthAt = 0;
    Bait bait;                // HOST: as last told; CLIENT: as the host last named it
    uint32_t catchEid = 0;    // HOST: the catch last named
} g_own;

// Per slot: HOST, its mirror of that hand (its bait and catch as last named, the cast's start velocity); CLIENT, the rod
// shown for that slot (the catch hung on its line).
struct Rod {
    void* rod = nullptr;
    Bait bait;
    uint32_t catchEid = 0;
    ue_wrap::FVector vel{};
};
Rod g_rod[N::kMaxPeers];
ue_wrap::FVector g_ownVel{};

struct Wait {
    N::FishPayload p;
    int sender;   // HOST: the asker; CLIENT: -1
    uint64_t until;
};
std::vector<Wait> g_waits;

int g_askCount[N::kMaxPeers] = {};
uint64_t g_askWindow[N::kMaxPeers] = {};
uint32_t g_told = 0, g_asked = 0, g_shown = 0, g_refused = 0, g_ticksRefused = 0, g_expired = 0;

const char* OpName(uint8_t op) {
    switch (op) {
    case N::kFishOpCast: return "cast";
    case N::kFishOpLength: return "length";
    case N::kFishOpReel: return "reel-in";
    case N::kFishOpBait: return "bait";
    case N::kFishOpCatch: return "catch";
    case N::kFishOpLoadAsk: return "bait load";
    case N::kFishOpUnloadAsk: return "bait give-back";
    default: return "?";
    }
}

// HOST: a word about `slot`'s rod to every client, or to every client but `skip`, or to `only` alone.
void Say(N::FishPayload p, uint8_t slot, int skip = -1, int only = -1) {
    p.slot = slot;
    const bool ok = only >= 0 ? g_session->SendReliableToSlot(only, N::ReliableKind::FishState, &p, sizeof(p))
                              : g_session->SendReliable(N::ReliableKind::FishState, &p, sizeof(p), skip);
    if (ok && only < 0 && ++g_told <= 12)
        UE_LOGI("fishing_sync: HOST slot %u's %s (bait '%s', length %.0f, eid %u) -- told the players", slot, OpName(p.op),
                p.bait, static_cast<double>(p.length), p.eid);
}
// CLIENT: a word about this player's own rod to the host, its hand announced first on the one ordered lane.
void AskHost(N::FishPayload p, void* rod) {
    if (void* const local = coop::players::Registry::Get().Local()) HI::AnnounceHeldNow(*g_session, local, rod);
    p.slot = 0;
    if (g_session->SendReliable(N::ReliableKind::FishAsk, &p, sizeof(p)) && ++g_asked <= 12)
        UE_LOGI("fishing_sync: CLIENT this player's %s (bait '%s', length %.0f, eid %u) -- told the host", OpName(p.op), p.bait,
                static_cast<double>(p.length), p.eid);
}
// This player's own rod changed: the host tells the players, a client tells the host.
void Tell(uint8_t op, void* rod, const ue_wrap::FVector* vel = nullptr) {
    N::FishPayload p{};
    p.op = op;
    if (vel) {
        p.vel[0] = vel->X;
        p.vel[1] = vel->Y;
        p.vel[2] = vel->Z;
    }
    if (op == N::kFishOpCast || op == N::kFishOpLength) p.length = Fl(rod, L"length");
    if (op == N::kFishOpCast || op == N::kFishOpBait) PutBait(p, ReadBait(rod));
    if (IsHost()) Say(p, OwnSlot());
    else AskHost(p, rod);
}

// ---- the holder ---------------------------------------------------------------------------------------------------------

// HOST: a catch on `rod`'s line, named once its prop has an element id. `named` is the catch last named for that rod.
void NameCatch(void* rod, uint8_t slot, uint32_t& named) {
    void* const line = Obj(rod, L"string");
    void* const fish = line ? Obj(line, L"catched") : nullptr;
    const uint32_t eid = EidOf(fish);
    if (fish && !eid) return;   // the prop lanes have not keyed it yet
    if (eid == named) return;
    named = eid;
    if (!eid) return;   // a catch that went ends on every peer by its prop's destroy
    N::FishPayload p{};
    p.op = N::kFishOpCatch;
    p.eid = eid;
    Say(p, slot);
}

void TickOwn(uint64_t now) {
    void* rod = HI::LocalHandActor();
    if (!IsClass(rod, kRod)) rod = nullptr;
    if (rod != g_own.rod) {
        const bool lineWent = g_own.line != nullptr;
        void* const was = g_own.rod;
        g_own = Own{};
        g_own.rod = rod;
        if (lineWent && was) {
            N::FishPayload p{};
            p.op = N::kFishOpReel;
            if (IsHost()) Say(p, OwnSlot());
            else if (g_session->SendReliable(N::ReliableKind::FishAsk, &p, sizeof(p))) ++g_asked;
        }
        if (!rod) return;
        g_own.bait = ReadBait(rod);
        g_own.length = Fl(rod, L"length");
        Tell(N::kFishOpBait, rod);   // the bait this rod came with, from its holder's inventory
    }
    if (!rod) return;
    void* const line = Obj(rod, L"string");
    if (line && line != g_own.line) {
        const ue_wrap::FVector* const v = Field<ue_wrap::FVector>(line, L"vel");
        g_ownVel = v ? *v : ue_wrap::FVector{};
        Tell(N::kFishOpCast, rod, &g_ownVel);
        g_own.length = Fl(rod, L"length");
        g_own.lengthOwed = false;
        g_own.catchEid = 0;
    } else if (!line && g_own.line) {
        Tell(N::kFishOpReel, rod);
    }
    g_own.line = line;
    const float length = Fl(rod, L"length");
    if (line && std::fabs(length - g_own.length) > 0.5f) g_own.lengthOwed = true;
    if (line && g_own.lengthOwed && now >= g_own.lengthAt + kLengthGapMs) {
        Tell(N::kFishOpLength, rod);
        g_own.length = length;
        g_own.lengthOwed = false;
        g_own.lengthAt = now;
    }
    if (!IsHost()) return;
    const Bait b = ReadBait(rod);
    if (b != g_own.bait) {   // the host's own load, give-back or eaten bait
        g_own.bait = b;
        Tell(N::kFishOpBait, rod);
    }
    NameCatch(rod, OwnSlot(), g_own.catchEid);
}

// HOST: each mirror's bait (a load, a give-back or an eaten roll here) and catch, named to every player.
void TickMirrors() {
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Rod& r = g_rod[slot];
        void* rod = HI::MirrorActorForSlot(static_cast<uint8_t>(slot));
        if (!IsClass(rod, kRod)) rod = nullptr;
        if (rod != r.rod) {
            r = Rod{};
            r.rod = rod;
            if (rod) r.bait = ReadBait(rod);   // the holder tells this rod's bait
        }
        if (!rod) continue;
        const Bait b = ReadBait(rod);
        if (b != r.bait) {
            r.bait = b;
            N::FishPayload p{};
            p.op = N::kFishOpBait;
            PutBait(p, b);
            Say(p, static_cast<uint8_t>(slot));
        }
        NameCatch(rod, static_cast<uint8_t>(slot), r.catchEid);
    }
}

// CLIENT: a catch hung on a line here whose prop went (its lifespan ran out on the host) frees the hook.
void TickHung() {
    for (int slot = 0; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Rod& r = g_rod[slot];
        if (!r.catchEid) continue;
        if (EL::LiveActorOfType(static_cast<EL::ElementId>(r.catchEid), EL::ElementType::Prop)) continue;
        void* const rod = slot == OwnSlot() ? HI::LocalHandActor() : HI::MirrorActorForSlot(static_cast<uint8_t>(slot));
        if (IsClass(rod, kRod))
            if (void* const line = Obj(rod, L"string")) FreeHook(line);
        r.catchEid = 0;
    }
}

// ---- doing a word ---------------------------------------------------------------------------------------------------------

enum class Done { Yes, Wait, Refused };

// CLIENT: the host's word about `p.slot`'s rod, on this player's own rod or its mirror of that hand.
Done ShowState(const N::FishPayload& p) {
    const bool own = p.slot == OwnSlot();
    void* const rod = own ? HI::LocalHandActor() : HI::MirrorActorForSlot(p.slot);
    if (!IsClass(rod, kRod)) return Done::Wait;
    Rod& r = g_rod[p.slot];
    switch (p.op) {
    case N::kFishOpCast:
        if (own) return Done::Yes;   // the holder's own line is out already
        if (Obj(rod, L"string")) ReelIn(rod);
        ApplyBait(rod, BaitOf(p));
        r.catchEid = 0;
        return CastLine(rod, ue_wrap::FVector{p.vel[0], p.vel[1], p.vel[2]}, p.length) ? Done::Yes : Done::Refused;
    case N::kFishOpLength:
        if (own) return Done::Yes;
        SetFl(rod, L"length", p.length);
        Run0(rod, L"upd");
        return Done::Yes;
    case N::kFishOpReel:
        if (!own) ReelIn(rod);
        r.catchEid = 0;
        return Done::Yes;
    case N::kFishOpBait:
        ApplyBait(rod, BaitOf(p));
        if (own) g_own.bait = BaitOf(p);
        return Done::Yes;
    case N::kFishOpCatch: {
        void* const line = Obj(rod, L"string");
        if (!line) return Done::Yes;   // reeled in here before the word came
        void* const fish = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
        if (!fish) return Done::Wait;
        if (!HangCatch(line, fish)) return Done::Refused;
        r.catchEid = p.eid;
        return Done::Yes;
    }
    default: return Done::Refused;
    }
}

// HOST: a client's word about its own rod, done on the host's mirror of that hand.
Done DoAsk(int sender, const N::FishPayload& p) {
    if (!HI::HeldClassIs(static_cast<uint8_t>(sender), kRod)) return Done::Refused;
    void* const rod = HI::MirrorActorForSlot(static_cast<uint8_t>(sender));
    if (!IsClass(rod, kRod)) return Done::Wait;
    Rod& r = g_rod[sender];
    void* const body = BodyOf(sender);
    void* const line = Obj(rod, L"string");
    switch (p.op) {
    case N::kFishOpCast: {
        if (line) ReelIn(rod);
        SetObj(rod, L"player", body);   // the catch roll reads its player's place
        r.vel = ue_wrap::FVector{p.vel[0], p.vel[1], p.vel[2]};
        r.catchEid = 0;
        if (!CastLine(rod, r.vel, p.length)) return Done::Refused;
        N::FishPayload q = p;
        PutBait(q, ReadBait(rod));   // the host's figures, not the asker's
        Say(q, static_cast<uint8_t>(sender), sender);
        return Done::Yes;
    }
    case N::kFishOpLength:
        if (!line) return Done::Refused;
        SetFl(rod, L"length", p.length);
        Run0(rod, L"upd");
        Say(p, static_cast<uint8_t>(sender), sender);
        return Done::Yes;
    case N::kFishOpReel:
        ReelIn(rod);
        r.catchEid = 0;
        Say(p, static_cast<uint8_t>(sender), sender);
        return Done::Yes;
    case N::kFishOpBait:   // a rod taken into the hand, with the bait its holder's inventory kept on it
        if (line) return Done::Refused;
        ApplyBait(rod, BaitOf(p));
        r.bait = BaitOf(p);
        Say(p, static_cast<uint8_t>(sender), sender);
        return Done::Yes;
    case N::kFishOpLoadAsk: {
        void* const bait = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
        ue_wrap::FVector at{}, by{};
        const R::FName* const name = Field<R::FName>(bait, L"name");
        if (line || !ReadBait(rod).row.empty() || !IsKind(bait, kBaitProp) || !name || !body || !E::TryGetActorLocation(bait, at) ||
            !E::TryGetActorLocation(body, by) ||
            (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) > kReachCm * kReachCm)
            return Done::Refused;
        SetFl(rod, L"luck", Fl(bait, L"exponent"));
        SetFl(rod, L"eat", Fl(bait, L"eat"));
        SetFl(rod, L"lure", Fl(bait, L"lure"));
        if (R::FName* n = Field<R::FName>(rod, L"bait")) *n = *name;
        E::DestroyActor(bait);
        return Done::Yes;   // the mirrors' sweep names the bait to every player
    }
    case N::kFishOpUnloadAsk: {
        if (line || ReadBait(rod).row.empty() || !body) return Done::Refused;
        // The rod's own give-back, its player the asker's body: the bait is born here, beside it, and reaches every player.
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(rod), L"playerHandUse_RMB"));
        if (!f.valid() || !f.Set<void*>(L"player", body) || !ue_wrap::Call(rod, f)) return Done::Refused;
        return Done::Yes;
    }
    default: return Done::Refused;
    }
}

void Keep(const N::FishPayload& p, int sender) {
    if (g_waits.size() >= 32) g_waits.erase(g_waits.begin());
    g_waits.push_back(Wait{p, sender, ::GetTickCount64() + kWaitMs});
}

void TickWaits(uint64_t now) {
    for (size_t i = 0; i < g_waits.size();) {
        const Wait w = g_waits[i];
        const Done d = w.sender >= 0 ? DoAsk(w.sender, w.p) : ShowState(w.p);
        if (d == Done::Wait && now < w.until) {
            ++i;
            continue;
        }
        if (d == Done::Wait && ++g_expired <= 6)
            UE_LOGW("fishing_sync: slot %d's %s waited %llu ms for its rod or catch here and was dropped",
                    w.sender >= 0 ? w.sender : w.p.slot, OpName(w.p.op), static_cast<unsigned long long>(kWaitMs));
        g_waits.erase(g_waits.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// ---- the watches ----------------------------------------------------------------------------------------------------------

// CLIENT: the rod's right use with no line out is the bait's: a load of the bait it is aimed at, or the give-back of the
// one it holds, each asked of the host (the bait prop is taken, or born, there). A reel-in runs here and is told.
sg::Verdict OnRodRmbPre(const sg::Call& c) {
    if (c.tag != kTagRodRmb || !Live() || !c.locals || c.object != HI::LocalHandActor() || !IsClass(c.object, kRod))
        return sg::Verdict::Run;
    if (Obj(c.object, L"string")) return sg::Verdict::Run;
    N::FishPayload p{};
    if (ReadBait(c.object).row.empty()) {
        const int32_t po = R::FindPropertyOffset(c.function, L"player");
        void* const player = po >= 0 ? *reinterpret_cast<void* const*>(c.locals + po) : nullptr;
        ue_wrap::hit_result::Hit hit;
        if (!player || !ue_wrap::hit_result::ReadField(player, L"hitresult", &hit) || !hit.blocking || !IsKind(hit.actor, kBaitProp))
            return sg::Verdict::Run;
        p.eid = EidOf(hit.actor);
        if (!p.eid) return sg::Verdict::Run;
        p.op = N::kFishOpLoadAsk;
    } else {
        p.op = N::kFishOpUnloadAsk;
    }
    AskHost(p, c.object);
    return sg::Verdict::Cancel;
}

// CLIENT: a line's catch and eaten rolls are the host's, on the host's copy of that line.
sg::Verdict OnLineTickPre(const sg::Call& c) {
    if (c.tag != kTagLineTick || !Live()) return sg::Verdict::Run;
    if (++g_ticksRefused == 1) UE_LOGI("fishing_sync: CLIENT a line's tick refused here -- its catch and bait rolls are the host's");
    return sg::Verdict::Cancel;
}

struct Watch {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PreFn pre;
};
const Watch kWatches[] = {{&kRowRodRmb, kTagRodRmb, &OnRodRmbPre}, {&kRowLineTick, kTagLineTick, &OnLineTickPre}};

bool Finite(float v, float bound) { return std::isfinite(v) && std::fabs(v) <= bound; }

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    for (const Watch& w : kWatches)
        if (!sg::WatchName(*w.row, w.tag, w.pre, nullptr))
            UE_LOGE("fishing_sync: the watch on %ls.%ls was refused", w.row->Class(), w.row->Name());
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        bool settled = true, live = true;
        for (const Watch& w : kWatches) {
            settled = settled && sg::NameWatchSettled(*w.row, w.tag);
            live = live && sg::NameWatchLive(*w.row, w.tag);
        }
        if (settled) {
            g_settled = true;
            if (live) UE_LOGI("fishing_sync: the watches on the rod's right use and the line's tick are live");
            else UE_LOGE("fishing_sync: a fishing watch is not live -- a client's line rolls its own catches");
        }
    }
    if (!g_session || !g_session->running() || !g_session->connected()) return;
    const uint64_t now = ::GetTickCount64();
    TickOwn(now);
    if (IsHost()) TickMirrors();
    else TickHung();
    TickWaits(now);
}

bool WellFormed(bool ask, const N::FishPayload& p) {
    if (p.op < N::kFishOpCast || p.op > N::kFishOpUnloadAsk || p.pad[0] || p.pad[1]) return false;
    if (ask ? (p.slot != 0 || p.op == N::kFishOpCatch) : (p.slot >= N::kMaxPeers || p.op >= N::kFishOpLoadAsk)) return false;
    const bool byEid = p.op == N::kFishOpCatch || p.op == N::kFishOpLoadAsk;
    if (byEid != (p.eid != 0)) return false;
    for (float v : p.vel)
        if (!Finite(v, kMaxSpeed)) return false;
    if (!Finite(p.length, kMaxLength) || p.length < 0.f) return false;
    if (!Finite(p.luck, kMaxFigure) || !Finite(p.eat, kMaxFigure) || !Finite(p.lure, kMaxFigure)) return false;
    const size_t n = strnlen(p.bait, sizeof(p.bait));
    if (n >= sizeof(p.bait)) return false;
    for (size_t i = 0; i < n; ++i) {
        const char ch = p.bait[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')) return false;
    }
    return true;
}

void OnAsk(int senderSlot, const N::FishPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint64_t now = ::GetTickCount64();
    if (now >= g_askWindow[senderSlot] + 1000) {
        g_askWindow[senderSlot] = now;
        g_askCount[senderSlot] = 0;
    }
    if (++g_askCount[senderSlot] > kAsksPerSecond) {
        if (++g_refused <= 6) UE_LOGW("fishing_sync: HOST slot %d's %s refused (past %d a second)", senderSlot, OpName(p.op), kAsksPerSecond);
        return;
    }
    const Done d = DoAsk(senderSlot, p);
    if (d == Done::Wait) Keep(p, senderSlot);
    else if (d == Done::Refused && ++g_refused <= 6)
        UE_LOGW("fishing_sync: HOST slot %d's %s refused (its hand, its rod's line or bait, or the bait's reach)", senderSlot,
                OpName(p.op));
    else if (d == Done::Yes && ++g_shown <= 12)
        UE_LOGI("fishing_sync: HOST did slot %d's %s on its rod here", senderSlot, OpName(p.op));
}

void OnState(const N::FishPayload& p) {
    if (!IsClient()) return;
    const Done d = ShowState(p);
    if (d == Done::Wait) Keep(p, -1);
    else if (d == Done::Yes && ++g_shown <= 12)
        UE_LOGI("fishing_sync: CLIENT slot %u's %s shown here (bait '%s', eid %u)", p.slot, OpName(p.op), p.bait, p.eid);
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    for (int s = 0; s < static_cast<int>(N::kMaxPeers); ++s) {
        if (s == slot) continue;
        const bool own = s == OwnSlot();
        void* const rod = own ? HI::LocalHandActor() : HI::MirrorActorForSlot(static_cast<uint8_t>(s));
        if (!IsClass(rod, kRod)) continue;
        N::FishPayload p{};
        p.op = N::kFishOpBait;
        PutBait(p, ReadBait(rod));
        Say(p, static_cast<uint8_t>(s), -1, slot);
        void* const line = Obj(rod, L"string");
        if (!line) continue;
        const ue_wrap::FVector vel = own ? g_ownVel : g_rod[s].vel;
        N::FishPayload c{};
        c.op = N::kFishOpCast;
        c.vel[0] = vel.X;
        c.vel[1] = vel.Y;
        c.vel[2] = vel.Z;
        c.length = Fl(rod, L"length");
        PutBait(c, ReadBait(rod));
        Say(c, static_cast<uint8_t>(s), -1, slot);
        const uint32_t eid = EidOf(Obj(line, L"catched"));
        if (!eid) continue;
        N::FishPayload k{};
        k.op = N::kFishOpCatch;
        k.eid = eid;
        Say(k, static_cast<uint8_t>(s), -1, slot);
    }
}

void OnDisconnect() {
    if (g_told || g_asked || g_shown || g_refused || g_ticksRefused)
        UE_LOGI("fishing_sync: session end -- told %u, asked %u, done or shown %u, refused %u, line ticks refused %u, waits dropped %u",
                g_told, g_asked, g_shown, g_refused, g_ticksRefused, g_expired);
    g_own = Own{};
    for (Rod& r : g_rod) r = Rod{};
    g_ownVel = {};
    g_waits.clear();
    for (int& n : g_askCount) n = 0;
    for (uint64_t& t : g_askWindow) t = 0;
    g_told = g_asked = g_shown = g_refused = g_ticksRefused = g_expired = 0;
}

}  // namespace coop::fishing_sync
