// coop/dev/zero_gravity_drill_arms.cpp -- the zero gravity drill's arms with a verdict, which the host alone says:
// what they share, the circle arm and the alone arm (the join arm is zero_gravity_drill_join.cpp). A FAIL is said
// at once and ends the run; a leg that cannot run says so in the words of the verdict, the others still judged; a
// time bound says INVALID and nothing else. See zero_gravity_drill.h.

#include "zero_gravity_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_photo.h"
#include "coop/items/broom_push.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/photo/photo_flash_sync.h"
#include "coop/props/prop_drive_host.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/zero_gravity.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <unordered_set>
#include <vector>

namespace coop::dev::zero_gravity_drill::detail {

Run g_run;

namespace {

namespace DM = coop::dev::drill_marker;
namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace PD = coop::prop_drive_host;
namespace PL = coop::players;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace ZG = coop::zero_gravity;

constexpr uint64_t kBeginMs = 30000;       // the event fired and never began, or its list never taken: INVALID
constexpr uint64_t kWindowMs = 240000;     // from the fire to the event's end: INVALID
constexpr uint64_t kShotGapMs = 700;       // past the host's own gap between two photo asks
constexpr uint64_t kTrashGapMs = 500;
constexpr uint32_t kDrainTicks = 10;       // broom_push hands a push on at its next tick
constexpr int      kTrashCalls = 10;
constexpr float    kNearBedCm = 5000.f;
constexpr float    kPushedCmS = 200.f;     // the float moves a prop far slower than the trasher throws it
constexpr float    kTrasherNearCm = 5000.f;  // its trash() returns with player 0 this near
constexpr float    kFloorPitch = -75.f;
constexpr uint32_t kAimAway = 9;           // Word::Aim's value for "turn your back to the ship"; the others are photos
constexpr float    kPhotoGain = 15.f;      // the game's addAriralRep(15) for the ship's photo

// The circle arm's and the alone arm's steps.
enum class Step : uint8_t {
    First,
    WaitGuest, Gather, TurnAway, AimPhoto, Photo, Trash, TrashCheck,   // the host, circle
    Run, Fade,                                               // the host, alone
    Watch                                                    // the guest, circle
};

struct State {
    Step     step = Step::First;
    // circle
    bool     noted = false;
    int      photo = 0, trashCalls = 0;
    uint64_t shotMs = 0, calledMs = 0, askedTrasherMs = 0;
    float    repBefore = 0.f;
    coop::photo_flash_sync::Counts shownBefore{};
    uint32_t ticks = 0, pushedEid = 0;
    ue_wrap::CachedObjRef pushed;                  // the trasher leg's
    // alone
    std::vector<ue_wrap::CachedObjRef> gathered;
};

State g;
coop::net::Session* g_session = nullptr;
uint32_t g_markBase = 0, g_read = 0;

bool NextWord(Word& word, uint32_t& value) {
    if (g_read >= DM::Count(DM::Tag::kZeroGravity) - g_markBase) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kZeroGravity, g_markBase + g_read);
    ++g_read;
    word = static_cast<Word>(token >> 24);
    value = token & 0x00FFFFFFu;
    return true;
}

void End(Arm arm, RV::Outcome outcome, const char* fmt, va_list ap) {
    if (g_run.over) return;
    g_run.over = true;
    char why[380];
    std::vsnprintf(why, sizeof(why), fmt, ap);
    const char* const name = arm == Arm::Join ? "zero-gravity-join"
                             : arm == Arm::Circle ? "zero-gravity-circle" : "zero-gravity-alone";
    RV::Say(name, outcome, "%s", why);
    Send(Word::Stop, 0);
}

bool ShipPlace(ue_wrap::FVector& out) {
    void* const trigger = Trigger();
    return trigger && E::TryGetActorLocation(trigger, out);
}

// -- circle ----------------------------------------------------------------------------------------------------

// saveSlot.arirReputation, where the photo's gain lands.
bool Reputation(float& out) {
    void* const save = ue_wrap::inventory::ResolveSaveSlot();
    if (!save) return false;
    static const int32_t off = R::FindPropertyOffset(R::ClassOf(save), L"arirReputation");
    if (off < 0) return false;
    out = *reinterpret_cast<const float*>(static_cast<const uint8_t*>(save) + off);
    return true;
}

// HOST: the guest's puppet stands near the bed.
bool GuestAtBed(const Tick& t) {
    coop::RemotePlayer* const rp = Guest(*t.session);
    ue_wrap::FVector at{};
    return rp && E::TryGetActorLocation(rp->GetActor(), at) && Dist(at, t.bed) <= kNearBedCm;
}

void JudgeCircle(const Tick& t, const std::vector<ZG::Gathered>& list) {
    ue_wrap::FVector mid{}, at{}, guest{};
    size_t n = 0;
    for (const ZG::Gathered& e : list) {
        if (!E::TryGetActorLocation(e.prop, at)) continue;
        mid.X += at.X;
        mid.Y += at.Y;
        mid.Z += at.Z;
        ++n;
    }
    if (!n) return Fail(t, "the circle: the event gathered nothing");
    mid.X /= static_cast<float>(n);
    mid.Y /= static_cast<float>(n);
    mid.Z /= static_cast<float>(n);
    coop::RemotePlayer* const rp = Guest(*t.session);
    if (!rp || !E::TryGetActorLocation(rp->GetActor(), guest)) return InvalidArm(t.arm, "the guest's puppet did not read");
    const float toGuest = Dist(mid, guest) / 100.f, toHost = Dist(mid, t.at) / 100.f;
    UE_LOGI("[AGRAV] host: %zu prop(s) gathered, their mean %.0f m from the guest, %.0f m from the host", n, toGuest, toHost);
    if (toGuest >= toHost)
        Fail(t, "the circle: the gathered props lie %.0f m from the guest and %.0f m from the host", toGuest, toHost);
}

// HOST: the next photo. The guest is asked to aim, and takes it once its aim has arrived here.
void StartPhoto(const Tick& t, int n) {
    if (ZG::SeenCounts().ends > g_run.base.ends) return InvalidArm(t.arm, "the event was over before photo %d", n);
    g.photo = n;
    g_run.sinceMs = t.ms;
    g.step = Step::AimPhoto;
    Send(Word::Aim, static_cast<uint32_t>(n));
}

// HOST: how squarely the guest's body faces the ship, -1 to 1, level; false when it does not read.
bool BodyFacing(const Tick& t, float& out) {
    coop::RemotePlayer* const rp = Guest(*t.session);
    ue_wrap::FVector eye{}, ship{};
    if (!rp || !ShipPlace(ship) || !rp->TryGetEyePosition(eye)) return false;
    const ue_wrap::FVector body = E::GetActorForwardVector(rp->GetActor());
    const float dx = ship.X - eye.X, dy = ship.Y - eye.Y, flat = std::sqrt(dx * dx + dy * dy);
    if (flat < 1.f) return false;
    out = (body.X * dx + body.Y * dy) / flat;
    return true;
}

// HOST: the guest's streamed aim is where photo `n` wants it: 1 at the floor along the ship's bearing, its body turned
// there too (a standing body follows its head late), else at the ship.
bool GuestAims(const Tick& t, int n) {
    coop::RemotePlayer* const rp = Guest(*t.session);
    ue_wrap::FVector eye{}, ship{};
    if (!rp || !ShipPlace(ship) || !rp->TryGetEyePosition(eye)) return false;
    const ue_wrap::FVector aim = rp->GetLatestAimDirection();
    const float dx = ship.X - eye.X, dy = ship.Y - eye.Y, dz = ship.Z - eye.Z;
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d < 1.f) return false;
    if (n != 1) return (aim.X * dx + aim.Y * dy + aim.Z * dz) / d >= 0.98f;
    const float flat = std::sqrt(dx * dx + dy * dy) * std::sqrt(aim.X * aim.X + aim.Y * aim.Y);
    float body = 0.f;
    return aim.Z <= -0.8f && flat > 0.f && (aim.X * dx + aim.Y * dy) / flat >= 0.9f &&
           BodyFacing(t, body) && body >= 0.5f;
}

