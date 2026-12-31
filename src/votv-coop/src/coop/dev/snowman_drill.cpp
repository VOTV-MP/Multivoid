// coop/dev/snowman_drill.cpp -- see coop/dev/snowman_drill.h.

#include "coop/dev/snowman_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_props.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_snowman.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/prop_syncer.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/session/world_load_episode.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace coop::dev::snowman_drill {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace SY = coop::prop_syncer;
using ue_wrap::FVector;

constexpr const wchar_t* kSnowman = L"snowman_C";
constexpr const wchar_t* kRoll = L"prop_snowballRoll_C";
constexpr const wchar_t* kRollHit =
    L"BndEvt__prop_snowballRoll_StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature";
constexpr const wchar_t* kManHit = L"BndEvt__snowman_body_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature";
constexpr uint64_t kBoundMs = 60000, kJoinBoundMs = 420000;   // a wait that ends on no event says INVALID past these
constexpr uint64_t kSettleMs = 4000;      // HOST: from the guest standing by the spot to the first word
constexpr uint64_t kBlowMs = 1500;        // GUEST: how long the copy is watched after the blow that must not break it
constexpr float kHostSize = 1.2f, kGuestSize = 1.4f;   // the first snowball's, by the host's roll and then the guest's
constexpr float kBigSize = 1.7f;          // the second's: over twice the snowman the first makes (0.7)
constexpr float kClampedMax = 5.0f;       // the third's: past one report's growth at most, far under what it says
constexpr const wchar_t* kSwapKey = L"drill-face";   // the rock whose hand changes before the host's answer

// The words (tag kSnowman): the word in the top byte, an element id below it. Each of the host's starts a step of the guest's, which
// answers with kDone, kFail or kMissed (their value the step's own word).
enum Word : uint8_t { kLook = 1, kSize, kPress, kMade, kBig, kGrown, kDeck, kDecked, kBreak, kBroken, kDone, kFail, kMissed,
                      kSwap, kSwapped, kHuge, kKept };

bool Enabled() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::snowman_drill);
    return on;
}

uint64_t Now() { return ::GetTickCount64(); }

bool g_started = false, g_over = false;
uint32_t g_base = 0, g_read = 0;

void Send(N::Session& s, uint8_t word, uint32_t arg = 0) {
    DM::Send(s, DM::Tag::kSnowman, (static_cast<uint32_t>(word) << 24) | (arg & 0x00FFFFFFu));
}

bool NextWord(uint8_t& word, uint32_t& arg) {
    if (g_read >= DM::Count(DM::Tag::kSnowman) - g_base) return false;
    const uint32_t t = DM::TokenAt(DM::Tag::kSnowman, g_base + g_read++);
    word = static_cast<uint8_t>(t >> 24);
    arg = t & 0x00FFFFFFu;
    return true;
}

void Fact(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[SNOWMAN-DRILL] %s", buf);
}

// ---- the two sides' reads ----

uint32_t EidOf(void* o) {
    const EL::ElementId eid = o ? EL::Registry::Get().EidForActor(o) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}
void* Man(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor); }
void* Ball(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop); }

int LiveSnowmen(void* const* skip, int nSkip, void** other) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(kSnowman)) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        ++n;
        bool known = false;
        for (int i = 0; i < nSkip; ++i) known = known || skip[i] == o;
        if (!known && other) *other = o;
    }
    return n;
}
int LiveSnowmen() { return LiveSnowmen(nullptr, 0, nullptr); }

int32_t* StageAt(void* man) {
    const int32_t off = man ? R::FindPropertyOffset(R::ClassOf(man), L"stage") : -1;
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<char*>(man) + off) : nullptr;
}
int StageOf(void* man) {
    const int32_t* const s = StageAt(man);
    return s ? *s : -1;
}

