// coop/dev/two_hands_drill.cpp -- see coop/dev/two_hands_drill.h: the row, the chat words and the two hands' steps.
// The host's judge is two_hands_drill_host.cpp.

#include "coop/dev/two_hands_drill.h"

#include "two_hands_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/swinger_feed.h"
#include "coop/dev/toggle_drill.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/swinger.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::two_hands_drill {

namespace detail {

namespace {
constexpr const char* kChat = "[two-hands] ";
}

void Say(const std::string& rest) { coop::dev::drill_chat::Say(kChat + rest); }

bool Heard(const char* rest) { return coop::dev::drill_chat::SeenHas(std::string(kChat) + rest); }

bool HeardNow(const char* rest) { return coop::dev::drill_chat::ChatHasLive(std::string(kChat) + rest); }

bool HeardRest(const char* rest, std::string* out) {
    return coop::dev::drill_chat::SeenRestOf(std::string(kChat) + rest, out);
}

}  // namespace detail

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace PR = ue_wrap::prop;
namespace SW = ue_wrap::swinger;
namespace RV = coop::rig_verdict;
namespace D  = coop::director;

constexpr int   kPickRoutes      = 24;     // routes asked at most; a New Game's guest stands far off, so near says little
constexpr float kRouteEndReachCm = 160.f;  // a route that ends further from the lid reaches no lid
constexpr float kReachCm         = 130.f;  // the director's stop distance from the lid, level
constexpr int   kWalkDeadlineS   = 300;    // a long first walk from a New Game start

enum class Step : uint8_t { Start, Walk, Aim, Grab, Hold, Drag, AwaitLetGo, Done };

Step                               g_step = Step::Start;
ue_wrap::CachedObjRef              g_lid;
std::string                        g_key;     // the lid's lane key
ue_wrap::FVector                   g_lidAt{};
std::shared_ptr<D::BackgroundWalk> g_walk;
std::unique_ptr<D::AimedGrab>      g_grab;
SwingerFeed                        g_feed{"[TWO-HANDS] moving"};
bool                               g_saidReady = false, g_saidAgain = false, g_saidSwung = false;
bool                               g_saidAimed = false, g_go = false;
unsigned                           g_tick = 0;

bool Enabled() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::two_hands_drill) == "run";
    return on;
}

const char* Role() { return coop::players::Registry::Get().LocalPeerId() == detail::kMovingSlot ? "moving" : "still"; }

void* Me() {
    void* const p = coop::players::Registry::Get().Local();
    return (p && R::IsLive(p) && E::GetController(p)) ? p : nullptr;
}

bool Holding() { return g_step == Step::Hold || g_step == Step::Drag || g_step == Step::AwaitLetGo; }

// This hand's part is over: the walk ends and what the hand took is let go.
void End() {
    if (g_walk) D::CancelBackgroundWalk(*g_walk);
    void* const me = Me();
    if (me && (Holding() || g_step == Step::Grab)) D::CallOnPlayer(me, L"dropGrabObject");
    g_walk.reset();
    g_grab.reset();
    g_step = Step::Done;
}

void Invalid(const std::string& why) {
    RV::Say(detail::kTag, RV::Outcome::Invalid, "%s: %s", Role(), why.c_str());
    detail::Say(std::string("invalid ") + Role() + ": " + why);
    End();
}

// The host's word ends this hand's part: at once, except that on a PASS the still hand holds its lid until the host has
// read the copy with the moving hand gone.
bool ReadWord() {
    std::string why;
    if (detail::HeardRest("invalid ", &why)) {
        RV::Say(detail::kTag, RV::Outcome::Invalid, "%s", why.c_str());
        End();
        return true;
    }
    if (g_step == Step::AwaitLetGo) {
        if (!detail::Heard("let go")) return false;
        End();
        return true;
    }
    const bool pass = detail::Heard("verdict PASS");
    if (!pass && !detail::Heard("verdict FAIL")) return false;
    RV::Say(detail::kTag, pass ? RV::Outcome::Pass : RV::Outcome::Fail, "the host's verdict, heard by the %s hand",
            Role());
    if (pass && g_step == Step::Hold) g_step = Step::AwaitLetGo;
    else End();
    return true;
}