void JudgePhoto(const Tick& t, bool took) {
    static const char* const kWhere[] = {"at the floor", "at the ship", "at the ship again"};
    const int n = g.photo;
    if (!took) return InvalidArm(t.arm, "the guest's photo call did not run (photo %d)", n);
    const coop::photo_flash_sync::Counts shown = coop::photo_flash_sync::Read();
    if (shown.shutters == g.shownBefore.shutters && shown.flashes == g.shownBefore.flashes)
        return InvalidArm(t.arm, "the host did not accept photo %d", n);
    float rep = 0.f;
    if (!Reputation(rep)) return InvalidArm(t.arm, "the reputation did not read");
    // The game's addAriralRep divides a gain by 1 + |reputation| / 100 times 3, times 4 below zero.
    const float before = g.repBefore;
    const float gain = kPhotoGain / (1.f + std::fabs(before) / 100.f * (before < 0.f ? 4.f : 3.f));
    const float want = n == 2 ? gain : 0.f, rose = rep - before;
    UE_LOGI("[AGRAV] host: photo %d %s, reputation %.2f to %.2f", n, kWhere[n - 1], before, rep);
    if (std::fabs(rose - want) > (n == 2 ? 0.5f : 0.01f))
        return Fail(t, "photo %d %s: the reputation rose by %.2f, expected %.2f", n, kWhere[n - 1], rose, want);
    if (n == 1) {   // the photo of the ship is taken fresh from a turn: its body may still face away
        g_run.sinceMs = t.ms;
        g.step = Step::TurnAway;
        return Send(Word::Aim, kAimAway);
    }
    if (n < 3) return StartPhoto(t, n + 1);
    g.step = Step::Trash;
}

