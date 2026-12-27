// coop/dev/kerfur_colour_drill_strike.cpp -- see coop/dev/kerfur_colour_drill.h: the strike arm, both peers. The guest
// calls its copy's addDamage as its own swing does, the axe in its hand and its view on the kerfur; the host judges the
// intent as any hit (coop/player/hit_intent) and this judges what the answer did. An Omega has no health: a hit over 1
// ends it, and it drops its parts.

#include "kerfur_colour_drill_steps.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/creature_show_copy.h"  // Holds
#include "coop/dev/director/director.h"         // LookAt
#include "coop/dev/drill_hand.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_intent.h"
#include "coop/player/hit_judge.h"  // FacingCosine
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/weapon_catalog.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::kerfur_colour_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace S = coop::dev::kerfur_colour_drill::detail::steps;
using ue_wrap::CachedObjRef;
using ue_wrap::FVector;

constexpr const wchar_t* kAxe = L"axe";  // the hold slot's row and its class
constexpr const wchar_t* kAxeClass = L"prop_axe_C";
constexpr const wchar_t* kPropBase = L"prop_C";
constexpr float kStruckAboveCm = 40.f;  // above the kerfur's origin, where a swing's trace ends
constexpr float kAimedCosine = 0.9f;    // well inside the judge's own bound
constexpr float kPieceReachCm = 300.f;  // a piece from where its kerfur stood

bool StruckPoint(void* creature, FVector& out) {
    if (!creature || !E::TryGetActorLocation(creature, out)) return false;
    out.Z += kStruckAboveCm;
    return true;
}

// ---- host ----

CachedObjRef       g_omega;
uint32_t           g_eid = 0;
FVector            g_at{};       // where the kerfur stood at the blow
std::vector<void*> g_before;     // the props standing before it
bool               g_answered = false, g_applied = false;
const char*        g_why = nullptr;  // the judge's static refusal
size_t             g_count = 0;

void OnServed(uint32_t eid, bool served, const char* reason) {
    if (eid != g_eid || g_answered) return;
    g_answered = true;
    g_applied = served;
    g_why = reason;
}

// The props born since the blow where the kerfur stood, on no player.
std::vector<void*> Pieces() {
    std::vector<void*> out;
    for (void* prop : LiveOfKind(kPropBase)) {
        FVector at{};
        if (std::find(g_before.begin(), g_before.end(), prop) != g_before.end() || OnPlayer(prop)) continue;
        if (E::TryGetActorLocation(prop, at) && Apart(at, g_at) <= kPieceReachCm) out.push_back(prop);
    }
    return out;
}

void Finish() {
    Pass("a guest's one blow with an axe reached the host: its Omega ended and the %zu pieces it dropped stand on both "
         "peers", g_count);
}

bool PiecesNamed() {
    for (void* piece : Pieces()) {
        uint32_t eid = 0;
        if (!S::EidOf(piece, eid)) return false;
    }
    return true;
}

void TellPieces() {
    const std::vector<void*> pieces = Pieces();
    g_count = pieces.size();
    for (void* piece : pieces) {
        uint32_t eid = 0;
        if (!S::EidOf(piece, eid)) return Invalid("a piece lost its element id");
        Send(Word::kPiece, eid);
    }
    Send(Word::kBlown, g_eid);
    S::AwaitOk(Leg::Struck, &Finish);
}

void JudgeBlow() {
    coop::hit_intent::dev::SetServedObserver(nullptr);
    if (!g_applied) return Fail("the host refused the guest's hit: %s", g_why ? g_why : "no reason said");
    if (g_omega.Get()) return Fail("the host applied the guest's hit and its kerfur stands as before");
    if (Pieces().empty()) return Fail("the host's kerfur ended and dropped no piece");
    S::Until("the pieces' element ids", &PiecesNamed, &TellPieces);
}

bool Answered() { return g_answered; }

void Strike() {
    if (!E::TryGetActorLocation(g_omega.Get(), g_at)) return Invalid("the kerfur is gone before the hit");
    g_before = LiveOfKind(kPropBase);
    g_answered = false;
    coop::hit_intent::dev::SetServedObserver(&OnServed);
    Send(Word::kSwing);
    S::Until("the guest's hit at the host", &Answered, &JudgeBlow);
}