// The steady lid with a lane key whose NavMesh route is shortest: one walk of the object array, a line per lid.
bool PickLid(void* player, const char*& why) {
    ue_wrap::FVector me{};
    if (!E::TryGetActorLocation(player, me)) { why = "the player's location could not be read"; return false; }
    why = "a route reaches no steady door that turns only by hand";
    std::vector<std::pair<float, void*>> found;
    int notByHand = 0, noKey = 0;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* const o = R::ObjectAt(i);
        if (!o || !R::IsLive(o) || !coop::dev::toggle_drill::IsSteadyLid(o)) continue;
        if (R::NameStartsWith(R::NameOf(o), L"Default__") || !PR::GetStaticMesh(o)) continue;   // a lid has a mesh
        bool byHand = false;
        if (!SW::TryReadTurnsOnlyByHand(o, byHand) || !byHand) { ++notByHand; continue; }
        ue_wrap::FVector at{};
        if (coop::interactable_sync::ContainerKey(o).empty() || !E::TryGetActorLocation(o, at)) { ++noKey; continue; }
        found.emplace_back(std::hypot(at.X - me.X, at.Y - me.Y, at.Z - me.Z), o);
    }
    std::sort(found.begin(), found.end());
    UE_LOGI("[TWO-HANDS] still sees %d steady door(s) that turn only by hand; left out: %d that turn otherwise, %d without a key",
            static_cast<int>(found.size()), notByHand, noKey);
    if (static_cast<int>(found.size()) > kPickRoutes) found.resize(kPickRoutes);
    float best = 1e30f;
    for (const auto& f : found) {
        ue_wrap::FVector centre{}, extent{};
        if (!E::GetActorBounds(f.second, /*onlyColliding=*/true, centre, extent) &&
            !E::TryGetActorLocation(f.second, centre))
            continue;
        float len = 0.f;
        const bool routed = D::RouteInLegs(player, me, centre, kRouteEndReachCm, &len);
        UE_LOGI("[TWO-HANDS] still asks lid at (%.0f, %.0f, %.0f), %.0f cm off: %s, %.0f cm", centre.X, centre.Y, centre.Z,
                f.first, routed ? "a route" : "no route", len);
        if (!routed || len >= best) continue;
        best = len;
        g_lid.Set(f.second);
    }
    if (!g_lid.Raw()) return false;
    const std::wstring key = coop::interactable_sync::ContainerKey(g_lid.Raw());
    g_key.assign(key.begin(), key.end());
    UE_LOGI("[TWO-HANDS] still picked lid key='%s', a %.0f cm route", g_key.c_str(), best);
    return true;
}

void WalkToLid() {
    void* const lid = g_lid.Get();
    ue_wrap::FVector extent{};
    if (!lid || (!E::GetActorBounds(lid, /*onlyColliding=*/true, g_lidAt, extent) &&
                 !E::TryGetActorLocation(lid, g_lidAt))) {
        Invalid("the lid could not be read");
        return;
    }
    g_walk = D::StartBackgroundWalk(g_lidAt, kReachCm, kWalkDeadlineS, /*carry=*/false);
    g_step = Step::Walk;
}

// The first step of a hand, once its join is over: the still hand picks its lid; the moving hand says it is in the
// world and walks to the one the still hand names.
void TickStart(void* player, bool moving, bool polled) {
    if (!moving) {
        const char* why = "";
        if (!PickLid(player, why)) Invalid(why);
        else WalkToLid();
        return;
    }
    if (!g_saidReady) {
        g_saidReady = true;
        detail::Say("ready");
    }
    if (!polled || !detail::HeardRest("lid ", &g_key)) return;
    g_lid.Set(coop::interactable_sync::ContainerActor(std::wstring(g_key.begin(), g_key.end())));
    if (!g_lid.Raw()) {
        Invalid("the lid the still hand aims at is not in this world");
        return;
    }
    UE_LOGI("[TWO-HANDS] moving goes to lid key='%s'", g_key.c_str());
    WalkToLid();
}

// Held at the aim until the host's "go", so both hands take the lid at one moment. The wait has no clock: nobody has
// the lid yet, and a peer that leaves ends the run.
void TickAim(void* player, bool moving, bool polled) {
    void* const lid = g_lid.Get();
    if (!lid) { Invalid("the lid died before the grab"); return; }
    if (g_saidAimed && !g_go) g_go = detail::HeardNow("go");
    // A trace that drifted off the lid (the other player walking up) aims again, so the grab acts on the lid.
    if (g_grab->Aimed() && E::ReadMainPlayerHitActor(player) != lid) g_grab->Reaim();
    if (!g_grab->Aimed()) {
        if (g_grab->Tick() == D::GrabState::Failed) Invalid(std::string("no aim at the lid: ") + g_grab->Why());
        return;
    }
    if (!g_saidAimed) {
        g_saidAimed = true;
        detail::Say(moving ? std::string("aimed") : "lid " + g_key);
    }
    // The moving hand may have entered the world after the still hand's line was said: it is said once more.
    if (!moving && polled && !g_saidAgain && detail::Heard("ready")) {
        g_saidAgain = true;
        detail::Say("lid " + g_key);
    }
    if (!g_go) return;
    g_grab->Fire();
    g_step = Step::Grab;
}