// The circle and the photos held: the arm's PASS, with what the trasher leg said.
void PassCircle(const Tick& t, const char* trasher) {
    Pass(t, "the circle, photos 0, +15, 0; trasher leg %s", trasher);
}

float Speed(void* actor) {
    ue_wrap::CachedObjRef root;
    ue_wrap::FVector v{};
    return E::GetActorRootLinearVelocity(root, actor, v) ? std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) : 0.f;
}

// HOST: one call of the placed trasher's trash(), and the prop it threw, found by its speed.
void TrashStep(const Tick& t) {
    void* trasher = nullptr;
    ue_wrap::FVector at{};
    if (ue_wrap::world_instances::Find(L"arirTrasher_C", &trasher, 1) < 1 || !trasher ||
        !E::TryGetActorLocation(trasher, at)) {
        if (!g.askedTrasherMs) {   // a fresh world has none until this event of the game places it
            g.askedTrasherMs = t.ms;
            if (coop::event_fire_sync::HostFire(coop::event_fire_sync::FireKind::SpecialEvent, L"trashBase", L"None"))
                return;
        } else if (t.ms - g.askedTrasherMs < kBeginMs) {
            return;
        }
        return PassCircle(t, "INVALID: the trashBase event placed no arirTrasher_C");
    }
    if (Dist(t.at, at) < kTrasherNearCm)
        return PassCircle(t, "INVALID: the host stands within 50 m of it, where its trash() returns at once");
    if (g.trashCalls >= kTrashCalls) return PassCircle(t, "INVALID: 10 calls of its trash() threw no shared prop");
    if (g.calledMs && t.ms - g.calledMs < kTrashGapMs) return;
    std::unordered_set<void*> fast;
    EachProp([&](uint32_t, void* actor, const ue_wrap::FVector&) {
        if (Speed(actor) > kPushedCmS) fast.insert(actor);
    });
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(trasher), L"trash"));
    if (!f.valid() || !ue_wrap::Call(trasher, f)) return PassCircle(t, "INVALID: its trash() did not run");
    ++g.trashCalls;
    g.calledMs = t.ms;
    bool found = false;
    EachProp([&](uint32_t id, void* actor, const ue_wrap::FVector&) {
        if (found || fast.count(actor) || !ue_wrap::prop::IsDescendantOfProp(actor) || Speed(actor) <= kPushedCmS) return;
        found = true;
        g.pushed.Set(actor);
        g.pushedEid = id;
    });
    if (!found) return;
    UE_LOGI("[AGRAV] host: the trasher threw eid=%u at call %d", g.pushedEid, g.trashCalls);
    g.ticks = 0;
    g.step = Step::TrashCheck;
}

