// coop/dev/bury_drill_throw.cpp -- see coop/dev/bury_drill_throw.h.

#include "coop/dev/bury_drill_throw.h"

#include "coop/element/death_seam.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/trash_roll.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bury/bury_throw_client.h"
#include "coop/world/bury/bury_throw_host.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/shovel_dirt.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::bury_drill_throw {
namespace {

namespace RV  = coop::rig_verdict;
namespace PS  = harness::autotest::peer_signal;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace OI  = ue_wrap::object_index;
namespace H   = ue_wrap::dirthole_hole;
namespace SD  = ue_wrap::shovel_dirt;
namespace DS  = coop::element::death_seam;
namespace sg  = ue_wrap::script_gate;
namespace BTC = coop::bury_throw_client;
namespace BTH = coop::bury_throw_host;

constexpr const char* kTag = "bury-drill";
constexpr const char* kRestMark = "bury_throw_rest";   // the host's: where its ball was born, where it ended, and how, as one line
constexpr const char* kBornMark = "bury_throw_born";   // the host's: its ball was born (a throw was granted)
constexpr float kRestCmPerS = 5.f;                      // a ball slower than this is at rest
constexpr int kRestPolls = 8;                           // consecutive host polls at rest (the settle of a body, not a wait on a verdict)
constexpr uint32_t kEndTicks = 2;                       // an end within this many pump ticks of the ball's (about a frame each) is "with" it
constexpr uint32_t kSettleTicks = kEndTicks + 1;        // the ticks the host waits after the ball's end for the ends that go with it
constexpr float kPileNearCm = 100.f;                    // a chip pile this near the ball's last place is the ball's
constexpr size_t kNotifyMax = 12;
constexpr size_t kAppliedMax = 16;                      // the swing_pile arm's pile applies kept until the host says where its ball ended
constexpr const char* kPlaceMark = "bury_throw_place";  // the host's: where its ball last stood, and whether a chip pile new since the grant stands near it

// The dig montage's notify body, watched on the local player for the order of the swing's notifies (the lane's own watch of it is
// coop/world/bury/bury_dig_client, which reads only "dig").
UE_FACT_FN(kRowNotify, "bury_drill", L"mainPlayer_C", L"OnNotifyBegin_810D1C624C726801D77BDDB22791052F", Declared);
constexpr int kTagNotify = 0x4244544E;   // 'BDTN'

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// ---- client ----

enum class Phase : uint8_t { Start, Wait, Done };
Phase g_phase = Phase::Start;
bool g_hooked = false, g_watched = false;
R::ParamOffset g_nameOff{L"NotifyName"};
uint64_t g_swingMs = 0;
struct Notify { std::wstring name; uint64_t ms; };
Notify g_notifies[kNotifyMax];
size_t g_notifyCount = 0;
bool g_endSeen = false, g_throwSeen = false, g_refused = false, g_digOpen = false;
Dig g_dig = Dig::Pending;
uint8_t g_refusedReason = 0;
uint32_t g_requestId = 0;
float g_place[3] = {}, g_vel[3] = {};
uint32_t g_holesAfter = 0;
ue_wrap::FVector g_thrower{};            // the client's own place and yaw at the throw: the frame the landing is said in
float g_yaw = 0.f;
bool g_frameRead = false, g_frameSaid = false;

// The swing_pile arm judges the swing's pile on this same measure: the pile's applies since the swing, and the host's mark of where its ball ended.
bool g_judgePile = false, g_placeKnown = false, g_hostPile = false;
ue_wrap::FVector g_hostPlace{};
struct PileApply { PileRoute route; uint32_t eid; ue_wrap::FVector at; };
PileApply g_applied[kAppliedMax];
size_t g_appliedCount = 0;

void Say(RV::Outcome o, const char* text) {
    g_phase = Phase::Done;
    RV::Say(kTag, o, "%s: %s", g_judgePile ? "swing_pile" : "throw_measure", text);
}

// A chip pile the client applied after the swing is the swing's own when it stands within kPileNearCm of where the host's ball ended. Decided
// at the first such apply: by a PropConvert, the ball's identity named the pile at its birth (the arm's PASS); by a PropSpawn, no seam did and the
// census carried it (the red's FAIL). True when it decided.
bool JudgeApply(const PileApply& a) {
    const float cm = Dist(a.at, g_hostPlace);
    if (cm > kPileNearCm) return false;
    char text[260];
    if (a.route == PileRoute::Convert) {
        std::snprintf(text, sizeof(text), "the client applied the swing's chip pile as a PropConvert of element %u, %.0f cm from the host ball's last place: "
                      "the ball's identity named it at the landing", a.eid, static_cast<double>(cm));
        Say(RV::Outcome::Pass, text);
    } else {
        std::snprintf(text, sizeof(text), "the client applied the swing's chip pile as a PropSpawn of element %u, %.0f cm from the host ball's last place: "
                      "no seam named it at the landing, so it came by the census", a.eid, static_cast<double>(cm));
        Say(RV::Outcome::Fail, text);
    }
    return true;
}

sg::Verdict OnNotifyPre(const sg::Call& call) {
    if (g_phase != Phase::Wait || !call.object || call.object != coop::players::Registry::Get().Local()) return sg::Verdict::Run;
    const int32_t off = g_nameOff.Of(call.function);
    if (off < 0 || !call.locals) return sg::Verdict::Run;
    R::FName n{};
    std::memcpy(&n, call.locals + off, sizeof(n));
    const std::wstring name = R::ToString(n);
    const uint64_t at = coop::net::NowMs() - g_swingMs;
    if (g_notifyCount < kNotifyMax) g_notifies[g_notifyCount++] = {name, at};
    if (name == L"end") g_endSeen = true;
    if (name == L"dig") g_digOpen = true;
    UE_LOGI("bury-drill: throw_measure: notify '%ls' %llu ms after the swing", name.c_str(), static_cast<unsigned long long>(at));
    return sg::Verdict::Run;
}

// The dig notify's body has run (its trace, the hole it makes and the dirt it loads are all in the one call): the shovel holds dirt or it does
// not. A dig that takes no ground loads none and the game's miss section ends the swing's montage, so no 'dirt' notify follows.
void OnNotifyPost(const sg::Call& call) {
    if (!g_digOpen || !call.object || call.object != coop::players::Registry::Get().Local()) return;
    g_digOpen = false;
    SD::Load load;
    const SD::State state = SD::Read(call.object, load);
    g_dig = state == SD::State::Loaded ? Dig::Dirt : state == SD::State::Empty ? Dig::NoDirt : Dig::Unread;
    UE_LOGI("bury-drill: throw_measure: the dig notify ran: the shovel %s, %llu ms after the swing",
            g_dig == Dig::Dirt ? "holds dirt" : g_dig == Dig::NoDirt ? "holds no dirt (the dig took no ground)" : "did not read",
            static_cast<unsigned long long>(coop::net::NowMs() - g_swingMs));
}

void OnThrow(uint32_t requestId, const float (&place)[3], const float (&vel)[3]) {
    if (g_phase != Phase::Wait) return;
    g_throwSeen = true;
    g_requestId = requestId;
    std::memcpy(g_place, place, sizeof(g_place));
    std::memcpy(g_vel, vel, sizeof(g_vel));
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FRotator rot{};
    g_frameRead = me && E::TryGetActorLocation(me, g_thrower) && E::TryGetActorRotation(me, rot);
    g_yaw = rot.Yaw;
    const double mag = std::sqrt(static_cast<double>(vel[0]) * vel[0] + static_cast<double>(vel[1]) * vel[1] + static_cast<double>(vel[2]) * vel[2]);
    UE_LOGI("bury-drill: throw_measure: the throw: request %u (0: not asked), from %.0f %.0f %.0f, NewVel %.0f %.0f %.0f, %.0f cm/s, %llu ms after the swing",
            requestId, static_cast<double>(place[0]), static_cast<double>(place[1]), static_cast<double>(place[2]), static_cast<double>(vel[0]),
            static_cast<double>(vel[1]), static_cast<double>(vel[2]), mag, static_cast<unsigned long long>(coop::net::NowMs() - g_swingMs));
}

void OnAnswer(uint32_t requestId, uint8_t reason) {
    if (g_phase != Phase::Wait || requestId != g_requestId || g_requestId == 0) return;
    g_refused = true;
    g_refusedReason = reason;
}

// The throw said in the thrower's own frame at the throw (forward along its yaw, right, up): where the ball was born, its NewVel, and where the
// host's ball ended. A landing that is fixed in this frame is what a stand can be placed by; said once per measure, whichever arm reads the end.
void SayFrame(const ue_wrap::FVector& landed) {
    if (g_frameSaid) return;
    g_frameSaid = true;
    if (!g_frameRead) {
        UE_LOGI("bury-drill: throw_measure: the thrower's frame: the client's place or yaw did not read at the throw");
        return;
    }
    const double a = static_cast<double>(g_yaw) * 3.14159265358979 / 180.0, c = std::cos(a), sn = std::sin(a);
    auto fwd = [&](double x, double y) { return x * c + y * sn; };
    auto right = [&](double x, double y) { return -x * sn + y * c; };
    const double bx = g_place[0] - g_thrower.X, by = g_place[1] - g_thrower.Y, lx = landed.X - g_thrower.X, ly = landed.Y - g_thrower.Y;
    const double off = std::atan2(right(lx, ly), fwd(lx, ly)) * 180.0 / 3.14159265358979;
    UE_LOGI("bury-drill: throw_measure: the thrower's frame (yaw %.1f, at %.0f %.0f %.0f): born %.0f forward %.0f right %.0f up; NewVel %.0f forward "
            "%.0f right %.0f up; landed %.0f forward %.0f right %.0f up, %.0f cm horizontal, %.0f degrees right of the facing",
            static_cast<double>(g_yaw), static_cast<double>(g_thrower.X), static_cast<double>(g_thrower.Y), static_cast<double>(g_thrower.Z), fwd(bx, by),
            right(bx, by), static_cast<double>(g_place[2] - g_thrower.Z), fwd(g_vel[0], g_vel[1]), right(g_vel[0], g_vel[1]), static_cast<double>(g_vel[2]),
            fwd(lx, ly), right(lx, ly), static_cast<double>(landed.Z - g_thrower.Z), std::sqrt(lx * lx + ly * ly), off);
}

// The host's mark of where its ball last stood, parsed: its place, whether a chip pile new since the grant stands near it, and the route its
// ball's id came by ("birth", "census" or "none"). False while the mark is absent; `parsed` false when it is present and does not parse.
bool ReadPlaceMark(ue_wrap::FVector& at, bool& pile, bool& parsed, std::string& route) {
    std::string mark;
    if (!PS::Peek(kPlaceMark, mark)) return false;
    const char* s = mark.c_str();
    char* stop = nullptr;
    at.X = std::strtof(s, &stop);
    at.Y = std::strtof(stop, &stop);
    at.Z = std::strtof(stop, &stop);
    const char* const flagAt = stop;
    pile = std::strtol(flagAt, &stop, 10) != 0;
    parsed = stop != flagAt;
    while (*stop == ' ') ++stop;
    route = stop;
    parsed = parsed && !route.empty();
    return true;
}

void SayMeasured(const std::string& host) {
    std::string order;
    for (size_t i = 0; i < g_notifyCount; ++i) {
        char one[96];
        std::snprintf(one, sizeof(one), "%s%ls@%llums", i ? " " : "", g_notifies[i].name.c_str(), static_cast<unsigned long long>(g_notifies[i].ms));
        order += one;
    }
    const double mag = std::sqrt(static_cast<double>(g_vel[0]) * g_vel[0] + static_cast<double>(g_vel[1]) * g_vel[1] + static_cast<double>(g_vel[2]) * g_vel[2]);
    UE_LOGI("bury-drill: throw_measure: measured: notifies [%s]; the throw %u from %.0f %.0f %.0f with NewVel %.0f %.0f %.0f (%.0f cm/s); holes born "
            "after the swing %u (the dig's own is one); the host's ball: %s",
            order.c_str(), g_requestId, static_cast<double>(g_place[0]), static_cast<double>(g_place[1]), static_cast<double>(g_place[2]),
            static_cast<double>(g_vel[0]), static_cast<double>(g_vel[1]), static_cast<double>(g_vel[2]), mag, g_holesAfter, host.c_str());
    g_phase = Phase::Done;
}

// ---- host ----

ue_wrap::CachedObjRef g_ball;
ue_wrap::FVector g_born{}, g_last{};
bool g_hostHooked = false, g_marked = false, g_ballSubscribed = false, g_holeSubscribed = false;
const char* g_ballRoute = nullptr;       // how the ball took its id, told by the roll lane: "birth" (clump_birth) or "census"; null: by neither yet
int g_restPolls = 0, g_polls = 0;
uint8_t g_slot = 0;
uint32_t g_ticks = 0;                    // net-pump ticks (PumpHost); the unit an end is placed in
bool g_ballEnded = false, g_ballStreamed = false, g_goneNoted = false;
uint32_t g_endTick = 0, g_goneTick = 0;
void* g_pile = nullptr;                  // the chip pile new since the grant nearest the ball's last place, within kPileNearCm
float g_pileCm = 0.f;
uint32_t g_pilesNear = 0;
ue_wrap::CachedObjRef g_target;           // the shovel_fill arm's hole: the one the thrown dirt is aimed into
ue_wrap::FVector g_targetAt{};

struct HolePlace { void* actor; ue_wrap::FVector at; };
std::vector<HolePlace> g_holes;          // the dirtholes standing at the last poll
struct HoleEnd { void* actor; uint32_t tick; bool placed; ue_wrap::FVector at; };
std::vector<HoleEnd> g_holeEnds;         // the dirtholes that ended since the grant
std::vector<void*> g_pilesBefore;        // the actorChipPile_C actors standing at the grant

void CollectPiles(std::vector<void*>& out) {
    out.clear();
    void* const cls = OI::ClassByName(L"actorChipPile_C");
    if (!cls) return;
    OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        if (!R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
    }, &out);
}

