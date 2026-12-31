// coop/world/rod_strike.cpp -- see coop/world/rod_strike.h.

#include "coop/world/rod_strike.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's red arms
#include "coop/interactables/atv_sync.h"  // ActorSeatedBy
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/peer_lag.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_judge.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/world/weather_lightning.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <string>
#include <utility>

namespace coop::rod_strike {
namespace {

namespace HI = coop::hand_item;
namespace HJ = coop::hit_judge;
namespace LAG = coop::net::peer_lag;
namespace N  = coop::net;
namespace PL = coop::players;
namespace SG = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowRodUse, "rod_strike", L"prop_lightningRod_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowStrikeBeginPlay, "rod_strike", L"lightningStrike_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagRodUse = 0x524F4431;  // 'ROD1'
constexpr int kTagStrike = 0x524F4432;
constexpr const wchar_t* kRodCls = L"prop_lightningRod_C";

constexpr N::IntentBudget kBudget{4.0f, 2.0f};  // four strikes at once, then two a second
constexpr size_t kMaxPending = 8;

constexpr float kLineCm = 1000000.f;     // the rod's own line: 10 km
constexpr float kStrikeOffCm = 25.f;     // the rod bears its strike this far off the surface it hit, along the normal
constexpr float kCameraReachCm = 400.f;  // a standing or seated camera from the puppet: a hosted shot row's own reach

N::Session* g_session = nullptr;
bool g_installed = false;
void* g_rodInUse = nullptr;  // CLIENT: the rod whose use body runs now
FVector g_useOrigin{};       // CLIENT: the camera as that body began, its place
FVector g_useDir{};          // and its unit forward
coop::roster_ledger::PerSlotState<N::IntentQueue<N::RodStrikeAskPayload>> g_queues;
N::RefusalTally g_tally{"rod_strike"};
dev::Counts g_counts;

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

bool Red(const char* arm) {
    static const std::string set = coop::config::ResolveEnum(::coop::config_registry::rows::rod_strike_red);
    return set == arm;
}

// ---- GUEST ----

ue_wrap::FVector Forward(const ue_wrap::FRotator& r) {
    constexpr float kDegToRad = 3.14159265358979f / 180.f;
    const float cp = std::cos(r.Pitch * kDegToRad);
    return {cp * std::cos(r.Yaw * kDegToRad), cp * std::sin(r.Yaw * kDegToRad), std::sin(r.Pitch * kDegToRad)};
}

// A player on another map strikes that map, which is its own machine's alone.
SG::Verdict OnRodUsePre(const SG::Call& c) {
    bool ask = Is(N::Role::Client) && !coop::level_visit::Visiting() && !Red("ask_off") && HI::IsLocalHandViewActor(c.object);
    if (ask) {
        ue_wrap::FRotator rot{};
        ask = ue_wrap::engine::TryGetCameraActorPose(g_useOrigin, rot);
        if (ask) g_useDir = Forward(rot);
        else UE_LOGW("rod_strike: CLIENT the camera did not read -- the host is not asked");
    }
    g_rodInUse = ask ? c.object : nullptr;
    return SG::Verdict::Run;
}

void OnRodUsePost(const SG::Call&) { g_rodInUse = nullptr; }

// The rod's strike, borne inside its use body: the line it ran met something, so the host is asked to run it too.
void OnStrikePost(const SG::Call&) {
    if (!g_rodInUse || !Is(N::Role::Client)) return;
    // The hold goes ahead of the ask on the one ordered lane, for a rod taken up and used within one tick.
    HI::AnnounceHeldNow(*g_session, PL::Registry::Get().Local(), g_rodInUse);
    const N::RodStrikeAskPayload p{{g_useOrigin.X, g_useOrigin.Y, g_useOrigin.Z}, {g_useDir.X, g_useDir.Y, g_useDir.Z}};
    if (!g_session->SendReliable(N::ReliableKind::RodStrikeAsk, &p, sizeof(p))) {
        UE_LOGW("rod_strike: CLIENT the ask was not sent");
        return;
    }
    ++g_counts.asked;
    UE_LOGI("rod_strike: CLIENT asked the host for its rod's strike from (%.0f, %.0f, %.0f) along (%.2f, %.2f, %.2f)",
            g_useOrigin.X, g_useOrigin.Y, g_useOrigin.Z, g_useDir.X, g_useDir.Y, g_useDir.Z);
}

// ---- HOST ----

void Refuse(uint8_t slot, const char* why) {
    ++g_counts.refused;
    g_tally.Note(slot, why, N::RefusalTally::Clock::now());
}

// The origin finite and in bounds, the direction a unit one. Written so that a NaN fails.
bool Sane(const N::RodStrikeAskPayload& p) {
    float len2 = 0.f;
    for (int i = 0; i < 3; ++i) {
        if (!(std::fabs(p.origin[i]) <= N::kMaxCoord) || !std::isfinite(p.dir[i])) return false;
        len2 += p.dir[i] * p.dir[i];
    }
    const float len = std::sqrt(len2);
    return len >= 0.99f && len <= 1.01f;
}

// Why the line is not the sender's to name, or null: held to its puppet as a hosted shot's is (coop/shots/shot_judge).
const char* CheckLine(uint8_t slot, const N::RodStrikeAskPayload& p) {
    coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(slot);
    FVector at{}, eye{};
    if (!rp || !rp->valid() || !rp->HasPose() || !rp->TryGetLocation(at) || !rp->TryGetEyePosition(eye)) return "no puppet";
    if (!(eye.Z >= coop::level_visit::kVisitFloorZ)) return "the sender is on another map";
    const float speed = coop::atv_sync::ActorSeatedBy(slot) ? LAG::kMaxCarSpeedCmS : LAG::kMaxPlayerSpeedCmS;
    const float rtt = LAG::BoundedRttMs(g_session->rttMsForSlot(slot));
    if (!(LAG::Dist(at, p.origin) <= LAG::Slack(speed, rtt, kCameraReachCm))) return "origin out of reach";
    const FVector origin{p.origin[0], p.origin[1], p.origin[2]};
    const FVector ahead{origin.X + p.dir[0] * 1000.f, origin.Y + p.dir[1] * 1000.f, origin.Z + p.dir[2] * 1000.f};
    if (!(HJ::FacingCosine(rp->GetLatestAimDirection(), origin, ahead) >= HJ::kFacingCosine) && !Red("aim_off"))
        return "not where the sender looks";
    const char* why = nullptr;
    if (!HJ::StaticSight(slot, eye, origin, why)) return why;
    return nullptr;
}

void Strike(uint8_t slot, const N::RodStrikeAskPayload& p) {
    const char* why = nullptr;
    if (!HJ::SlotAlive(slot, why)) return Refuse(slot, why);
    ue_wrap::trace::Hit hit;
    if (!TraceLine(slot, {p.origin[0], p.origin[1], p.origin[2]}, {p.dir[0], p.dir[1], p.dir[2]}, hit))
        return Refuse(slot, "the line did not run");
    if (!hit.blocked) return Refuse(slot, "its line meets nothing");
    const FVector at{hit.point.X + hit.normal.X * kStrikeOffCm, hit.point.Y + hit.normal.Y * kStrikeOffCm,
                     hit.point.Z + hit.normal.Z * kStrikeOffCm};
    if (!coop::weather_lightning::StrikeFor(at, Red("echo") ? -1 : static_cast<int>(slot)))
        return Refuse(slot, "the strike could not be made");
    ++g_counts.made;
    UE_LOGI("rod_strike: HOST slot %u's rod struck at (%.0f, %.0f, %.0f)", static_cast<unsigned>(slot), at.X, at.Y, at.Z);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    g_installed = true;
    const bool use = SG::WatchName(kRowRodUse, kTagRodUse, &OnRodUsePre, &OnRodUsePost);
    const bool strike = SG::WatchName(kRowStrikeBeginPlay, kTagStrike, nullptr, &OnStrikePost);
    if (!use || !strike)
        UE_LOGE("rod_strike: a watch did not register (use=%d strike=%d) -- a guest's rod strikes on its machine alone",
                use ? 1 : 0, strike ? 1 : 0);
}

void Tick() {
    if (!Is(N::Role::Host)) return;
    for (int slot = 1; slot < N::kMaxPeers; ++slot) {
        g_queues[slot].Serve(kBudget, N::NowMs, [&](const N::RodStrikeAskPayload& p) {
            Strike(static_cast<uint8_t>(slot), p);
            return N::Served::Done;
        });
    }
    if (g_tally.Open()) g_tally.Flush(N::RefusalTally::Clock::now());
}

bool TraceLine(uint8_t slot, const FVector& origin, const FVector& dir, ue_wrap::trace::Hit& out) {
    const coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(slot);
    void* const puppet = rp ? rp->GetActor() : nullptr;
    if (!puppet) return false;
    void* ignore[2] = {puppet, nullptr};
    int32_t nIgnore = 1;
    if (void* const held = HI::MirrorActorForSlot(slot)) ignore[nIgnore++] = held;
    const uint8_t types[2] = {0, 1};  // WorldStatic, WorldDynamic
    const FVector end{origin.X + dir.X * kLineCm, origin.Y + dir.Y * kLineCm, origin.Z + dir.Z * kLineCm};
    return ue_wrap::trace::LineHitForObjects(puppet, origin, end, types, 2, ignore, nIgnore, &out);
}

void OnAsk(int senderSlot, const N::RodStrikeAskPayload& p) {
    if (!Is(N::Role::Host) || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    // Before anything is read: a flood must not pay the hand and eye reads per message.
    if (g_queues[senderSlot].size() >= kMaxPending) return Refuse(slot, "too many at once");
    if (!Sane(p)) return Refuse(slot, "not a place and a direction");
    if (!g_session->IsSlotWorldReady(slot)) return Refuse(slot, "the sender's world is not ready");
    // The hand is judged as the ask arrives, not as it is served: the hold it was sent from is ahead of it on the one
    // ordered lane, and may still wait for its own pacing.
    HI::ApplyOwedNow(*g_session, slot);
    if (!HI::HeldClassIsA(slot, kRodCls) && !Red("hand_off")) return Refuse(slot, "the sender holds no lightning rod");
    if (const char* const why = CheckLine(slot, p)) return Refuse(slot, why);
    if (Red("pace_off")) return Strike(slot, p);
    N::RodStrikeAskPayload q = p;
    g_queues[senderSlot].Push(std::move(q), kMaxPending);  // room was checked above
}

void OnDisconnect() {
    if (g_counts.asked || g_counts.made || g_counts.refused)
        UE_LOGI("rod_strike: session end -- asked %u, made %u, refused %u", g_counts.asked, g_counts.made, g_counts.refused);
    g_counts = dev::Counts{};
    g_rodInUse = nullptr;
    g_tally.Clear();
}

namespace dev {
Counts Read() { return g_counts; }
}  // namespace dev

}  // namespace coop::rod_strike
