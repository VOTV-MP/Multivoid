// coop/dev/kerfur_colour_drill_guest.cpp -- see coop/dev/kerfur_colour_drill.h: the guest's steps. It does the act the
// host asks for, or compares its copy with the host's values as soon as that copy is bound and holds nothing unplayed,
// and leaves once to join again. The host bounds every wait, so none here has a bound of its own.

#include "kerfur_colour_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/creature_show_copy.h"  // Holds, a look still waiting for its copy
#include "coop/creatures/npc_mirror_brain.h"    // RefusedEntry
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_act_kerfur_colour.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace coop::dev::kerfur_colour_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace K  = ue_wrap::kerfur;
namespace PR = coop::prop_act_request;
using coop::net::PropActReason;

constexpr int32_t kBeginPlayEntry = 24194;  // the Omega's ReceiveBeginPlay, into its graph
constexpr uint64_t kGamerGapMs = 400;       // between the two reads of the gamer's paint
constexpr float kGamerMoves = 0.1f;         // and what one channel moves at least
constexpr float kDropReachCm = 300.f;       // how near the copy its item comes back
constexpr ue_wrap::FLinearColor kBadColour{2.f, 0.f, 0.f, 1.f};

enum class Job { None, Judge, Brain, Gamer, Pick, PickBad, PickFar, Refusal, Take, End, Gone };

struct Expect {
    uint32_t eid = 0, hsvHi = 0, hsvLo = 0, paint = 0, looks = 0;
};

bool     g_saidReady = false, g_over = false;
Job      g_job = Job::None;
Expect   g_expect;
Leg      g_leg = Leg::Brain;
uint32_t g_brainBase = 0;
uint32_t g_refusedBase[coop::net::kPropActReasons] = {};
uint64_t g_gamerAt = 0;
ue_wrap::FLinearColor g_gamerPaint{};

// What the take left to be looked for at the copy's end, and where that copy last stood.
ue_wrap::CachedObjRef g_held, g_face;
std::vector<void*>    g_discs;
size_t                g_faces = 0;
ue_wrap::FVector      g_stood{};
uint32_t              g_takenEid = 0;  // the copy that took; 0 none

// Leaves as a player's quit does, network first, so the host sees the slot empty at once. Posted as its own task: the
// flee tears the session down, which the pump this runs in still holds.
void Leave() {
    g_over = true;
    coop::net::Session* const s = Sess();
    ue_wrap::game_thread::Post([s] {
        if (!s || !s->running()) return;
        UE_LOGI("[KCOL] guest: life 1 is over");
        coop::net_pump::FleeAfterGameTravel(*s, "kerfur colour drill: life 1 leaves for the rejoin");
    });
}

void Done() {
    g_job = Job::None;
    Send(Word::kOk, static_cast<uint32_t>(g_leg));
}

void Cannot(Why why) {
    g_job = Job::None;
    Send(Word::kInvalid, static_cast<uint32_t>(why));
}

// The copy of the job's object, once bound with no look and no state of its kind still waiting.
void* Copy() {
    void* const copy = ObjectAt(g_expect.eid);
    if (!copy || coop::creature_show_copy::Holds(g_expect.eid) ||
        coop::prop_act_state::HeldOf(coop::prop_act_kerfur_colour::kStateKind) > 0)
        return nullptr;
    return copy;
}

void JudgeColour(void* copy) {
    const uint32_t wantHsv = (g_expect.hsvHi << 16) | g_expect.hsvLo;
    uint32_t hsv = 0;
    ue_wrap::FLinearColor paint{};
    if (!ReadColour(copy, hsv, paint))
        return Fail("%s: host %s, guest's colour does not read", LegName(g_leg),
                    ColourText(wantHsv, g_expect.paint).c_str());
    if (!SameColour(hsv, PackPaint(paint), wantHsv, g_expect.paint))
        return Fail("%s: host %s, guest %s", LegName(g_leg), ColourText(wantHsv, g_expect.paint).c_str(),
                    ColourText(hsv, PackPaint(paint)).c_str());
    Done();
}

void JudgeLooks(void* copy) {
    uint32_t looks = 0;
    if (!ReadLooks(copy, looks))
        return Fail("%s: host %s, guest's looks do not read", LegName(g_leg), LooksText(g_expect.looks).c_str());
    if (looks != g_expect.looks)
        return Fail("%s: host %s, guest %s", LegName(g_leg), LooksText(g_expect.looks).c_str(),
                    LooksText(looks).c_str());
    Done();
}