// The host holds the guest's axe and its aim on the point it will strike.
bool Aimed() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(S::kGuest);
    FVector eye{}, point{};
    return rp && rp->valid() && rp->HasPose() && rp->TryGetEyePosition(eye) && StruckPoint(g_omega.Get(), point) &&
           coop::hand_item::HeldItem(S::kGuest) == kAxe &&
           coop::hit_judge::FacingCosine(rp->GetLatestAimDirection(), eye, point) >= kAimedCosine;
}

// ---- guest ----

enum class Job { None, Aim, Swing, Blown };

Job                   g_job = Job::None;
uint32_t              g_kerfur = 0;
bool                  g_axe = false;
std::vector<uint32_t> g_pieces;

void GiveUp(Why why) {
    g_job = Job::None;
    Send(Word::kInvalid, static_cast<uint32_t>(why));
}

// The axe in the hand and the view on the copy, every tick until the swing; then the call the swing makes.
void AimAndSwing() {
    void* const copy = ObjectAt(g_kerfur);
    void* const me = Me();
    FVector point{};
    if (!copy || coop::creature_show_copy::Holds(g_kerfur) || !me || !StruckPoint(copy, point)) return;
    if (!g_axe) {
        if (!coop::dev::drill_hand::TakeIntoHandNow(kAxe, kAxeClass)) return GiveUp(Why::NoHand);
        g_axe = true;
    }
    E::SetControlRotation(E::GetController(me), coop::director::LookAt(E::GetCameraLocation(), point));
    if (g_job != Job::Swing) return;
    g_before = LiveOfKind(kPropBase);
    if (!E::TryGetActorLocation(copy, g_at)) return;
    ue_wrap::weapon_catalog::Swing swing;
    const uint32_t sent = coop::hit_intent::dev::SentCount();
    if (!ue_wrap::weapon_catalog::Lookup(kAxe, swing) || !swing.canSwing ||
        !ue_wrap::int_objects::InvokeAddDamage(copy, me, swing.maxDamage, point, FVector{}))
        return GiveUp(Why::NoDispatch);
    if (coop::hit_intent::dev::SentCount() == sent) return GiveUp(Why::NoHit);
    g_job = Job::None;
}

// Every piece stands here, the kerfur's copy is gone, and the copy's end made no piece of its own.
void Blown() {
    if (ObjectAt(g_kerfur)) return;
    for (uint32_t eid : g_pieces)
        if (!ObjectAt(eid)) return;
    g_job = Job::None;
    for (void* piece : Pieces()) {
        uint32_t eid = 0;
        if (!S::EidOf(piece, eid) || std::find(g_pieces.begin(), g_pieces.end(), eid) == g_pieces.end())
            return Fail("the guest has a piece at the kerfur's place that the host did not drop");
    }
    Send(Word::kOk, static_cast<uint32_t>(Leg::Struck));
}

}  // namespace

void StrikeBegin(void* omega) {
    g_omega.Set(omega);
    if (!S::EidOf(omega, g_eid)) return Invalid("the kerfur has no element id");
    ue_wrap::puppet::DisableMovementTick(omega);  // it stands where it is put
    if (!S::PutBesideGuest(omega)) return Invalid("the kerfur was not put beside the guest");
    Send(Word::kAim, g_eid);
    S::Until("the guest's axe in its hand and its eyes on the kerfur", &Aimed, &Strike);
}

bool StrikeWord(Word w, uint32_t value) {
    switch (w) {
    case Word::kAim:   g_job = Job::Aim; g_kerfur = value; g_axe = false; return true;
    case Word::kSwing: g_job = Job::Swing; return true;
    case Word::kPiece: g_pieces.push_back(value); return true;
    case Word::kBlown: g_job = Job::Blown; return true;
    default:           return false;
    }
}

void StrikeGuestTick() {
    switch (g_job) {
    case Job::Aim:
    case Job::Swing: AimAndSwing(); break;
    case Job::Blown: Blown(); break;
    case Job::None:  break;
    }
}

void ResetStrikeGuest() {
    g_job = Job::None;
    g_kerfur = 0;
    g_axe = false;
    g_pieces.clear();
}

}  // namespace coop::dev::kerfur_colour_drill::detail
