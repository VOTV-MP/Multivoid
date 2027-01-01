// coop/building/roll_act.cpp -- the watches, the two families and the host's half of coop/building/roll_act.
//
// The host runs the game's own acts on its copy: a lay spawns the roll's own rugClass or posterClass with the properties
// the game's placeOnGround, placeFromHand and put set, and ends the roll; a take-up is the piece's own action 7 by the
// sender's puppet. A candle and a faucet go the same way with a spawn of their own (coop/building/laid_candle, laid_faucet).
// A lay at a place is taken only for a roll this sender dropped just now, once, and only where something stands to carry the piece. Every refusal writes its reason to this log; the reply carries the engine's codes alone.

#include "roll_act_detail.h"

#include "coop/building/laid_candle.h"
#include "coop/building/laid_faucet.h"
#include "coop/building/roll_act.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_record_awaits.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace coop::roll_act {
namespace {

namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace PF = coop::prop_act_families;
namespace TR = ue_wrap::trace;
using coop::prop_act_host::Tally;
using detail::IsA;

constexpr uint8_t kActionTake = 7;
constexpr uint64_t kMarkMs = 15000;         // a dropped roll may be laid this long after its birth
constexpr uint64_t kRecordWaitMs = 5000;    // the judge waits this long for the roll's record: an answer before the
                                            // guest's ask expires, and the record rides right behind its drop
constexpr float kFloorRadiusUU = 10.f;      // the game's placeOnGround: this sphere, from 1 above the roll to 50 below
constexpr float kFloorAboveUU = 1.f;
constexpr float kFloorBelowUU = 50.f;
constexpr float kSurfaceRadiusUU = 15.f;    // a place with nothing this near is in mid-air
constexpr float kRugTiltMaxDeg = 1.f;       // the rug's preview is level

// A roll `slot` dropped, born here, which one LayAt of that sender may name.
struct Mark {
    uint8_t slot = 0;
    ue_wrap::CachedObjRef roll;
    uint64_t untilMs = 0;
};
std::vector<Mark> g_marks;

struct SlotState {
    bool waiting = false;        // a request of this sender's waits for its roll's record
    uint16_t waitId = 0;
    uint64_t waitSinceMs = 0;
    FloorPlace place;            // where the judged lay goes, for the apply
    uint8_t model = 0;           // a judged candle's model
};
SlotState g_slot[N::kMaxPeers];

// The one place where a later right of the host's is asked.
bool MayBuild(uint8_t) { return true; }

void PruneMarks() {
    const uint64_t now = N::NowMs();
    g_marks.erase(std::remove_if(g_marks.begin(), g_marks.end(),
                                 [&](const Mark& m) { return now >= m.untilMs || !m.roll.Alive(); }),
                  g_marks.end());
}

bool Marked(uint8_t slot, void* roll) {
    PruneMarks();
    return std::any_of(g_marks.begin(), g_marks.end(), [&](const Mark& m) { return m.slot == slot && m.roll.Is(roll); });
}

void SpendMark(uint8_t slot, void* roll) {
    if (!roll || dev::RedIs(dev::Red::MarkKept)) return;
    g_marks.erase(std::remove_if(g_marks.begin(), g_marks.end(),
                                 [&](const Mark& m) { return m.slot == slot && m.roll.Is(roll); }),
                  g_marks.end());
}

void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource source, const std::wstring&, const std::wstring&, void* actor) {
    if (source != coop::prop_drop_intent::BirthSource::DropIntent) return;
    const PF::Family* const roll = PF::Find(static_cast<uint8_t>(N::PropActFamily::Roll));
    if (!roll || !PF::InStateClasses(*roll, actor)) return;
    PruneMarks();
    Mark m;
    m.slot = slot;
    m.roll.Set(actor);
    m.untilMs = N::NowMs() + kMarkMs;
    g_marks.push_back(m);
}

// ---- the place ----

// The six floats after a LayAt's op.
void PlaceOf(const PF::Verb& verb, ue_wrap::FVector& at, ue_wrap::FRotator& rot) {
    float f[6] = {};
    std::memcpy(f, verb + 1, sizeof(f));
    at = {f[0], f[1], f[2]};
    rot = {f[3], f[4], f[5]};
}