uint8_t* BoolAt(void* o, const wchar_t* name, uint8_t& mask) {
    int32_t off = -1;
    return o && R::FindBoolProperty(R::ClassOf(o), name, off, mask) && off >= 0 ? static_cast<uint8_t*>(o) + off : nullptr;
}
bool Has(void* man, const wchar_t* name) {
    uint8_t mask = 0;
    const uint8_t* const b = BoolAt(man, name, mask);
    return b && (*b & mask) != 0;
}

float SizeOf(void* o) { return o ? E::GetActorScale3D(o).X : 0.f; }
bool IsSize(void* o, float size) { return std::fabs(SizeOf(o) - size) < 0.02f; }

// ---- the acts, as the game makes them ----

// A hit event of `o` with `other`: with none it is an empty hit, whose body changes nothing.
bool RunHit(void* o, const wchar_t* event, void* other) {
    ue_wrap::ParamFrame f(o ? R::FindDispatchFunctionCached(R::ClassOf(o), event) : nullptr);
    return f.valid() && (!other || f.Set<void*>(L"OtherActor", other)) && ue_wrap::Call(o, f);
}
// A roll's growth: the size as the hit sets it, then the hit.
bool RollTo(void* ball, float size) {
    return ball && E::SetActorScale3D(ball, FVector{size, size, size}) && RunHit(ball, kRollHit, nullptr);
}
bool Strike(void* man, void* striker) {
    ue_wrap::ParamFrame f(man ? R::FindDispatchFunctionCached(R::ClassOf(man), L"impactDamageCPP") : nullptr);
    return f.valid() && striker && f.Set<float>(L"damage", 100000.f) && f.Set<void*>(L"actor", striker) &&
           f.Set<FVector>(L"impact", FVector{0.f, 0.f, -5000.f}) && ue_wrap::Call(man, f);
}
bool UseHeldOn(void* me, void* man) {
    void* const held = coop::hand_item::LocalHandActor();
    ue_wrap::ParamFrame f(man ? R::FindDispatchFunctionCached(R::ClassOf(man), L"playerUsedOn") : nullptr);
    const int32_t off = me ? R::FindPropertyOffset(R::ClassOf(me), L"holding_name") : -1;
    if (!f.valid() || off < 0 || !held) return false;
    R::FName row;
    std::memcpy(&row, static_cast<const char*>(me) + off, sizeof(row));
    return f.Set<void*>(L"player", me) && f.Set<void*>(L"holdObject", held) && f.SetRaw(L"holdPropName", &row, sizeof(row)) &&
           ue_wrap::Call(man, f);
}
uint32_t Asked() { return coop::prop_act_kit::dev::Read().asked; }
// Whether the pocket holds the record of `key`: 1 or 0, -1 when it does not read.
int InPocket(const wchar_t* key) {
    ue_wrap::inventory::LivePersonalStore store;
    if (!ue_wrap::inventory::ReadLivePersonalStore(store)) return -1;
    for (const auto& record : store.records)
        if (record.key == key) return 1;
    return 0;
}

// ---- the host ----

enum class H : uint8_t { Place, Stand, Join, Settle, Look, Size, Rolled, Made, MadeSeen, BigBorn, Grown, GrownSeen, Decked, DeckedSeen,
                         Swapped, SwappedSeen, Broken, BrokenSeen, HugeBorn, HugeRolled };
H g_h = H::Place;
uint64_t g_hAt = 0;
FVector g_spot{};             // the middle of the drill's ground, at its floor
ue_wrap::CachedObjRef g_firstMan;
uint32_t g_first = 0, g_ball = 0, g_made = 0;
bool g_kept = false;          // the guest kept the rock it put away (the red arm, where the legs after it run)
void* g_ballActor = nullptr;

void HGo(H h) {
    g_h = h;
    g_hAt = Now();
}
void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_over) return;
    g_over = true;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say("snowman", o, "%s", buf);
}
void HostInvalid(const char* why) { Finish(RV::Outcome::Invalid, "%s", why); }