void SnapshotHoles() {
    g_holes.clear();
    std::vector<void*> live;
    H::LiveHoles(live);
    for (void* const hole : live) {
        H::Hole h;
        if (H::Read(hole, h)) g_holes.push_back({hole, h.at});
    }
}

// The chip piles standing now that were not standing at the grant, nearest `from` within kPileNearCm: the ball's own conversion spawns its
// pile and ends itself in one run of its graph, so a pile new since the grant at the ball's last place is that conversion.
void ScanPiles(const ue_wrap::FVector& from) {
    struct Ctx { const std::vector<void*>* before; const ue_wrap::FVector* from; void* best; float bestCm; uint32_t count; } ctx{&g_pilesBefore, &from, nullptr, kPileNearCm, 0};
    void* const cls = OI::ClassByName(L"actorChipPile_C");
    if (!cls) return;
    OI::ForEachInstance(cls, [](void* p, void* obj, int32_t) {
        Ctx& c = *static_cast<Ctx*>(p);
        if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        if (std::find(c.before->begin(), c.before->end(), obj) != c.before->end()) return;
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(obj, at)) return;
        const float d = Dist(at, *c.from);
        if (d > kPileNearCm) return;
        ++c.count;
        if (d < c.bestCm) {
            c.bestCm = d;
            c.best = obj;
        }
    }, &ctx);
    g_pile = ctx.best;
    g_pileCm = ctx.bestCm;
    g_pilesNear = ctx.count;
}