float Normalized(float deg) {
    deg = std::fmod(deg, 360.f);
    if (deg > 180.f) deg -= 360.f;
    if (deg <= -180.f) deg += 360.f;
    return deg;
}

bool Finite6(const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    return std::isfinite(at.X) && std::isfinite(at.Y) && std::isfinite(at.Z) && std::isfinite(rot.Pitch) &&
           std::isfinite(rot.Yaw) && std::isfinite(rot.Roll);
}

// The yaw of the sender's camera, as the pose stream carries it.
bool SenderYaw(uint8_t slot, float& yaw) {
    if (dev::RedIs(dev::Red::YawHost)) {
        yaw = E::GetCameraRotation().Yaw;
        return true;
    }
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    if (!rp || !rp->valid()) return false;
    yaw = rp->GetSyncedAimRotation().Yaw;
    return true;
}

// The floor under the roll as the game's placeOnGround finds it, over the static objects.
bool FloorUnder(void* roll, float yaw, FloorPlace& out) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(roll, at)) return false;
    const uint8_t kStatic[] = {0};
    TR::Hit hit{};
    if (!TR::SphereHitForObjects(roll, {at.X, at.Y, at.Z + kFloorAboveUU}, {at.X, at.Y, at.Z - kFloorBelowUU}, kFloorRadiusUU,
                                 kStatic, 1, nullptr, 0, &hit) ||
        !hit.blocked)
        return false;
    out.location = hit.point;
    out.rotation = {0.f, yaw, 0.f};
    return true;
}

// Whether something other than a player's body and the roll itself is at the place, by the channel of the player's own
// look; a sweep that starts inside a thing meets it.
bool MeetsSurface(void* roll, const ue_wrap::FVector& at) {
    void* bodies[N::kMaxPeers] = {};
    const int n = coop::players::Registry::Get().LiveBodies(bodies, static_cast<int>(N::kMaxPeers));
    TR::Hit hit{};
    return TR::SphereHitChannel(roll, at, {at.X, at.Y, at.Z + 1.f}, kSurfaceRadiusUU, 0, bodies, n, &hit) && hit.blocked;
}

// ---- the lay ----

struct Field {
    int32_t from = -1, to = -1;
    size_t bytes = 0;
};

// The host's lay: a piece of the roll's own class at `place`, with the properties the game's bodies set, read off the
// roll; then the roll ends. Null when it could not be laid, the roll left as it was.
void* LayPiece(void* roll, const FloorPlace& place) {
    const bool rug = IsA(roll, L"prop_rug_C");
    void* const rollCls = R::ClassOf(roll);
    const int32_t classOff = R::FindPropertyOffset(rollCls, rug ? L"rugClass" : L"posterClass");
    void* cls = nullptr;
    if (classOff >= 0) std::memcpy(&cls, static_cast<const uint8_t*>(roll) + classOff, sizeof(cls));
    if (!cls || !R::IsLive(cls)) {
        UE_LOGE("roll_act: HOST the roll's piece class did not read -- not laid");
        return nullptr;
    }
    Field fields[3];
    const wchar_t* const kRugFields[3] = {L"type", L"filename", L"name"};
    const wchar_t* const kPosterFields[3] = {L"type", L"filename", nullptr};
    const size_t kSizes[3] = {sizeof(int32_t), sizeof(R::FName), sizeof(R::FName)};
    for (int i = 0; i < 3; ++i) {
        const wchar_t* const name = (rug ? kRugFields : kPosterFields)[i];
        if (!name) continue;
        fields[i] = {R::FindPropertyOffset(rollCls, name), R::FindPropertyOffset(cls, name), kSizes[i]};
        if (fields[i].from < 0 || fields[i].to < 0) {
            UE_LOGE("roll_act: HOST the property `%ls` did not resolve on the roll or its piece -- not laid", name);
            return nullptr;
        }
    }
    int32_t customFrom = -1, customTo = -1;
    uint8_t fromMask = 0, toMask = 0;
    if (!rug && (!R::FindBoolProperty(rollCls, L"custom", customFrom, fromMask) || customFrom < 0 ||
                 !R::FindBoolProperty(cls, L"Custom", customTo, toMask) || customTo < 0)) {
        UE_LOGE("roll_act: HOST the poster's custom flag did not resolve -- not laid");
        return nullptr;
    }
    void* const piece = E::BeginDeferredSpawn(cls, place.location, place.rotation, 1);
    if (!piece) return nullptr;
    for (const Field& f : fields)
        if (f.bytes) std::memcpy(static_cast<uint8_t*>(piece) + f.to, static_cast<const uint8_t*>(roll) + f.from, f.bytes);
    if (!rug) {
        const bool custom = (static_cast<const uint8_t*>(roll)[customFrom] & fromMask) != 0;
        uint8_t& to = static_cast<uint8_t*>(piece)[customTo];
        to = custom ? static_cast<uint8_t>(to | toMask) : static_cast<uint8_t>(to & ~toMask);
    }
    if (!E::FinishDeferredSpawn(piece, place.location, place.rotation)) {
        UE_LOGE("roll_act: HOST the piece did not finish its spawn -- destroyed, the roll stays");
        E::DestroyActor(piece);
        return nullptr;
    }
    E::DestroyActor(roll);
    return piece;
}