// Level open ground near the host's player: the middle, a place 3.5 m to each side and the guest's 2.2 m before it.
bool FindSpot(void* me) {
    FVector at{};
    if (!E::TryGetActorLocation(me, at)) return false;
    for (float r = 400.f; r <= 3000.f; r += 200.f) {
        for (int k = 0; k < 16; ++k) {
            const float a = 0.39269908f * static_cast<float>(k);
            const float x = at.X + r * std::cos(a), y = at.Y + r * std::sin(a);
            const float px[4] = {x, x, x, x - 220.f}, py[4] = {y, y + 350.f, y - 350.f, y};
            float z[4] = {};
            bool ok = true;
            for (int i = 0; i < 4 && ok; ++i)
                ok = coop::dev::drill_props::FloorAt(me, px[i], py[i], at.Z + 250.f, 700.f, 150.f, &z[i]) && std::fabs(z[i] - z[0]) < 20.f;
            if (!ok) continue;
            g_spot = FVector{x, y, z[0]};
            return true;
        }
    }
    return false;
}

void* SpawnBall(float dy, float size) {
    void* const b = ue_wrap::item_spawn::Spawn(kRoll, FVector{g_spot.X, g_spot.Y + dy, g_spot.Z + 55.f * size});
    return b;
}

void PlaceFirst(void* me) {
    // The walk of what stood before the session is what must share this one, so it is born before the catch is live.
    if (coop::world_actor_sync::IsInstalled()) return HostInvalid("the births' catch was live before the host's snowman stood");
    if (!FindSpot(me)) return HostInvalid("no level ground near the host for the snowmen");
    void* const man = ue_wrap::item_spawn::Spawn(kSnowman, FVector{g_spot.X, g_spot.Y + 350.f, g_spot.Z});
    int32_t* const stage = StageAt(man);
    uint8_t mask = 0;
    uint8_t* const hat = BoolAt(man, L"has_hat", mask);
    if (!stage || !hat) return HostInvalid("the host could not stand its snowman");
    *stage = 2;
    *hat = static_cast<uint8_t>(*hat | mask);
    ue_wrap::component_calls::CallParamlessNamed(man, L"upd");
    g_firstMan.Set(man);
    Fact("host: a finished snowman with a hat stands, before the births' catch as a save's does");
    HGo(H::Stand);
}