// The roll lane's NoteBorn of the measured ball: the route its id and PropSpawn came by. The first is kept (a string literal of its caller).
void OnBallRoute(void* clump, const char* why) {
    if (clump && clump == g_ball.Raw() && !g_ballRoute) g_ballRoute = why;
}

void OnGrant(uint8_t slot, uint32_t requestId, void* ball, const ue_wrap::FVector& at, const ue_wrap::FVector& vel) {
    if (g_ball.Alive()) return;   // one throw is measured
    g_ball.Set(ball);
    g_ballRoute = nullptr;
    g_slot = slot;
    g_born = g_last = at;
    PS::Mark(kBornMark);
    CollectPiles(g_pilesBefore);
    SnapshotHoles();
    g_holeEnds.clear();
    UE_LOGI("bury-drill: throw_measure: the host granted request %u: ball %p born at %.0f %.0f %.0f with %.0f %.0f %.0f (%zu chip pile(s) and %zu "
            "hole(s) stand)", requestId, ball, static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z),
            static_cast<double>(vel.X), static_cast<double>(vel.Y), static_cast<double>(vel.Z), g_pilesBefore.size(), g_holes.size());
}

// The engine's end of the ball (death_seam: the actor's EndPlay, destroyed or streamed out). The pile its conversion spawned stands by now.
void OnBallEnd(const DS::ActorEnd& end) {
    if (g_ballEnded || !g_ball.Raw() || end.actor != g_ball.Raw() || end.actorIndex != g_ball.Idx()) return;
    g_ballEnded = true;
    g_ballStreamed = end.streamedOut;
    g_endTick = g_ticks;
    ScanPiles(g_last);
}