void TickGrab(bool moving) {
    if (!g_lid.Get()) { Invalid("the lid died before the grab"); return; }
    const D::GrabState gs = g_grab->Tick();
    if (gs == D::GrabState::Working) return;
    UE_LOGI("[TWO-HANDS] %s grab: %d fan pose(s), playerGrabbed_pre=%d useAction=%d playerGrabbed=%d", Role(),
            g_grab->AimPoses(), g_grab->ChainPre() ? 1 : 0, g_grab->ChainUse() ? 1 : 0, g_grab->ChainPost() ? 1 : 0);
    if (gs == D::GrabState::Failed) {
        Invalid(std::string("the grabs did not cross (net.fakelag_ms?): ") + g_grab->Why());
        return;
    }
    if (moving) {
        g_feed.Start(g_lid.Raw());
        g_step = Step::Drag;
    } else {
        detail::Say("held");
        g_step = Step::Hold;
    }
}

void TickDrag(void* player) {
    const FeedState fed = g_feed.Tick(player, g_lid.Raw());
    if (fed == FeedState::NoDispatcher) Invalid("the player's input_mouseXY dispatcher did not resolve");
    else if (fed == FeedState::NoSign)
        Invalid("no feed sign moved the door: it turned only " + std::to_string(static_cast<int>(g_feed.PeakDeg())) +
                " deg");
    else if (fed == FeedState::Swung && !g_saidSwung) {
        g_saidSwung = true;
        detail::Say("swung");
    }
}

void GuestTick() {
    const int slot = coop::players::Registry::Get().LocalPeerId();
    if ((slot != detail::kMovingSlot && slot != detail::kStillSlot) || g_step == Step::Done) return;
    const bool moving = slot == detail::kMovingSlot;
    const bool polled = g_tick++ % detail::kPollTicks == 0;
    if ((polled && ReadWord()) || g_step == Step::AwaitLetGo) return;
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    void* const player = Me();
    if (!player) return;
    if (Holding() && D::Grabbing(player) != g_lid.Raw()) {
        Invalid("the hand lost the door before the verdict");
        return;
    }
    switch (g_step) {
    case Step::Start: TickStart(player, moving, polled); return;
    case Step::Walk: {
        const int st = g_walk ? g_walk->state.load() : 2;
        if (st == 0) return;
        if (st == 2) { Invalid("the walk to the lid did not arrive"); return; }
        g_grab = std::make_unique<D::AimedGrab>(player, g_lid.Get());
        g_grab->HoldAtAim();
        g_step = Step::Aim;
        return;
    }
    case Step::Aim: TickAim(player, moving, polled); return;
    case Step::Grab: TickGrab(moving); return;
    case Step::Drag: TickDrag(player); return;
    case Step::Hold:
    case Step::AwaitLetGo:
    case Step::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!Enabled() || !session || !session->connected() || !SW::EnsureResolved()) return;
    // The chat's history begins at its first read: at the first connected tick, ahead of the end of a join.
    static bool sListening = false;
    if (!sListening) {
        sListening = true;
        static_cast<void>(detail::Heard("ready"));
    }
    if (coop::roster::LocalIsHost()) detail::HostTick(*session);
    else GuestTick();
}

void AfterDrives() {
    if (Enabled()) detail::HostAfterDrives();
}

void OnDisconnect() {
    if (!Enabled()) return;
    detail::HostReset();
    g_step = Step::Start;
    g_lid.Reset();
    g_key.clear();
    g_walk.reset();
    g_grab.reset();
    g_saidReady = g_saidAgain = g_saidSwung = false;
    g_saidAimed = g_go = false;
    g_tick = 0;
}

void NotePropPose(int slot, const coop::net::PropPoseSnapshot& pose, void* actor) {
    if (Enabled()) detail::HostNotePose(slot, ue_wrap::FRotator{pose.pitch, pose.yaw, pose.roll}, actor);
}

}  // namespace coop::dev::two_hands_drill