void HostTick(N::Session& s) {
    uint8_t w = 0;
    uint32_t arg = 0;
    bool done = false;
    while (!g_over && NextWord(w, arg)) {
        if (w == kFail) return Finish(RV::Outcome::Fail, "the guest's side of step %u failed (its log says how)", arg);
        if (w == kMissed) return Finish(RV::Outcome::Invalid, "the guest could not measure step %u (its log says why)", arg);
        if (w == kKept) g_kept = true;
        if (w == kDone || w == kKept) done = true;
    }
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    const uint64_t in = Now() - g_hAt;
    if (g_h != H::Place && in > (g_h == H::Join ? kJoinBoundMs : kBoundMs))
        return Finish(RV::Outcome::Invalid, "the host's step %d never ended", static_cast<int>(g_h));
    void* const first = Man(g_first);
    switch (g_h) {
    case H::Place:
        if (s.connected()) return HostInvalid("the guest was here before the host's snowman stood");
        return PlaceFirst(me);
    case H::Stand:
        if (!g_firstMan.Alive()) return HostInvalid("the host's snowman is gone");
        if ((g_first = EidOf(g_firstMan.Get())) != 0) {
            Fact("host: the standing snowman is shared (eid %u)", g_first);
            return HGo(H::Join);
        }
        if (coop::prop_act_snowman::dev::StandingWalked())   // the walk enrols in the same call, so no id is to come
            Finish(RV::Outcome::Fail, "the snowman that stood before the session took no element id: a joiner has none");
        return;
    case H::Join:
        if (!s.connected() || !s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1)) return;
        if (!coop::teleport_client::OrderToPose(s, 1, FVector{g_spot.X - 220.f, g_spot.Y, g_spot.Z + 110.f}, ue_wrap::FRotator{}))
            return HostInvalid("the guest could not be stood by the spot");
        return HGo(H::Settle);
    case H::Settle:
        if (in < kSettleMs) return;
        Send(s, kLook, g_first);
        return HGo(H::Look);
    case H::Look:
        if (!done) return;
        g_ballActor = SpawnBall(0.f, kHostSize);
        if (!g_ballActor) return HostInvalid("no snowball was born");
        return HGo(H::Size);
    case H::Size:
        if ((g_ball = EidOf(g_ballActor)) == 0 || in < 1500) return;   // born, then grown: the birth carries a size of its own
        if (!RollTo(Ball(g_ball), kHostSize)) return HostInvalid("the host's snowball did not roll");
        Send(s, kSize, g_ball);
        return HGo(H::Rolled);
    case H::Rolled:
        if (!done) return;
        // The guest's report came before its word, on the one ordered stream.
        if (!IsSize(Ball(g_ball), kGuestSize))
            return Finish(RV::Outcome::Fail, "the guest rolled the snowball to %.2f and the host's is %.2f", kGuestSize, SizeOf(Ball(g_ball)));
        Fact("host: the guest's roll grew the host's snowball to %.2f", SizeOf(Ball(g_ball)));
        Send(s, kPress, g_ball);
        return HGo(H::Made);
    case H::Made: {
        void* const ball = Ball(g_ball);
        if (ball) {
            if (SizeOf(ball) < kGuestSize - 0.05f) HostInvalid("the snowball was off the ground at the press, which took from its size");
            return;
        }
        void* made = nullptr;
        void* const skip[1] = {first};
        if (LiveSnowmen(skip, 1, &made) != 2 || (g_made = EidOf(made)) == 0) return;
        Fact("host: the guest's press made the host's snowman (eid %u, size %.2f)", g_made, SizeOf(made));
        Send(s, kMade, g_made);
        return HGo(H::MadeSeen);
    }
    case H::MadeSeen:
        if (!done) return;
        g_ballActor = SpawnBall(-350.f, kBigSize);
        if (!g_ballActor) return HostInvalid("no second snowball was born");
        E::StopActorSimulating(g_ballActor);   // it stays where it is: only the guest's hit may grow the snowman
        return HGo(H::BigBorn);
    case H::BigBorn:
        if ((g_ball = EidOf(g_ballActor)) == 0 || in < 1500) return;
        if (!RollTo(Ball(g_ball), kBigSize) || StageOf(Man(g_made)) != 0) return HostInvalid("the second snowball could not be set");
        Send(s, kBig, g_ball);
        return HGo(H::Grown);
    case H::Grown:
        if (Ball(g_ball) || StageOf(Man(g_made)) != 1) return;
        Fact("host: the guest's snowball grew the host's snowman to stage 1");
        Send(s, kGrown, g_made);
        return HGo(H::GrownSeen);
    case H::GrownSeen:
        if (!done) return;
        Send(s, kDeck, g_first);
        return HGo(H::Decked);
    case H::Decked:
        if (!Has(first, L"has_buttons")) return;
        Fact("host: the guest's rock is the host's snowman's buttons");
        Send(s, kDecked, g_first);
        return HGo(H::DeckedSeen);
    case H::DeckedSeen:
        if (!done) return;
        Send(s, kSwap, g_first);
        return HGo(H::Swapped);
    case H::Swapped:
        if (!Has(first, L"has_face")) return;
        Fact("host: the rock the guest put away before the answer is the host's snowman's face");
        Send(s, kSwapped, g_first);
        return HGo(H::SwappedSeen);
    case H::SwappedSeen:
        if (!done) return;
        Send(s, kBreak, g_first);
        return HGo(H::Broken);
    case H::Broken:
        if (first) return;
        Fact("host: the guest's own blow broke the host's snowman");
        Send(s, kBroken, g_first);
        return HGo(H::BrokenSeen);
    case H::BrokenSeen:
        if (!done) return;
        g_ballActor = SpawnBall(-200.f, kHostSize);
        if (!g_ballActor) return HostInvalid("no third snowball was born");
        return HGo(H::HugeBorn);
    case H::HugeBorn:
        if ((g_ball = EidOf(g_ballActor)) == 0 || in < 1500) return;
        if (!RollTo(Ball(g_ball), kHostSize)) return HostInvalid("the host's third snowball did not roll");
        Send(s, kHuge, g_ball);
        return HGo(H::HugeRolled);
    case H::HugeRolled: {
        if (!done) return;
        // The guest's report came before its word, on the one ordered stream.
        const float size = SizeOf(Ball(g_ball));
        if (!(size > kHostSize + 0.05f) || size > kClampedMax)
            return Finish(RV::Outcome::Fail, "the guest said its snowball was %.1f and the host's is %.2f, from %.2f%s", kHostSize * 10.f,
                          size, kHostSize, g_kept ? "; and the guest kept the rock the snowman took" : "");
        if (g_kept) return Finish(RV::Outcome::Fail, "the guest kept the rock the snowman took");
        Finish(RV::Outcome::Pass, "the look at a join, the rolls, the make, the growth, both decorations, the break and the clamped report "
                                  "are one on both sides");
        return;
    }
    }
}