void OnHoleEnd(const DS::ActorEnd& end) {
    if (g_slot == 0 || g_marked) return;
    HoleEnd e{end.actor, g_ticks, false, {}};
    for (const HolePlace& h : g_holes)
        if (h.actor == end.actor) {
            e.placed = true;
            e.at = h.at;
        }
    g_holeEnds.push_back(e);
}

// The two end subscriptions, asked again each poll until each takes (a class name the engine cannot resolve yet answers false).
void Subscribe() {
    if (!g_ballSubscribed) g_ballSubscribed = DS::Install() && DS::SubscribeClass(L"prop_dirtball_C", &OnBallEnd);
    if (!g_holeSubscribed) g_holeSubscribed = DS::Install() && DS::SubscribeClass(L"dirthole_C", &OnHoleEnd);
}

// How the ball ended, said for the mark: the end of play the engine told, the dirtholes that ended with it, the chip pile new beside it.
std::string CauseText(bool ballGone) {
    char buf[420];
    std::string out;
    if (g_ballEnded) {
        std::snprintf(buf, sizeof(buf), "the engine's end of play: %s, told at pump tick %u", g_ballStreamed ? "streamed out" : "destroyed", g_endTick);
    } else if (ballGone) {
        std::snprintf(buf, sizeof(buf), "the ball is gone and the end seam told no end of it (subscribed: ball %s, hole %s)",
                      g_ballSubscribed ? "yes" : "no", g_holeSubscribed ? "yes" : "no");
    } else {
        std::snprintf(buf, sizeof(buf), "no end: the ball came to rest and still stands");
    }
    out = buf;
    if (!g_ballEnded) return out;
    int withBall = 0;
    for (const HoleEnd& h : g_holeEnds) {
        const int apart = static_cast<int>(h.tick) - static_cast<int>(g_endTick);
        if (apart < -static_cast<int>(kEndTicks) || apart > static_cast<int>(kEndTicks)) continue;
        ++withBall;
        if (h.placed)
            std::snprintf(buf, sizeof(buf), "; dirthole_C %p ended %d tick(s) from it, at %.0f %.0f %.0f, %.0f cm from the ball's last place", h.actor, apart,
                          static_cast<double>(h.at.X), static_cast<double>(h.at.Y), static_cast<double>(h.at.Z), static_cast<double>(Dist(h.at, g_last)));
        else
            std::snprintf(buf, sizeof(buf), "; dirthole_C %p ended %d tick(s) from it, not among the holes standing at the last poll", h.actor, apart);
        out += buf;
    }
    if (withBall == 0) out += "; no dirthole_C ended within two ticks of it";
    if (g_pile)
        std::snprintf(buf, sizeof(buf), "; actorChipPile_C %p, new since the grant, stands %.0f cm from its last place (%u such within %.0f cm)", g_pile,
                      static_cast<double>(g_pileCm), g_pilesNear, static_cast<double>(kPileNearCm));
    else
        std::snprintf(buf, sizeof(buf), "; no actorChipPile_C new since the grant stands within %.0f cm of its last place", static_cast<double>(kPileNearCm));
    out += buf;
    return out;
}