void Judge() {
    void* const copy = Copy();
    if (!copy) return;
    if (g_leg == Leg::Looks || g_leg == Leg::JoinedLooks) return JudgeLooks(copy);
    JudgeColour(copy);
}

// The copy is bound after its spawn finished, so its BeginPlay has run or been refused.
void Brain() {
    if (!Copy()) return;
    const uint32_t refused = coop::npc_mirror_brain::RefusedEntry(kOmega, kBeginPlayEntry);
    if (refused <= g_brainBase)
        return Fail("%s: the host's Omega thinks, and the guest's copy ran its BeginPlay too (refused %u, as before)",
                    LegName(g_leg), refused);
    Done();
}

void Gamer() {
    void* const copy = Copy();
    ue_wrap::FLinearColor paint{};
    if (!copy || !ReadPaint(copy, paint)) return;
    const uint64_t now = ::GetTickCount64();
    if (!g_gamerAt) {
        g_gamerAt = now;
        g_gamerPaint = paint;
        return;
    }
    if (now - g_gamerAt < kGamerGapMs) return;
    const float moved = (std::max)({std::fabs(paint.R - g_gamerPaint.R), std::fabs(paint.G - g_gamerPaint.G),
                                    std::fabs(paint.B - g_gamerPaint.B)});
    if (moved < kGamerMoves)
        return Fail("%s: the guest's paint moved %.3f in %llu ms (at %.2f,%.2f,%.2f)", LegName(g_leg),
                    static_cast<double>(moved), static_cast<unsigned long long>(now - g_gamerAt),
                    static_cast<double>(paint.R), static_cast<double>(paint.G), static_cast<double>(paint.B));
    Done();
}

// The pick the game's menu makes. It is an ask: the guest's own box is as before right after it.
void Pick() {
    void* const box = Copy();
    if (!box) return;
    uint32_t hsv = 0, hsvAfter = 0;
    ue_wrap::FLinearColor paint{}, paintAfter{};
    if (!ReadColour(box, hsv, paint) || !PickColour(box, kGuestColour) || !ReadColour(box, hsvAfter, paintAfter))
        return Cannot(Why::NoDispatch);
    if (!SameColour(hsv, PackPaint(paint), hsvAfter, PackPaint(paintAfter)))
        return Fail("%s: the guest's box changed at the pick, unasked: before %s, after %s", LegName(g_leg),
                    ColourText(hsv, PackPaint(paint)).c_str(), ColourText(hsvAfter, PackPaint(paintAfter)).c_str());
    g_job = Job::None;
    Send(Word::kPicked);
}

// A pick the host must refuse: the ask, then the wait for the refusal it takes.
void AskBadPick(const ue_wrap::FLinearColor& colour) {
    void* const box = Copy();
    if (!box) return;
    for (uint8_t r = 0; r < coop::net::kPropActReasons; ++r)
        g_refusedBase[r] = PR::dev::RefusedCount(static_cast<PropActReason>(r));
    if (!PickColour(box, colour)) return Cannot(Why::NoDispatch);
    g_job = Job::Refusal;
}

void Refusal() {
    for (uint8_t r = 1; r < coop::net::kPropActReasons; ++r) {
        if (PR::dev::RefusedCount(static_cast<PropActReason>(r)) <= g_refusedBase[r]) continue;
        g_job = Job::None;
        Send(Word::kRefused, r);
        return;
    }
}

// The copy takes this player's disc by the radial press of a player, which runs on the copy alone.
void Take() {
    void* const copy = Copy();
    void* const me = Me();
    if (!copy || !me) return;
    if (!HoldDisc(me)) return Cannot(Why::NoDisc);
    if (!K::RunActionName(copy, me, L"take_object")) return Cannot(Why::NoDispatch);
    void* const held = ObjectField(copy, L"holdObject");
    void* const face = ObjectField(copy, L"face");
    if (!held || !face || !E::TryGetActorLocation(copy, g_stood)) return Cannot(Why::NoTake);
    g_held.Set(held);
    g_face.Set(face);
    g_faces = Live(kFaceClass).size();
    g_discs = Live(kDisc);
    g_takenEid = g_expect.eid;
    Done();
}