// ---- the guest ----

uint8_t g_step = 0;           // the host's word being answered, 0 for none
int g_part = 0;               // how far in it
uint64_t g_stepAt = 0, g_partAt = 0;
uint32_t g_arg = 0, g_asked0 = 0, g_granted0 = 0, g_refused0 = 0;

void Part(int p) {
    g_part = p;
    g_partAt = Now();
}
void Answer(N::Session& s, uint8_t word) {
    Send(s, word, g_step);
    g_step = 0;
}
void Fail(N::Session& s, const char* why) {
    UE_LOGW("[SNOWMAN-DRILL] guest: step %u FAIL -- %s", static_cast<unsigned>(g_step), why);
    Answer(s, kFail);
    g_over = true;
}
void Missed(N::Session& s, const char* why) {
    UE_LOGW("[SNOWMAN-DRILL] guest: step %u not measured -- %s", static_cast<unsigned>(g_step), why);
    Answer(s, kMissed);
    g_over = true;
}

void LookStep(N::Session& s) {
    void* const man = Man(g_arg);
    if (!man || coop::world_load_episode::InReconcileWindow()) return;
    const int n = LiveSnowmen();
    Fact("guest: %d snowmen here; the host's shows stage %d, hat %d", n, StageOf(man), Has(man, L"has_hat") ? 1 : 0);
    if (n != 1) return Fail(s, "the save's copy of the host's snowman stands beside the host's");
    if (StageOf(man) != 2 || !Has(man, L"has_hat")) return Fail(s, "the host's snowman does not look as the host's does");
    Answer(s, kDone);
}

void SizeStep(N::Session& s, float to) {
    using C = SY::dev::Count;
    void* const ball = Ball(g_arg);
    if (!ball) return;
    if (g_part == 0) {
        if (!IsSize(ball, kHostSize)) {
            Fact("guest: the snowball is %.2f here, %.2f on the host", SizeOf(ball), kHostSize);
            return Fail(s, "the snowball's copy did not take the size the host's roll gave it");
        }
        g_granted0 = SY::dev::CountOf(C::Granted);
        g_refused0 = SY::dev::CountOf(C::Refused);
        if (!SY::Claim(ball, N::PropSyncReason::BodyPush)) return Missed(s, "the push claim of the snowball was not sent");
        return Part(1);
    }
    if (SY::dev::CountOf(C::Refused) > g_refused0) return Missed(s, "the host refused the push claim of the snowball");
    if (SY::dev::CountOf(C::Granted) == g_granted0) {
        SY::Claim(ball, N::PropSyncReason::BodyPush);   // the push goes on until its answer
        return;
    }
    if (!RollTo(ball, to)) return Missed(s, "the guest's snowball did not roll");
    if (!IsSize(ball, to)) return Fail(s, "the guest moves the snowball and its roll did not grow it");
    Answer(s, kDone);
}