// The shovel_fill arm's target hole at the ball's end: whether it ended with the ball, and how far the ball's last place is from it. The
// closing token is what the client reads (EndMark); a ball that never ended leaves the hole standing.
constexpr const char* kTargetEndedTok = " [target-ended]";
constexpr const char* kTargetStandsTok = " [target-stands]";

std::string TargetText() {
    if (!g_target.Raw()) return std::string();
    bool ended = false;
    if (g_ballEnded)
        for (const HoleEnd& h : g_holeEnds) {
            const int apart = static_cast<int>(h.tick) - static_cast<int>(g_endTick);
            if (h.actor == g_target.Raw() && apart >= -static_cast<int>(kEndTicks) && apart <= static_cast<int>(kEndTicks)) ended = true;
        }
    const ue_wrap::FVector d{g_last.X - g_targetAt.X, g_last.Y - g_targetAt.Y, 0.f};
    char buf[200];
    std::snprintf(buf, sizeof(buf), "; target hole %p %s, %.0f cm horizontal from the ball's last place", g_target.Raw(), ended ? "ended with it" : "stands",
                  std::sqrt(static_cast<double>(d.X) * d.X + static_cast<double>(d.Y) * d.Y));
    return std::string(buf) + (ended ? kTargetEndedTok : kTargetStandsTok);
}