// ---- the judges ----

// What keeps the host from laying at a place, or null.
const char* NoPlace(void* roll, const FloorPlace& place) {
    if (dev::RedIs(dev::Red::SurfaceOff)) return nullptr;
    if (IsA(roll, coop::laid_faucet::kItemClass))
        return coop::laid_faucet::Stands(roll, place.location) ? nullptr : "no earth with water under it at the place";
    const bool carried = IsA(roll, coop::laid_candle::kItemClass)
                             ? coop::laid_candle::Carried(roll, place.location, place.rotation)
                             : MeetsSurface(roll, place.location);
    return carried ? nullptr : "nothing at the place to lay it on";
}

// The piece laid and the roll ended. Null when it could not be laid, the roll left as it was.
void* LayOf(void* roll, const SlotState& s) {
    if (IsA(roll, coop::laid_faucet::kItemClass)) return coop::laid_faucet::Put(roll, s.place.location, s.place.rotation);
    if (IsA(roll, coop::laid_candle::kItemClass))
        return coop::laid_candle::Lay(roll, s.place.location, s.place.rotation, s.model);
    return LayPiece(roll, s.place);
}

std::optional<Tally> Refuse(uint8_t slot, const N::PropActRequestPayload& req, Tally why, const char* what) {
    UE_LOGW("roll_act: HOST slot %u's ask (family %u op %u) on eid %u refused: %s", static_cast<unsigned>(slot),
            static_cast<unsigned>(req.family), static_cast<unsigned>(static_cast<uint8_t>(req.verb[0])),
            static_cast<unsigned>(req.eid), what);
    ++detail::Counted().named;
    detail::Counted().why = what;
    return why;
}

bool ZeroFrom(const PF::Verb& verb, size_t from) {
    return std::all_of(verb + from, verb + N::kPropActVerbBytes, [](char c) { return c == 0; });
}