void PressStep(N::Session& s, void* me) {
    void* const ball = Ball(g_arg);
    if (!ball) return;
    // The push's episode is over once the snowball rests; a press waits for it, as a player's would.
    if (g_part == 0 && Now() - g_partAt < 3000) return;
    g_asked0 = Asked();
    FVector at{};
    E::TryGetActorLocation(ball, at);
    if (!ue_wrap::prop_use::CallActionOptionIndex(ball, me, nullptr, at, 4, nullptr)) return Missed(s, "the press of the snowball did not run");
    if (Asked() == g_asked0) return Fail(s, "the guest's press of the snowball was not asked of the host");
    g_step = 0;   // the host's own snowman is the answer
}

void MadeStep(N::Session& s) {
    const int n = LiveSnowmen();
    if (n > 2) return Fail(s, "the guest has a snowman of its own beside the host's");
    if (!Man(g_arg) || n != 2) return;
    Fact("guest: the made snowman is here, size %.2f", SizeOf(Man(g_arg)));
    g_made = g_arg;
    Answer(s, kDone);
}

void BigStep(N::Session& s) {
    void* const ball = Ball(g_arg);
    void* const man = Man(g_made);
    if (!ball || !man) return;
    if (!IsSize(ball, kBigSize)) return Fail(s, "the second snowball's copy did not take the host's size");
    g_asked0 = Asked();
    if (!RunHit(man, kManHit, ball)) return Missed(s, "the snowball's hit of the snowman did not run");
    if (Asked() == g_asked0) return Fail(s, "the guest's growth of the snowman was not asked of the host");
    g_step = 0;
}

void DeckStep(N::Session& s, void* me) {
    void* const man = Man(g_arg);
    if (!man) return;
    if (g_part == 0) {
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"rock", L"prop_C")) return Missed(s, "the rock was not taken in hand");
        return Part(1);
    }
    if (!coop::hand_item::LocalHandActor() || Now() - g_partAt < 1000) return;
    g_asked0 = Asked();
    if (!UseHeldOn(me, man)) return Missed(s, "the rock's use on the snowman did not run");
    if (Asked() == g_asked0) return Fail(s, "the guest's decoration was not asked of the host");
    g_step = 0;
}

void DeckedStep(N::Session& s) {
    if (!Has(Man(g_arg), L"has_buttons")) return Fail(s, "the guest's copy did not take its buttons");
    if (coop::hand_item::LocalHandActor()) return;   // the host's answer, just behind, ends the rock in the hand
    Fact("guest: the buttons are on and the rock is out of the hand");
    Answer(s, kDone);
}

// A rock used on the snowman and put in the pocket before the host's answer takes effect: the answer is held until the pocket
// has the rock, so no race decides which came first.
void SwapStep(N::Session& s, void* me) {
    void* const man = Man(g_arg);
    if (!man) return;
    if (g_part == 0) {
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"rock", L"prop_C", nullptr, kSwapKey)) return Missed(s, "the rock was not taken in hand");
        return Part(1);
    }
    void* const hand = coop::hand_item::LocalHandActor();
    if (g_part == 1) {
        if (!hand || Now() - g_partAt < 1000) return;
        coop::prop_act_snowman::dev::HoldAnswer();
        g_asked0 = Asked();
        if (!UseHeldOn(me, man)) return Missed(s, "the rock's use on the snowman did not run");
        if (Asked() == g_asked0) return Fail(s, "the guest's decoration was not asked of the host");
        return Part(2);
    }
    if (!coop::prop_act_snowman::dev::AnswerHeld()) return;
    // The game's pocket verb takes a prop that is frozen or simulating, and the hand's own copy is neither (it is attached,
    // its collision off), so it is marked frozen for this press; the hand is then emptied, as a put-away leaves it.
    uint8_t mask = 0;
    uint8_t* const frozen = hand ? BoolAt(hand, L"frozen", mask) : nullptr;
    if (!frozen) return Missed(s, "the rock was not in the hand at its answer");
    *frozen = static_cast<uint8_t>(*frozen | mask);
    bool taken = false;
    if (!E::CallPutObjectInventory2(me, hand, true, taken) || !taken || InPocket(kSwapKey) != 1)
        return Missed(s, "the rock did not go to the pocket before the answer");
    if (!coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr)) return Missed(s, "the hand did not empty after the pocket");
    coop::prop_act_snowman::dev::ReleaseAnswer();
    g_step = 0;
}

