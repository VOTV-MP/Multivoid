// harness/autotest/ground_hose_drill_forge.cpp -- the garden hose drill's forge arm: a client sends routes the host's judge
// must refuse, each for its own reason, and lay none. See autotest_ground_hose.cpp and ground_hose_drill.h.
//
// The forged records are the client's alone: DevSendIntent sends them as a client's lane would send a hose, nothing checked
// before the wire. The host's judge (coop/world/ground_hose_judge) names the first check a route fails, in a fixed order, so
// each forgery fails ONE check: its sender is by it, the faucet holds no hose, the key is free, and only its own field is
// wrong. With the red arm no_judge on the host every check passes and the routes are laid.

#include "ground_hose_drill.h"

#include "disc_drills.h"   // co-located private header (src tree, not include/)

#include "coop/world/ground_hose_sync.h"

#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace harness::autotest::ground_hose_drill {
namespace {

namespace H = ue_wrap::ground_hose;
namespace S = coop::ground_hose_sync;
using SaveRecord = ue_wrap::save_record::SaveRecord;
using Point = std::array<float, 3>;
using disc_drill::OnGameThread;

constexpr const wchar_t* kStartKey = L"mvdrill_forge_start";
constexpr const wchar_t* kStepKey = L"mvdrill_forge_step";
constexpr const wchar_t* kSprinklerKey = L"mvdrill_forge_sprinkler";
// The hose's own laying step is 50 cm and the host allows eight of them between two points: one point 300 cm from the
// connector, and a step of 450 cm, are past what a walked hose makes (coop/world/ground_hose_judge).
constexpr float kStartAwayCm = 300.f;
constexpr float kStepCm = 450.f;

// A route as a client would send it: the host's class, its own key, the points and the two ends' keys.
SaveRecord Route(const wchar_t* key, const std::vector<Point>& pts, const std::wstring& faucetKey, const std::wstring& sprinklerKey) {
    SaveRecord r;
    r.className = L"groundHose_C";
    r.key = key;
    r.xform = {0.f, 0.f, 0.f, 1.f, pts.front()[0], pts.front()[1], pts.front()[2], 1.f, 1.f, 1.f};
    r.vectors = {pts};
    r.names = {{faucetKey, sprinklerKey}};
    return r;
}

size_t Idx(S::Refusal why) { return static_cast<size_t>(why); }

}  // namespace

bool ForgeFixture(Fix& fx) {
    OnGameThread([&] {
        fx.fkAt = Near(100.f, 0.f);
        fx.fk = SpawnFaucet(L"", fx.fkAt);
        // A prop that is no sprinkler, with a key a sprinkler end can name. A bucket: its `upd()` takes no argument, so with
        // the judge off the hose's own call to a sprinkler's `upd()` lands there harmlessly.
        fx.box = SpawnProp(kBucketPath, Near(250.f, 80.f));
    });
    if (fx.fk.empty() || fx.fk == L"None" || fx.box.empty()) return Invalid("a faucet and a prop could not be made");
    // The connector is read in a later task: the faucet is in the object index only once the drain after its birth ran.
    bool read = false;
    OnGameThread([&] {
        void* f = Faucet(fx.fk);
        read = f && H::FaucetConnector(f, fx.connector);
    });
    return read || Invalid("the faucet's connector could not be read");
}

bool ForgeClient(const Fix& fx) {
    const ue_wrap::FVector c = fx.connector;
    const Point at{c.X, c.Y, c.Z};
    const std::vector<SaveRecord> forged = {
        // The first point is far from the faucet's connector, then walks to it in small steps.
        Route(kStartKey, {{c.X + kStartAwayCm, c.Y, c.Z}, {c.X + kStartAwayCm / 2, c.Y, c.Z}, at}, fx.fk, L"None"),
        // The first point is at the connector, the second a step past what a walked hose makes.
        Route(kStepKey, {at, {c.X, c.Y + kStepCm, c.Z}}, fx.fk, L"None"),
        // Right in every field but one: the sprinkler end names a prop that is no sprinkler.
        Route(kSprinklerKey, {at, {c.X + 100.f, c.Y, c.Z}}, fx.fk, fx.box),
    };
    for (const SaveRecord& rec : forged) {
        if (!Until("the transport to take a forged route", kBoundSec, [&] {
                bool sent = false;
                OnGameThread([&] { sent = S::DevSendIntent(rec); });
                return sent;
            }))
            return false;
    }
    // The routes are sent: the host settles on their count, then reads what it refused, once.
    return Act("forge", false, false, nullptr);
}

bool ForgeHost(const Counters& before) {
    return Judge(
        "forge", "the host refuses each forged route by its reason and lays none", IntentsHandled,
        [&] {
            const Counters c = S::ReadCounters();
            return c.routesLaid == before.routesLaid && c.refused[Idx(S::Refusal::BadStart)] > before.refused[Idx(S::Refusal::BadStart)] &&
                   c.refused[Idx(S::Refusal::BadStep)] > before.refused[Idx(S::Refusal::BadStep)] &&
                   c.refused[Idx(S::Refusal::NotSprinkler)] > before.refused[Idx(S::Refusal::NotSprinkler)];
        },
        [&] {
            const Counters c = S::ReadCounters();
            return "routes laid +" + std::to_string(c.routesLaid - before.routesLaid) + ", refused: first point +" +
                   std::to_string(c.refused[Idx(S::Refusal::BadStart)] - before.refused[Idx(S::Refusal::BadStart)]) + ", step +" +
                   std::to_string(c.refused[Idx(S::Refusal::BadStep)] - before.refused[Idx(S::Refusal::BadStep)]) +
                   ", sprinkler end +" +
                   std::to_string(c.refused[Idx(S::Refusal::NotSprinkler)] - before.refused[Idx(S::Refusal::NotSprinkler)]) +
                   ", all refused +" + std::to_string(RefusedTotal(c) - RefusedTotal(before));
        });
}

}  // namespace harness::autotest::ground_hose_drill