void HostCircle(const Tick& t) {
    switch (g.step) {
    case Step::First:
        g_run.sinceMs = t.ms;
        g.step = Step::WaitGuest;
        return;
    case Step::WaitGuest:
        if (g.noted && GuestAtBed(t)) {
            if (Fire(t)) g.step = Step::Gather;
        } else if (t.ms - g_run.sinceMs >= kPeerMs) {
            InvalidArm(t.arm, "no guest stood at the bed");
        }
        return;
    case Step::Gather: {
        static std::vector<ZG::Gathered> list;
        if (!ZG::ReadGathered(list)) {
            if (t.ms - g_run.sinceMs >= kBeginMs)
                InvalidArm(t.arm, "the event did not begin, or its list was never taken");
            return;
        }
        JudgeCircle(t, list);
        if (!g_run.over) StartPhoto(t, 1);
        return;
    }
    case Step::TurnAway: {
        float body = 0.f;
        if (t.ms - g.shotMs >= kShotGapMs && BodyFacing(t, body) && body <= -0.5f) return StartPhoto(t, 2);
        if (t.ms - g_run.sinceMs >= kAnswerMs) InvalidArm(t.arm, "the guest's body never turned away from the ship");
        return;
    }
    case Step::AimPhoto:
        if (t.ms - g.shotMs >= kShotGapMs && GuestAims(t, g.photo)) {
            if (!Reputation(g.repBefore)) return InvalidArm(t.arm, "the reputation did not read");
            g.shownBefore = coop::photo_flash_sync::Read();
            g.shotMs = t.ms;
            g_run.sinceMs = t.ms;
            g.step = Step::Photo;
            Send(Word::Shoot, static_cast<uint32_t>(g.photo));
        } else if (t.ms - g_run.sinceMs >= kAnswerMs) {
            InvalidArm(t.arm, "the guest's aim for photo %d never reached the host", g.photo);
        }
        return;
    case Step::Photo:
        if (t.ms - g_run.sinceMs >= kAnswerMs) InvalidArm(t.arm, "the guest did not answer for photo %d", g.photo);
        return;
    case Step::Trash:
        return TrashStep(t);
    case Step::TrashCheck: {
        if (++g.ticks < kDrainTicks) return;
        void* const prop = g.pushed.Get();
        if (!prop) {
            g.step = Step::Trash;   // it died before it could be judged: the next call
            return;
        }
        if (coop::broom_push::TrasherCoasted(prop)) return PassCircle(t, "held");
        return Fail(t, "the trasher: the prop it threw (eid=%u) got no row", g.pushedEid);
    }
    default:
        return;
    }
}

// GUEST: the view held where the photo asked for wants it, every tick until the next word.
void GuestCircle() {
    if (g.step == Step::First) {
        Send(Word::Noted, 0);
        g.step = Step::Watch;
        return;
    }
    ue_wrap::FVector ship{};
    void* const ctrl = ue_wrap::world_identity::LocalController();
    if (!g.photo || !ctrl || !ShipPlace(ship)) return;
    ue_wrap::FRotator view = DR::LookAt(E::GetCameraLocation(), ship);
    if (g.photo == 1) view.Pitch = kFloorPitch;
    if (g.photo == static_cast<int>(kAimAway)) view = ue_wrap::FRotator{0.f, view.Yaw + 180.f, 0.f};
    E::SetControlRotation(ctrl, view);
}