void SwappedStep(N::Session& s) {
    if (coop::prop_act_request::dev::PendingId() != 0) return;   // the host's answer ends the asked rock
    if (!Has(Man(g_arg), L"has_face")) return Fail(s, "the guest's copy did not take its face");
    const int pocket = InPocket(kSwapKey);
    if (pocket < 0) return Missed(s, "the pocket did not read");
    void* const hand = coop::hand_item::LocalHandActor();
    if (pocket == 1 || (hand && ue_wrap::prop::GetKeyString(hand) == kSwapKey)) {
        if (!coop::config::ResolveFlag(coop::config_registry::rows::snowman_spent_kept))
            return Fail(s, "the rock the snowman took is still the guest's");
        // This leg's own red says its FAIL here and lets the legs after it run.
        UE_LOGW("[SNOWMAN-DRILL] guest: step %u FAIL -- the rock the snowman took is still the guest's",
                static_cast<unsigned>(g_step));
        return Answer(s, kKept);
    }
    Fact("guest: the face is on and the rock put away before the answer is gone");
    Answer(s, kDone);
}

void BreakStep(N::Session& s, void* me) {
    void* const man = Man(g_arg);
    if (g_part == 0) {
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        if (!man || !host || !host->GetActor()) return;
        g_asked0 = Asked();
        if (!Strike(man, host->GetActor())) return Missed(s, "the host's blow on the copy did not run");
        return Part(1);
    }
    if (g_part == 1) {
        if (!man || Asked() != g_asked0) return Fail(s, "a blow that was not the guest's broke its copy");
        if (Now() - g_partAt < kBlowMs) return;
        if (!Strike(man, me)) return Missed(s, "the guest's blow did not run");
        return Part(2);
    }
    if (Asked() != g_asked0) {
        g_step = 0;
    } else if (!man) {
        Fail(s, "the guest's copy broke and the host was not asked");
    }
}

void GuestTick(N::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    uint8_t w = 0;
    uint32_t arg = 0;
    if (g_step == 0 && NextWord(w, arg)) {
        g_step = w;
        g_arg = arg;
        g_stepAt = Now();
        Part(0);
    }
    if (g_step == 0) return;
    if (Now() - g_stepAt > kBoundMs - 10000) return Missed(s, "it never ended");
    switch (g_step) {
    case kLook:   return LookStep(s);
    case kSize:   return SizeStep(s, kGuestSize);
    case kHuge:   return SizeStep(s, kHostSize * 10.f);
    case kPress:  return PressStep(s, me);
    case kMade:   return MadeStep(s);
    case kBig:    return BigStep(s);
    case kGrown:
        if (StageOf(Man(g_arg)) != 1) return Fail(s, "the guest's copy did not grow with the host's snowman");
        return Answer(s, kDone);
    case kDeck:   return DeckStep(s, me);
    case kDecked: return DeckedStep(s);
    case kSwap:   return SwapStep(s, me);
    case kSwapped: return SwappedStep(s);
    case kBreak:  return BreakStep(s, me);
    case kBroken:
        if (!Man(g_arg) && LiveSnowmen() == 1) Answer(s, kDone);
        return;
    default:
        g_step = 0;
        return;
    }
}

}  // namespace

void Tick(N::Session* session) {
    if (!Enabled() || !session || !session->running() || g_over) return;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_base = DM::Count(DM::Tag::kSnowman);
        g_read = 0;
        g_hAt = Now();
    }
    if (session->role() == N::Role::Host) HostTick(*session);
    else if (session->connected()) GuestTick(*session);
}

void OnDisconnect() {
    if (!Enabled()) return;
    g_step = 0;
}

}  // namespace coop::dev::snowman_drill