std::optional<Tally> JudgeRoll(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* roll) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    const bool candle = IsA(roll, coop::laid_candle::kItemClass);
    if ((op != kOpLayHere && op != kOpLayAt) || slot >= N::kMaxPeers ||
        !ZeroFrom(req.verb, op == kOpLayHere ? 1 : candle ? kLayCandleBytes : kLayAtBytes))
        return Refuse(slot, req, Tally::FitFamilyArg, "a malformed ask");
    const bool rug = IsA(roll, L"prop_rug_C");
    if (op == kOpLayHere && !rug) return Refuse(slot, req, Tally::FitFamilyRule, "only a rug is laid from the floor");
    if (!MayBuild(slot)) return Refuse(slot, req, Tally::FitFamilyRule, "the host does not let the sender build");
    if (IsA(roll, L"prop_rug_c_C") && !ue_wrap::votv_lib::CustomContent(roll, false))
        return Refuse(slot, req, Tally::FitFamilyRule, "Custom Content is off");
    FloorPlace place;
    if (op == kOpLayAt) {
        if (!dev::RedIs(dev::Red::OwnDropOff) && !Marked(slot, roll))
            return Refuse(slot, req, Tally::FitFamilyRule, "not a roll this sender has just dropped");
        PlaceOf(req.verb, place.location, place.rotation);
        if (!Finite6(place.location, place.rotation)) return Refuse(slot, req, Tally::FitFamilyArg, "a place that is not finite");
        place.rotation = {Normalized(place.rotation.Pitch), Normalized(place.rotation.Yaw), Normalized(place.rotation.Roll)};
        if (rug || IsA(roll, coop::laid_faucet::kItemClass)) {
            if (std::fabs(place.rotation.Pitch) > kRugTiltMaxDeg || std::fabs(place.rotation.Roll) > kRugTiltMaxDeg)
                return Refuse(slot, req, Tally::FitFamilyArg, "a tilted rug or faucet");
            place.rotation = {0.f, place.rotation.Yaw, 0.f};
        }
    }
    const uint8_t model = candle ? static_cast<uint8_t>(req.verb[kLayAtBytes]) : 0;
    if (model >= coop::laid_candle::kModels) return Refuse(slot, req, Tally::FitFamilyArg, "a candle model the game has not");
    // The record the sender's drop owes comes first, or the piece would show the class's default picture.
    SlotState& s = g_slot[slot];
    if (!dev::RedIs(dev::Red::WaitOff) && coop::prop_record_awaits::StillAwaited(ue_wrap::prop::GetInteractableKeyString(roll))) {
        const uint64_t now = N::NowMs();
        if (!s.waiting || s.waitId != req.id) {
            s.waiting = true;
            s.waitId = req.id;
            s.waitSinceMs = now;
        }
        if (now - s.waitSinceMs < kRecordWaitMs) return Tally::FitFamilyWait;
        s.waiting = false;
        return Refuse(slot, req, Tally::FitFamilyUnread, "the roll's record never landed");
    }
    s.waiting = false;
    if (op == kOpLayAt) {
        if (const char* const why = NoPlace(roll, place)) return Refuse(slot, req, Tally::FitFamilyRule, why);
    } else {
        float yaw = 0.f;
        if (!SenderYaw(slot, yaw) || !FloorUnder(roll, yaw, place))
            return Refuse(slot, req, Tally::FitFamilyRule, "no floor under the roll");
    }
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Roll), slot)) return Tally::FitFamilyBudget;
    s.place = place;
    s.model = model;
    return std::nullopt;
}

std::optional<Tally> JudgePiece(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void*) {
    if (static_cast<uint8_t>(req.verb[0]) != kOpTake || !ZeroFrom(req.verb, 1))
        return Refuse(slot, req, Tally::FitFamilyArg, "a malformed ask");
    if (!MayBuild(slot)) return Refuse(slot, req, Tally::FitFamilyRule, "the host does not let the sender build");
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Piece), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// A LayAt decided, accepted or refused, spends the sender's mark on the roll it names.
bool ApplyRoll(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* roll) {
    if (static_cast<uint8_t>(req.verb[0]) == kOpLayAt) SpendMark(slot, roll);
    if (slot >= N::kMaxPeers) return false;
    if (!LayOf(roll, g_slot[slot])) return false;
    ++detail::Counted().lays;
    UE_LOGI("roll_act: HOST slot %u's roll, eid %u, laid", static_cast<unsigned>(slot), static_cast<unsigned>(req.eid));
    return true;
}

void OnRefused(uint8_t slot, const N::PropActRequestPayload& req, uint8_t reason) {
    if (reason < N::kPropActReasons) ++detail::Counted().refused[reason];
    if (req.family == static_cast<uint8_t>(N::PropActFamily::Roll) && static_cast<uint8_t>(req.verb[0]) == kOpLayAt)
        SpendMark(slot, EL::LivePropActor(req.eid));
    UE_LOGW("roll_act: HOST slot %u's ask (family %u) on eid %u answered refused, reason %u", static_cast<unsigned>(slot),
            static_cast<unsigned>(req.family), static_cast<unsigned>(req.eid), static_cast<unsigned>(reason));
}

