// coop/dev/rows_drill_fur_grave_guest.cpp -- the murder kerfur's grave steps of the creature rows' drill, the guest's
// half: it reads its copy of the host's grave, walks to it with the director, holds a shovel or a rake and uses it on
// the copy as its player does, sends the asks no honest client sends, and counts what the dug-through grave left. See
// coop/dev/rows_drill.h.

#include "rows_drill_fur_internal.h"  // what the murder kerfur's steps share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/bury_drill_dig.h"
#include "coop/dev/director/aim_fan.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/props/scoop.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/world/murderfur_grave.h"

#include "harness/autotest/meet.h"
#include "harness/session_runtime.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_nav.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace coop::dev::rows_drill::detail {
namespace {

namespace ST  = coop::dev::drill_stage;
namespace CS  = coop::scoop;
namespace AFS = coop::ambient_fixture_sync;
namespace HI  = coop::hand_item;
namespace DH  = coop::dev::drill_hand;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
using ue_wrap::FVector;

constexpr float kReachCm = 180.f;   // the walk ends this near the grave
constexpr float kAwayCm = 2000.f;   // the walk away ends about this far from it
constexpr wchar_t kShovel[] = L"shovel", kShovelCls[] = L"prop_shovel_C";
constexpr wchar_t kRake[] = L"rake", kRakeCls[] = L"prop_rake_C";

FVector g_start{};        // where this player stood before its first walk
uint32_t g_askedMark = 0;  // the asks sent before the copy's timer was called
int g_seenGraves = 0;      // the graves here before the first census-end

// The grave nearest `at`, and how far it stands; null with no grave here.
void* NearestGrave(const FVector& at, float& dist) {
    void* best = nullptr;
    dist = -1.f;
    for (void* const g : InstancesOf(fur::kDigCls)) {
        FVector p{};
        if (!E::TryGetActorLocation(g, p)) continue;
        const float d = Cm(p, at);
        if (best && d >= dist) continue;
        best = g;
        dist = d;
    }
    return best;
}

// How far the grave's pivot is from points[3], the point of step 2; -1 when either does not read.
float PivotErr(void* grave) {
    void* const pivot = Property(grave, L"pivot");
    const int32_t off = R::FindPropertyOffset(R::ClassOf(grave), L"points");
    if (!pivot || off < 0) return -1.f;
    const uint8_t* const array = static_cast<const uint8_t*>(grave) + off;
    const uint8_t* data = nullptr;
    int32_t num = 0;
    std::memcpy(&data, array, sizeof(data));
    std::memcpy(&num, array + sizeof(data), sizeof(num));
    if (!data || num <= 3) return -1.f;
    FVector want{};
    std::memcpy(&want, data + 3 * sizeof(ue_wrap::FTransform) + 16, sizeof(want));  // its translation follows its quat
    return Cm(E::GetComponentRelativeLocation(pivot), want);
}

bool ReadAt(std::istringstream& args, FVector& at) { return static_cast<bool>(args >> at.X >> at.Y >> at.Z); }

std::string ViewOf(const FVector& at) {
    if (!ST::Frames(60)) return "INVALID no frames were counted before the grave's reading";
    int count = 0, step = -1;
    float dist = -1.f, pivot = -1.f;
    uint32_t runs = 0, number = 0;
    TU::OnGT([&] {
        count = static_cast<int>(InstancesOf(fur::kDigCls).size());
        runs = coop::murderfur_grave::RunsInScope();
        void* const g = NearestGrave(at, dist);
        if (!g) return;
        ReadInt(g, L"step", step);
        pivot = PivotErr(g);
        number = AFS::NumberOf(g);
    });
    return TU::Text("ok %d %d %.1f %.2f %u %u", count, step, dist, pivot, runs, number);
}

std::string Walk(const FVector& to, const char* what) {
    return harness::autotest::meet::WalkToPoint(TU::Tag(), to, kReachCm, what, /*keepHand=*/true)
               ? "ok"
               : std::string("INVALID the walk to ") + what + " failed";
}

// A point about twenty metres from the grave, on the side this player came from.
std::string Away(const FVector& grave) {
    FVector to{};
    bool found = false;
    TU::OnGT([&] {
        float dx = g_start.X - grave.X, dy = g_start.Y - grave.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 100.f) {
            dx = 1.f;
            dy = 0.f;
        } else {
            dx /= len;
            dy /= len;
        }
        const FVector want{grave.X + dx * kAwayCm, grave.Y + dy * kAwayCm, grave.Z};
        found = Me() && E::ProjectToNav(Me(), want, FVector{500.f, 500.f, 1000.f}, &to);
    });
    if (!found) return "INVALID no ground on the NavMesh away from the grave";
    const std::string walked = Walk(to, "the point away from the grave");
    if (walked != "ok") return walked;
    float dist = -1.f;
    TU::OnGT([&] {
        FVector p{};
        if (Me() && E::TryGetActorLocation(Me(), p)) dist = Cm(p, grave);
    });
    return dist > 1500.f ? std::string("ok") : TU::Text("INVALID the walk away ended %.0f cm from the grave", dist);
}