// -- alone -----------------------------------------------------------------------------------------------------

// The props on the trigger's own list: the lane takes none with nobody connected.
void CollectGathered() {
    void* const trigger = Trigger();
    if (!trigger) return;
    static const int32_t off = R::FindPropertyOffset(R::ClassOf(trigger), L"props");
    if (off < 0) return;
    const auto view = *reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<uint8_t*>(trigger) + off);
    if (!view.data || view.num <= static_cast<int32_t>(g.gathered.size())) return;
    std::unordered_set<void*> known;
    for (const ue_wrap::CachedObjRef& ref : g.gathered) known.insert(ref.Raw());
    for (int32_t i = 0; i < view.num; ++i) {
        void* const prop = reinterpret_cast<void* const*>(view.data)[i];
        if (prop && R::IsLive(prop) && known.insert(prop).second) g.gathered.emplace_back().Set(prop);
    }
}

void JudgeGravity(const Tick& t) {
    size_t judged = 0, off = 0;
    for (const ue_wrap::CachedObjRef& ref : g.gathered) {
        void* const prop = ref.Get();
        void* const root = prop ? E::RootComponentOf(prop) : nullptr;
        if (!root || !E::IsComponentSimulatingPhysics(root)) continue;   // gravity acts on a simulating body alone
        ++judged;
        if (!E::IsComponentGravityEnabled(root)) ++off;
    }
    if (off) return Fail(t, "gravity: %zu of %zu gathered prop(s) are without it at the event's end", off, judged);
    if (!judged) return InvalidArm(t.arm, "no gathered prop simulates (%zu gathered)", g.gathered.size());
    UE_LOGI("[AGRAV] host: the event ended, %zu of %zu gathered prop(s) simulate and have their gravity", judged,
            g.gathered.size());
    g_run.sinceMs = t.ms;
    g.step = Step::Fade;
}

void HostAlone(const Tick& t) {
    if (t.session->connected()) return InvalidArm(t.arm, "a guest is connected");
    switch (g.step) {
    case Step::First:
        if (Fire(t)) g.step = Step::Run;
        return;
    case Step::Run: {
        size_t held = 0, coasting = 0;
        PD::RowsOfCause(PD::CoastCause::Event, held, coasting);
        if (held + coasting)
            return Fail(t, "a drive row of the event opened with no guest (%zu held, %zu coasting)", held, coasting);
        CollectGathered();
        if (ZG::SeenCounts().ends > g_run.base.ends) return JudgeGravity(t);
        return BoundEvent(t);
    }
    case Step::Fade:
        if (ReadEvent().shown <= 0.f)
            return Pass(t, "no row, the gathered props have their gravity back and the ship is gone");
        if (t.ms - g_run.sinceMs >= kAnswerMs) InvalidArm(t.arm, "the ship never faded out after the event's end");
        return;
    default:
        return;
    }
}

// -- the words -------------------------------------------------------------------------------------------------

void OnHostWord(const Tick& t, Word word, uint32_t value) {
    if (word == Word::GuestInvalid) return InvalidArm(t.arm, "the guest could not run a step (its log says why)");
    if (t.arm == Arm::Join) return JoinHostWord(t, word, value);
    if (word == Word::Noted) g.noted = true;
    else if (word == Word::PhotoTaken && g.step == Step::Photo && static_cast<int>(value & 0xFFu) == g.photo)
        JudgePhoto(t, (value >> 8) != 0);
}