// The piece's own action 7 by the sender's puppet: a rug's roll and a faucet's item are born where the piece was; a poster's
// and a candle's item goes into the puppet's grip, which the host lets go before the item is told to the sender's hand.
bool ApplyPiece(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* piece) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{};
    if (!puppet || !E::TryGetActorLocation(piece, at)) return false;
    const bool gripped = IsA(piece, L"poster_C") || IsA(piece, coop::laid_candle::kPieceClass);
    E::MainPlayerGrabState before{};
    if (gripped && !E::ReadMainPlayerGrabState(puppet, before)) return false;
    if (!ue_wrap::prop_use::CallActionOptionIndex(piece, puppet, nullptr, at, kActionTake, nullptr)) return false;
    if (R::IsLive(piece)) {
        UE_LOGW("roll_act: HOST slot %u's take-up of eid %u left the piece in place", static_cast<unsigned>(slot),
                static_cast<unsigned>(req.eid));
        return false;
    }
    if (gripped) {
        E::MainPlayerGrabState after{};
        void* const roll = E::ReadMainPlayerGrabState(puppet, after) && after.grabbingActor != before.grabbingActor
                               ? after.grabbingActor : nullptr;
        if (roll && R::IsLive(roll)) {
            E::ReleaseMainPlayerGrabIfHolding(puppet, roll);
            coop::hand_give::Give(slot, roll);
        } else {
            UE_LOGW("roll_act: HOST slot %u's take-up gave the puppet no item to hand on", static_cast<unsigned>(slot));
        }
    }
    ++detail::Counted().takes;
    UE_LOGI("roll_act: HOST slot %u's take-up of eid %u ran", static_cast<unsigned>(slot), static_cast<unsigned>(req.eid));
    return true;
}

// The reach of a lay at a place is judged on the place, never on where the roll rolled to.
bool ReachPoint(const PF::Verb& verb, ue_wrap::FVector& out) {
    if (static_cast<uint8_t>(verb[0]) != kOpLayAt || dev::RedIs(dev::Red::ReachActor)) return false;
    ue_wrap::FRotator rot{};
    PlaceOf(verb, out, rot);
    return true;
}

void OnPeerGone(uint8_t slot) {
    if (slot >= N::kMaxPeers) return;
    g_marks.erase(std::remove_if(g_marks.begin(), g_marks.end(), [&](const Mark& m) { return m.slot == slot; }), g_marks.end());
    g_slot[slot] = SlotState{};
}

void OnDisconnect() {
    g_marks.clear();
    for (SlotState& s : g_slot) s = SlotState{};
    detail::ForgetLay();
}

void Install() { coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth); }

// ---- the watches and the registry's entries ----