void MarkRest(const char* how, const std::string& cause) {
    ue_wrap::FVector thrower{};
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(g_slot);
    const bool read = rp && rp->valid() && E::TryGetActorLocation(rp->GetActor(), thrower);
    const float dx = g_last.X - thrower.X, dy = g_last.Y - thrower.Y, dz = g_last.Z - thrower.Z;
    char head[480];
    std::snprintf(head, sizeof(head),
                  "born %.0f %.0f %.0f; %s at %.0f %.0f %.0f after %d polls; thrower %.0f %.0f %.0f%s; from the thrower %.0f %.0f %.0f (%.0f cm, %.0f cm horizontal)",
                  static_cast<double>(g_born.X), static_cast<double>(g_born.Y), static_cast<double>(g_born.Z), how, static_cast<double>(g_last.X),
                  static_cast<double>(g_last.Y), static_cast<double>(g_last.Z), g_polls, static_cast<double>(thrower.X), static_cast<double>(thrower.Y),
                  static_cast<double>(thrower.Z), read ? "" : " (unread)", static_cast<double>(dx), static_cast<double>(dy), static_cast<double>(dz),
                  std::sqrt(static_cast<double>(dx) * dx + static_cast<double>(dy) * dy + static_cast<double>(dz) * dz),
                  std::sqrt(static_cast<double>(dx) * dx + static_cast<double>(dy) * dy));
    const char* const route = g_ballRoute ? g_ballRoute : "none";
    const std::string line = std::string(head) + "; " + cause + TargetText() + "; its id came by the " + route + " route";
    UE_LOGI("bury-drill: throw_measure: the host's ball: %s", line.c_str());
    char place[96];
    std::snprintf(place, sizeof(place), "%.2f %.2f %.2f %d %s", static_cast<double>(g_last.X), static_cast<double>(g_last.Y), static_cast<double>(g_last.Z),
                  g_pile ? 1 : 0, route);
    PS::Mark(kPlaceMark, place);   // before the rest mark, so a reader of that one finds this
    PS::Mark(kRestMark, line);
    g_marked = true;
}

}  // namespace

bool Arm() {
    if (g_phase == Phase::Wait) return true;
    if (g_phase == Phase::Done) return false;
    if (!g_hooked) {
        g_hooked = true;
        BTC::SetThrowHook(&OnThrow);
        BTC::SetAnswerHook(&OnAnswer);
    }
    if (!g_watched) g_watched = sg::WatchName(kRowNotify, kTagNotify, &OnNotifyPre, &OnNotifyPost);
    if (!g_watched || !sg::NameWatchLive(kRowNotify, kTagNotify)) return false;
    g_swingMs = coop::net::NowMs();
    g_phase = Phase::Wait;   // the notify watch and the throw hook read from the swing on
    UE_LOGI("bury-drill: throw_measure: the client's dig swing is the throw: hooks live before it");
    return true;
}