bool DiscCameBack() {
    ue_wrap::FVector at{};
    for (void* disc : Live(kDisc)) {
        if (std::find(g_discs.begin(), g_discs.end(), disc) != g_discs.end() || !E::TryGetActorLocation(disc, at))
            continue;
        const float x = at.X - g_stood.X, y = at.Y - g_stood.Y, z = at.Z - g_stood.Z;
        if (x * x + y * y + z * z <= kDropReachCm * kDropReachCm) return true;
    }
    return false;
}

// Once the copy is gone: the item is back in the world, what the copy held is not, and its face went with it.
void End() {
    if (ObjectAt(g_expect.eid)) return;
    const bool back = DiscCameBack(), heldGone = !g_held.Get(), faceGone = !g_face.Get();
    const size_t faces = Live(kFaceClass).size();
    if (!back || !heldGone || !faceGone || faces + 1 != g_faces)
        return Fail("%s: item back %d, the copy's own gone %d, face gone %d, faces %zu to %zu", LegName(g_leg),
                    back ? 1 : 0, heldGone ? 1 : 0, faceGone ? 1 : 0, g_faces, faces);
    Done();
}

void Gone() {
    if (!ObjectAt(g_expect.eid)) Done();
}

void Start(Job job, Leg leg, uint32_t eid) {
    g_job = job;
    g_leg = leg;
    g_expect.eid = eid;
}

void ReadWords() {
    Word w;
    uint32_t v = 0;
    while (!Ended() && !g_over && NextWord(w, v)) {
        switch (w) {
        case Word::kEid:     g_expect.eid = v; break;
        case Word::kHsvHi:   g_expect.hsvHi = v; break;
        case Word::kHsvLo:   g_expect.hsvLo = v; break;
        case Word::kPaint:   g_expect.paint = v; break;
        case Word::kLooks:   g_expect.looks = v; break;
        case Word::kJudge:   g_job = Job::Judge; g_leg = static_cast<Leg>(v); break;
        case Word::kBrain:   Start(Job::Brain, Leg::Brain, v); break;
        case Word::kGamer:   Start(Job::Gamer, Leg::Gamer, v); g_gamerAt = 0; break;
        case Word::kPick:    Start(Job::Pick, Leg::GuestPick, v); break;
        case Word::kPickBad: Start(Job::PickBad, Leg::GuestPick, v); break;
        case Word::kPickFar: Start(Job::PickFar, Leg::GuestPick, v); break;
        case Word::kTake:    Start(Job::Take, Leg::Take, v); break;
        case Word::kEnd:     Start(Job::End, Leg::End, v); break;
        case Word::kGone:    Start(Job::Gone, Leg::Gone, v); break;
        case Word::kLeave:   Leave(); break;
        case Word::kShow:    StandForPicture(ObjectAt(v)); break;
        case Word::kDone:    Stop(); break;
        default: break;
        }
    }
}

}  // namespace

void GuestTick() {
    if (g_over) return;
    if (!g_saidReady) {
        if (!coop::join_membership_sweep::HasLoadTailQuiesced() || !coop::net_pump::HasAnnouncedWorldReady() ||
            !AwardWatchLive())
            return;
        g_saidReady = true;
        g_brainBase = coop::npc_mirror_brain::RefusedEntry(kOmega, kBeginPlayEntry);
        Send(SecondLife() ? Word::kBack : Word::kReady);
    }
    // Its item comes back where the copy stands at its end, so that place is kept while it lives.
    if (void* const taken = g_takenEid ? ObjectAt(g_takenEid) : nullptr) E::TryGetActorLocation(taken, g_stood);
    ReadWords();
    if (Ended() || g_over) return;
    switch (g_job) {
    case Job::Judge:   Judge(); break;
    case Job::Brain:   Brain(); break;
    case Job::Gamer:   Gamer(); break;
    case Job::Pick:    Pick(); break;
    case Job::PickBad: AskBadPick(kBadColour); break;
    case Job::PickFar: AskBadPick(kGuestColour); break;
    case Job::Refusal: Refusal(); break;
    case Job::Take:    Take(); break;
    case Job::End:     End(); break;
    case Job::Gone:    Gone(); break;
    case Job::None:    break;
    }
}

void ResetGuest() {
    g_saidReady = g_over = false;
    g_job = Job::None;
    g_expect = {};
    g_gamerAt = 0;
    g_held.Reset();
    g_face.Reset();
    g_discs.clear();
    g_faces = 0;
    g_takenEid = 0;
}

}  // namespace coop::dev::kerfur_colour_drill::detail