void OnGuestWord(const Tick& t, Word word, uint32_t value) {
    switch (word) {
    case Word::Ended: return JoinGuestEnded(t);
    case Word::Aim:   g.photo = static_cast<int>(value); return;
    case Word::Shoot: {
        const bool took = coop::dev::TakeLocalPhoto();
        Send(Word::PhotoTaken, (value & 0xFFu) | (took ? 0x100u : 0u));
        return;
    }
    case Word::Stop:
        g_run.over = true;
        JoinReset();
        return;
    default:
        return;
    }
}

}  // namespace

// -- what every arm shares -------------------------------------------------------------------------------------

void Send(Word word, uint32_t value) {
    if (g_session)
        DM::Send(*g_session, DM::Tag::kZeroGravity, (static_cast<uint32_t>(word) << 24) | (value & 0x00FFFFFFu));
}

void Pass(const Tick& t, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    End(t.arm, RV::Outcome::Pass, fmt, ap);
    va_end(ap);
}

void Fail(const Tick& t, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    End(t.arm, RV::Outcome::Fail, fmt, ap);
    va_end(ap);
}

void InvalidArm(Arm arm, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    End(arm, RV::Outcome::Invalid, fmt, ap);
    va_end(ap);
}

void GuestInvalid(const char* why) {
    if (g_run.over) return;
    g_run.over = true;
    UE_LOGW("[AGRAV] INVALID (client) -- %s", why);
    Send(Word::GuestInvalid, 0);
    JoinReset();
}

coop::RemotePlayer* Guest(coop::net::Session& s) {
    for (int i = 1; i < static_cast<int>(PL::kMaxPeers); ++i) {
        if (!s.IsSlotWorldReady(i)) continue;
        coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(static_cast<uint8_t>(i));
        if (rp && rp->valid() && rp->HasPose()) return rp;
    }
    return nullptr;
}

bool Fire(const Tick& t) {
    g_run.base = ZG::SeenCounts();
    if (!coop::event_fire_sync::HostFire(coop::event_fire_sync::FireKind::RunEvent, L"agrav", L"None")) {
        InvalidArm(t.arm, "the event was not fired");
        return false;
    }
    UE_LOGI("[AGRAV] host: ms=%llu fired the event", static_cast<unsigned long long>(t.ms));
    g_run.sinceMs = t.ms;
    return true;
}

void BoundEvent(const Tick& t) {
    if (ZG::SeenCounts().begins == g_run.base.begins && t.ms - g_run.sinceMs >= kBeginMs)
        InvalidArm(t.arm, "the event did not begin");
    else if (t.ms - g_run.sinceMs >= kWindowMs)
        InvalidArm(t.arm, "the event never ended");
}

void ArmsInstall() {
    DM::Enable();
    g_markBase = DM::Count(DM::Tag::kZeroGravity);
    g_read = 0;
}

bool ArmTick(const Tick& t) {
    if (g_run.over) return true;
    g_session = t.session;
    Word word = Word::None;
    uint32_t value = 0;
    while (!g_run.over && NextWord(word, value)) {
        if (t.host) OnHostWord(t, word, value);
        else OnGuestWord(t, word, value);
    }
    if (g_run.over) return true;
    switch (t.arm) {
    case Arm::Join:
        if (t.host) JoinHostTick(t);
        else JoinGuestTick(t);
        break;
    case Arm::Circle:
        if (t.host) HostCircle(t);
        else GuestCircle();
        break;
    case Arm::Alone:
        if (t.host) HostAlone(t);
        break;
    default:
        break;
    }
    return g_run.over;
}

void FrameInvalid(coop::net::Session& s, Arm arm, bool host, const char* why) {
    g_session = &s;
    if (host) InvalidArm(arm, "%s", why);
    else GuestInvalid(why);
}

void ArmsReset() {
    JoinReset();
    g = State{};
    g_run = Run{};
    g_session = nullptr;
    g_markBase = DM::Count(DM::Tag::kZeroGravity);
    g_read = 0;
}

}  // namespace coop::dev::zero_gravity_drill::detail