void TickClient() {
    if (g_phase != Phase::Wait) return;
    if (g_refused) {
        char why[120];
        std::snprintf(why, sizeof(why), "the host refused the throw, request %u, reason %u", g_requestId, static_cast<unsigned>(g_refusedReason));
        return Say(RV::Outcome::Invalid, why);
    }
    // The dig notify's body left no dirt on the shovel: the game plays its miss section, no 'dirt' or 'end' notify of the first montage comes and
    // nothing is thrown. Known at the dig notify, so said now.
    if (const char* const why = DigInvalidWhy()) return Say(RV::Outcome::Invalid, why);
    if (SwingEndedUnthrown()) return Say(RV::Outcome::Invalid, "the swing ended and the game never called throwShovelItem on a loaded shovel");
    if (g_throwSeen && g_requestId == 0) return Say(RV::Outcome::Invalid, "the throw was taken and not asked of the host (the red, or a read that failed)");
    if (g_judgePile) {
        ue_wrap::FVector at{};
        bool pile = false, parsed = false;
        std::string route;
        if (!g_throwSeen || g_placeKnown || !ReadPlaceMark(at, pile, parsed, route)) return;
        if (!parsed) return Say(RV::Outcome::Invalid, "the host's mark of where its ball ended does not parse");
        const float x = at.X, y = at.Y, z = at.Z;
        g_placeKnown = true;
        g_hostPlace = at;
        g_hostPile = pile;
        SayFrame(at);
        // The cause, not only its effect: the steady re-seed can also name a ball in flight, and its pile then lands as a PropConvert all the
        // same (bz15's red). The ball's end is its route's last chance, so the route is decided here.
        if (route != "birth") {
            char why[200];
            std::snprintf(why, sizeof(why), "the host's ball took its id by the %s route, not by clump_birth's drain of its birth (none: no route was told "
                          "before its end): the pile's route proves nothing", route.c_str());
            return Say(RV::Outcome::Fail, why);
        }
        UE_LOGI("bury-drill: swing_pile: the host's ball ended at %.0f %.0f %.0f, %s; %zu chip pile apply(ies) wait on it", static_cast<double>(x),
                static_cast<double>(y), static_cast<double>(z), g_hostPile ? "a chip pile new since the grant stands within 100 cm" : "no chip pile new since the grant stands near it",
                g_appliedCount);
        if (!g_hostPile) return Say(RV::Outcome::Invalid, "the host's ball made no chip pile (it filled a hole, or came to rest): nothing for the client to see");
        for (size_t i = 0; i < g_appliedCount; ++i)
            if (JudgeApply(g_applied[i])) return;
        return;
    }
    std::string host;
    if (!g_throwSeen || !PS::Peek(kRestMark, host)) return;
    ue_wrap::FVector at{};
    bool pile = false, parsed = false;
    std::string route;
    if (ReadPlaceMark(at, pile, parsed, route) && parsed) SayFrame(at);   // the place mark is left before the rest mark
    SayMeasured(host);
}

void SetJudgePile() { g_judgePile = true; }

void NotePileApplied(PileRoute route, uint32_t eid, void* actor) {
    if (!g_judgePile || g_phase != Phase::Wait || !actor) return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(actor, at)) return;
    UE_LOGI("bury-drill: swing_pile: the client applied a chip pile by a %s: element %u at %.0f %.0f %.0f, %llu ms after the swing",
            route == PileRoute::Convert ? "PropConvert" : "PropSpawn", eid, static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z),
            static_cast<unsigned long long>(coop::net::NowMs() - g_swingMs));
    const PileApply a{route, eid, at};
    if (g_placeKnown) {
        JudgeApply(a);
        return;
    }
    if (g_appliedCount < kAppliedMax) g_applied[g_appliedCount++] = a;
}

void OnHoleBorn() {
    if (g_phase == Phase::Wait) ++g_holesAfter;
}

bool ThrowSeen() { return g_throwSeen; }

uint32_t ThrowRequestId() { return g_requestId; }

const char* DigInvalidWhy() {
    switch (g_dig) {
    case Dig::NoDirt: return "the swing's dig took no ground, so it threw nothing";
    case Dig::Unread: return "the shovel's dirt did not read after the swing's dig notify";
    default:          return nullptr;
    }
}

bool SwingEndedUnthrown() { return g_endSeen && !g_throwSeen; }

bool ThrowRefused(uint8_t& reason) {
    reason = g_refusedReason;
    return g_refused;
}