// The named item taken into the hand and announced to the host; `none` empties it.
std::string Hand(const std::string& tool) {
    if (tool == "none") {
        bool empty = false;
        TU::OnGT([&] { empty = DH::TakeIntoHandNow(L"None", nullptr) && !HI::LocalHandActor(); });
        return empty ? "ok" : "INVALID the hand was not emptied";
    }
    const bool rake = tool == "rake";
    const wchar_t* const cls = rake ? kRakeCls : kShovelCls;
    bool took = false;
    TU::OnGT([&] {
        const bool put = DH::TakeIntoHandNow(rake ? kRake : kShovel, cls);
        void* const hand = HI::LocalHandActor();
        took = put && hand && R::ClassNameOf(hand) == cls;
    });
    if (!took) return "INVALID a " + tool + " did not come into the hand";
    if (!TU::Poll("the tool announced to the host", 30, [cls] { return HI::OwnAnnounced(cls); }))
        return "INVALID the " + tool + " was never announced to the host";
    return "ok";
}

// The camera turned until this player's own look trace names the grave: the tool's use traces the same way.
std::string AimAt(const FVector& grave) {
    coop::director::AimFan fan;
    const uint64_t until = ::GetTickCount64() + 60000;
    while (::GetTickCount64() < until) {
        auto state = coop::director::AimFan::State::Failed;
        TU::OnGT([&] {
            float dist = -1.f;
            void* const g = NearestGrave(grave, dist);
            FVector at{};
            if (!Me() || !g || !E::TryGetActorLocation(g, at)) return;
            at.Z += 10.f;
            state = fan.Tick(Me(), at, E::ReadMainPlayerHitActor(Me()) == g);
        });
        if (state == coop::director::AimFan::State::Aimed) return "ok";
        if (state == coop::director::AimFan::State::Failed) break;
        if (!ST::Frames(1)) break;
    }
    return "INVALID this player's look trace never named the grave";
}

uint32_t Asked() {
    uint32_t n = 0;
    TU::OnGT([&] { n = CS::GetCounts().asked; });
    return n;
}

// The tool's own use on the copy, as the use key runs it: the asks it sent. The rake is let go once it has asked.
std::string Swing(const std::string& tool, const FVector& grave) {
    std::string said = Hand(tool);
    if (said != "ok") return said;
    said = AimAt(grave);
    if (said != "ok") return said;
    const uint32_t before = Asked();
    bool used = false;
    TU::OnGT([&] { used = Me() && coop::dev::bury_drill_dig::SwingShovel(Me()); });
    if (!used) return "INVALID the " + tool + "'s use did not run";
    if (!TU::Poll("the use reaching the grave", 30, [before] { return CS::GetCounts().asked > before; }))
        return "INVALID the " + tool + "'s use reached no grave";
    if (tool == "rake") {
        TU::OnGT([] {
            void* const hand = HI::LocalHandActor();
            void* const fn = hand ? R::FindDispatchFunctionCached(R::ClassOf(hand), L"playerHandRelease_RMB") : nullptr;
            ue_wrap::ParamFrame f(fn);
            if (fn && f.valid() && f.Set<void*>(L"player", Me())) ue_wrap::Call(hand, f);
        });
    }
    if (!ST::Frames(60)) return "INVALID no frames were counted after the use";
    return TU::Text("ok %u", Asked() - before);
}

// The copy's own dig timer run by hand.
std::string Attempt(const FVector& grave) {
    bool called = false;
    TU::OnGT([&] {
        float dist = -1.f;
        void* const g = NearestGrave(grave, dist);
        if (!g) return;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(g), L"attemptDigout"));
        g_askedMark = CS::GetCounts().asked;
        called = f.valid() && ue_wrap::Call(g, f);
    });
    return called ? "ok" : "INVALID the copy's attemptDigout did not run";
}