UE_FACT_FN(kRowRollAction, "roll_act", L"prop_rug_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowPlaceHand, "roll_act", L"prop_rug_C", L"placeFromHand", Declared);
UE_FACT_FN(kRowPlaceGround, "roll_act", L"prop_rug_C", L"placeOnGround", Declared);
UE_FACT_FN(kRowPosterPut, "roll_act", L"prop_poster_C", L"put", Declared);
UE_FACT_FN(kRowRugAction, "roll_act", L"rug_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowPosterAction, "roll_act", L"poster_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowCandleUse, "roll_act", L"prop_candle_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowCandleAction, "roll_act", L"candle_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowFaucetUse, "roll_act", L"prop_faucet_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowFaucetAction, "roll_act", L"faucet_C", L"actionOptionIndex", Declared);
constexpr int kTagRollAction = 0x524F4C01, kTagPlaceHand = 0x524F4C02, kTagPlaceGround = 0x524F4C03,   // "ROL" 1..8, 0A, 0B
              kTagPosterPut = 0x524F4C04, kTagRugAction = 0x524F4C05, kTagPosterAction = 0x524F4C06,
              kTagCandleUse = 0x524F4C07, kTagCandleAction = 0x524F4C08, kTagFaucetUse = 0x524F4C0A,
              kTagFaucetAction = 0x524F4C0B;
constexpr const char* kDeadLay = "a guest's lay of a rug, a poster, a candle or a faucet runs on its own copy alone, unasked";
constexpr const char* kDeadTake = "a guest's take-up and picker of a laid piece run on its own copy alone, unasked";

const PF::WatchDef kRollWatches[] = {
    {kRowRollAction, kTagRollAction, &detail::OnRollActionPre, "rug roll laid", kDeadLay},
    {kRowPlaceHand, kTagPlaceHand, &detail::OnHandUsePre, "rug laid from the hand", kDeadLay},
    {kRowPlaceGround, kTagPlaceGround, &detail::OnPlaceGroundPre, "rug laid on the ground", kDeadLay},
    {kRowPosterPut, kTagPosterPut, &detail::OnHandUsePre, "poster put up", kDeadLay},
    {kRowCandleUse, kTagCandleUse, &detail::OnHandUsePre, "candle laid from the hand", kDeadLay},
    {kRowFaucetUse, kTagFaucetUse, &detail::OnHandUsePre, "faucet put from the hand", kDeadLay}};
const PF::WatchDef kPieceWatches[] = {
    {kRowRugAction, kTagRugAction, &detail::OnPieceActionPre, "rug taken up", kDeadTake},
    {kRowPosterAction, kTagPosterAction, &detail::OnPieceActionPre, "poster taken down", kDeadTake},
    {kRowCandleAction, kTagCandleAction, &detail::OnPieceActionPre, "candle taken up", kDeadTake},
    {kRowFaucetAction, kTagFaucetAction, &detail::OnPieceActionPre, "faucet taken up", kDeadTake}};
constexpr const wchar_t* kRollClasses[] = {L"prop_rug_C", L"prop_poster_C", coop::laid_candle::kItemClass,
                                           coop::laid_faucet::kItemClass, nullptr};
constexpr const wchar_t* kPieceClasses[] = {L"rug_C", L"poster_C", coop::laid_candle::kPieceClass,
                                            coop::laid_faucet::kPieceClass, nullptr};

const PF::Family kRollFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Roll),
    .name = "roll",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kRollWatches,
    .watchCount = sizeof(kRollWatches) / sizeof(kRollWatches[0]),
    .judge = &JudgeRoll,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyRoll,
    .targetClasses = kRollClasses,
    .onReply = &detail::OnRollReply,
    .install = &Install,
    .reachPoint = &ReachPoint,
    .onRefused = &OnRefused,
};
const PF::Family kPieceFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Piece),
    .name = "piece",
    .target = EL::ElementType::Building,
    .apply = PF::Apply::HostRun,
    .watches = kPieceWatches,
    .watchCount = sizeof(kPieceWatches) / sizeof(kPieceWatches[0]),
    .judge = &JudgePiece,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyPiece,
    .targetClasses = kPieceClasses,
    .onRefused = &OnRefused,
};
const PF::Registrar kRegisterRoll(kRollFamily);
const PF::Registrar kRegisterPiece(kPieceFamily);

}  // namespace

bool IsRugRoll(void* actor) { return IsA(actor, L"prop_rug_C"); }

const char* JudgeFloorLay(uint8_t slot, void* actor, FloorPlace& out, bool& noRight) {
    noRight = !MayBuild(slot);
    if (noRight) return "the host does not let the sender build";
    if (IsA(actor, L"prop_rug_c_C") && !ue_wrap::votv_lib::CustomContent(actor, false)) return "Custom Content is off";
    float yaw = 0.f;
    if (!SenderYaw(slot, yaw) || !FloorUnder(actor, yaw, out)) return "no floor under the rug roll";
    return nullptr;
}

bool LayFloor(void* roll, const FloorPlace& place) {
    if (!LayPiece(roll, place)) return false;
    ++detail::Counted().lays;
    return true;
}

}  // namespace coop::roll_act