bool BallBorn() {
    std::string unused;
    return PS::Peek(kBornMark, unused);
}

bool EndMark(bool& targetEnded, std::string& text) {
    if (!PS::Peek(kRestMark, text)) return false;
    ue_wrap::FVector at{};
    bool pile = false, parsed = false;
    std::string route;
    if (ReadPlaceMark(at, pile, parsed, route) && parsed) SayFrame(at);   // shovel_fill's landing in its frame, against the constants it aims by
    targetEnded = text.find(kTargetEndedTok) != std::string::npos;
    return true;
}

void SetTargetHole(void* hole) {
    g_target.Set(hole);
    H::Hole h;
    if (hole && H::Read(hole, h)) g_targetAt = h.at;
}

void PumpHost() {
    ++g_ticks;
    if (g_slot == 0 || g_marked || !g_ball.Alive()) return;
    ue_wrap::FVector at{};
    if (E::TryGetActorLocation(g_ball.Get(), at)) g_last = at;   // the last place the ball was read standing: an end is placed there
}

bool TickHost(uint64_t) {
    if (!g_hostHooked) {
        g_hostHooked = true;
        BTH::SetGrantHook(&OnGrant);
        coop::trash_roll::dev::SetBornObserver(&OnBallRoute);
    }
    Subscribe();
    if (g_marked) return true;
    if (g_slot == 0 && !g_ball.Alive()) return false;
    void* const ball = g_ball.Get();
    if (!ball) {   // the ball ended (a clump that lands turns into a pile): the ends that go with it are told within a few ticks
        if (!g_ballEnded && !g_goneNoted) {
            g_goneNoted = true;
            g_goneTick = g_ticks;
        }
        if (g_ticks - (g_ballEnded ? g_endTick : g_goneTick) < kSettleTicks) return false;
        MarkRest("ended (the actor is gone)", CauseText(true));
        return true;
    }
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(ball, at)) return false;
    ++g_polls;
    g_last = at;
    SnapshotHoles();
    const ue_wrap::FVector v = E::GetActorVelocity(ball);
    const double speed = std::sqrt(static_cast<double>(v.X) * v.X + static_cast<double>(v.Y) * v.Y + static_cast<double>(v.Z) * v.Z);
    UE_LOGI("bury-drill: throw_measure: host poll %d: ball at %.0f %.0f %.0f, %.0f cm/s", g_polls, static_cast<double>(at.X), static_cast<double>(at.Y),
            static_cast<double>(at.Z), speed);
    g_restPolls = speed < kRestCmPerS ? g_restPolls + 1 : 0;
    if (g_restPolls < kRestPolls) return false;
    MarkRest("at rest", CauseText(false));
    return true;
}

void OnDisconnect() {
    g_hostHooked = false;   // the next session re-installs the grant hook and the roll lane's observer (another drill may have cleared it)
    g_phase = Phase::Start;
    g_swingMs = 0;
    g_notifyCount = 0;
    g_endSeen = g_throwSeen = g_refused = g_digOpen = false;
    g_dig = Dig::Pending;
    g_refusedReason = 0;
    g_requestId = 0;
    std::memset(g_place, 0, sizeof(g_place));
    std::memset(g_vel, 0, sizeof(g_vel));
    g_holesAfter = 0;
    g_frameRead = g_frameSaid = false;
    g_judgePile = g_placeKnown = g_hostPile = false;
    g_hostPlace = ue_wrap::FVector{};
    g_appliedCount = 0;
    g_ball.Reset();
    g_ballRoute = nullptr;
    g_born = g_last = ue_wrap::FVector{};
    g_marked = false;
    g_restPolls = g_polls = 0;
    g_slot = 0;
    g_ticks = 0;
    g_ballEnded = g_ballStreamed = g_goneNoted = false;
    g_endTick = g_goneTick = 0;
    g_pile = nullptr;
    g_pileCm = 0.f;
    g_pilesNear = 0;
    g_target.Reset();
    g_targetAt = ue_wrap::FVector{};
    g_holes.clear();
    g_holeEnds.clear();
    g_pilesBefore.clear();
}

}  // namespace coop::dev::bury_drill_throw