// A grave ask as this client sends one (`ask`), or the same bytes sent past it with any number (`wire`).
std::string Forge(uint32_t number, const FVector& at, const std::string& how) {
    bool sent = true;
    TU::OnGT([&] {
        if (how == "ask") {
            CS::AskGrave(number, at);
            return;
        }
        coop::net::ScoopAskPayload p{};
        p.elementId = number;
        p.x = at.X;
        p.y = at.Y;
        p.z = at.Z;
        p.what = coop::net::scoop_what::kGrave;
        coop::net::Session& s = harness::session_runtime::Session();
        sent = s.SendReliableToSlot(0, coop::net::ReliableKind::ScoopAsk, &p, sizeof(p));
    });
    return sent ? "ok" : "INVALID the forged ask was not sent";
}

std::string FixtureAt(const FVector& at) {
    if (!ST::Frames(60)) return "INVALID no frames were counted before the mound's reading";
    uint32_t number = 0;
    TU::OnGT([&] {
        for (void* const m : InstancesOf(L"susDirtHole_C")) {
            FVector p{};
            if (E::TryGetActorLocation(m, p) && Cm(p, at) < 100.f && AFS::NumberOf(m)) number = AFS::NumberOf(m);
        }
    });
    return TU::Text("ok %u", number);
}

std::string Ready() {
    bool held = false;
    TU::OnGT([&] {
        TU::Heal();
        if (Me()) E::TryGetActorLocation(Me(), g_start);
        held = fur::HoldAchievements();
    });
    return held ? "ok" : "INVALID the achievement watch is not live";
}

std::string Lost() {
    if (!TU::Poll("the census-end", 180, [] { return AFS::Read().censusEnds >= 1; }))
        return "INVALID the census-end never came";
    if (!ST::Frames(60)) return "INVALID no frames were counted after the census-end";
    int graves = 0;
    uint32_t holes = 0;
    int seen = 0;
    TU::OnGT([&] {
        graves = static_cast<int>(InstancesOf(fur::kDigCls).size());
        holes = fur::Holes();
        seen = g_seenGraves;
    });
    return TU::Text("ok %d %d %u", seen, graves, holes);
}

}  // namespace

void FurGraveNoteLoad() {
    static const bool wanted =
        coop::config::ResolveString(coop::config_registry::rows::rows_drill).find("furgravelost") != std::string::npos;
    if (!wanted || AFS::Read().censusEnds) return;
    g_seenGraves = (std::max)(g_seenGraves, static_cast<int>(InstancesOf(fur::kDigCls).size()));
}

std::string FurGraveGuest(int, const std::string& verb, std::istringstream& args) {
    if (verb != "grave") return {};
    std::string sub, tool, how;
    FVector at{};
    uint32_t number = 0;
    args >> sub;
    if (sub == "ready") return Ready();
    if (sub == "again") return Ready();
    if (sub == "stop") {
        TU::OnGT(fur::ReleaseAchievements);
        return "ok";
    }
    if (sub == "holes") {
        uint32_t n = 0;
        TU::OnGT([&] { n = fur::Holes(); });
        return TU::Text("ok %u", n);
    }
    if (sub == "asked") return TU::Text("ok %d", static_cast<int>(Asked() - g_askedMark));
    if (sub == "lost") return Lost();
    if (sub == "end") {
        if (!ST::Frames(120)) return "INVALID no frames were counted before the end's reading";
        int kerfurs = 0, graves = 0;
        uint32_t holes = 0;
        TU::OnGT([&] {
            kerfurs = fur::Read().count;
            graves = static_cast<int>(InstancesOf(fur::kDigCls).size());
            holes = fur::Holes();
        });
        return TU::Text("ok %d %u %d", kerfurs, holes, graves);
    }
    if (sub == "hand" && (args >> tool)) return Hand(tool);
    if (sub == "swing" && (args >> tool) && ReadAt(args, at)) return Swing(tool, at);
    if (sub == "forge" && (args >> number) && ReadAt(args, at) && (args >> how)) return Forge(number, at, how);
    if (!ReadAt(args, at)) return "INVALID no such grave command: " + sub;
    if (sub == "attempt") return Attempt(at);
    if (sub == "at") return ViewOf(at);
    if (sub == "approach") return Walk(at, "the grave");
    if (sub == "away") return Away(at);
    if (sub == "fixture") return FixtureAt(at);
    return "INVALID no such grave command: " + sub;
}

}  // namespace coop::dev::rows_drill::detail
