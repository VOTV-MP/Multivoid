// harness/autotest/ground_hose_drill_forge.cpp -- the garden hose drill's forge arm: a client sends routes the host's judge
// must refuse, each for its own reason, and lay none; the host answers each; and a client's refused re-lay of the host's own
// hose is undone on the client by the host's answer. See autotest_ground_hose.cpp and ground_hose_drill.h.
//
// The forged records are the client's alone: DevSendIntent sends them as a client's lane would send a hose, nothing checked
// before the wire. The host's judge (coop/world/ground_hose_judge) names the first check a route fails, in a fixed order, so
// each forgery fails ONE check: its sender is by it, the faucet holds no hose, the key is free, and only its own field is
// wrong. With the red arm no_judge on the host every check passes and the routes are laid. The legs, in the one order:
//   hose    the host lays a hose on a faucet far from both players; the client is laid it (its copy is the host's truth).
//   forge   the four forged routes: the host refuses each by its reason, lays none, and answers each, none dropped.
//   relay   the client re-lays its copy of the host's hose (its own lane sends the route): the host refuses it, leaves its
//           hose as it was and answers; the sender's intent budget is four at once and one each two seconds, so the
//           refusal may be the budget's, and it is answered with the same word.
//   answer  the client's copy is the host's hose again, its refused edit undone by the answer.

#include "ground_hose_drill.h"

#include "disc_drills.h"   // co-located private header (src tree, not include/)

#include "coop/world/ground_hose_sync.h"

#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <array>
#include <cmath>
#include <cstdio>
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
constexpr const wchar_t* kLongKey = L"mvdrill_forge_long";
constexpr const wchar_t* kHoseKey = L"mvdrill_forge_hose";
// The hose's own laying step is 50 cm and the host allows eight of them between two points: one point 300 cm from the
// connector, and a step of 450 cm, are past what a walked hose makes (coop/world/ground_hose_judge).
constexpr float kStartAwayCm = 300.f;
constexpr float kStepCm = 450.f;
// The host's hose stands this far from both players: past a sender's reach of a hose's end and of its nearest point.
constexpr float kFarCm = 2500.f;
// The client's re-lay moves the hose's last point this far, over its own step.
constexpr float kRelayMoveCm = 100.f;
// A point read back from a hose is the float it was laid with: this is the slack of a compare.
constexpr float kSameCm = 0.5f;
constexpr size_t kForged = 4;   // the forged routes the forge leg sends, each answered

// The end of the host's hose as the host laid it (the host's side) and as the client was laid it (the client's side).
Point g_hostEnd{};
Point g_truthEnd{};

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

// One point more than the host takes of a client, every step a short one, the first at the faucet's connector.
std::vector<Point> LongRoute(const ue_wrap::FVector& c) {
    std::vector<Point> pts;
    for (size_t i = 0; i <= S::kMaxRoutePoints; ++i) pts.push_back({c.X, c.Y + (i % 2 ? 100.f : 0.f), c.Z});
    return pts;
}

size_t Idx(S::Refusal why) { return static_cast<size_t>(why); }

uint32_t Since(const Counters& c, const Counters& before, S::Refusal why) { return c.refused[Idx(why)] - before.refused[Idx(why)]; }

// The last point of the hose under `key` here; false when there is no such hose.
bool LastPoint(const std::wstring& key, Point& out) {
    void* h = HoseByKey(key);
    SaveRecord rec;
    if (!h || !H::Capture(h, rec) || rec.vectors.empty() || rec.vectors[0].empty()) return false;
    out = rec.vectors[0].back();
    return true;
}

bool Same(const Point& a, const Point& b) {
    return std::fabs(a[0] - b[0]) <= kSameCm && std::fabs(a[1] - b[1]) <= kSameCm && std::fabs(a[2] - b[2]) <= kSameCm;
}

std::string Text(const Point& p) {
    char b[80];
    std::snprintf(b, sizeof(b), "(%.1f, %.1f, %.1f)", p[0], p[1], p[2]);
    return b;
}

}  // namespace

bool ForgeFixture(Fix& fx) {
    OnGameThread([&] {
        fx.fkAt = Near(100.f, 0.f);
        fx.fk = SpawnFaucet(L"", fx.fkAt);
        // The faucet of the host's own hose, far from both players.
        fx.fk2At = Near(kFarCm, 0.f);
        fx.fk2 = SpawnFaucet(L"", fx.fk2At);
        // A prop that is no sprinkler, with a key a sprinkler end can name. A bucket: its `upd()` takes no argument, so with
        // the judge off the hose's own call to a sprinkler's `upd()` lands there harmlessly.
        fx.box = SpawnProp(kBucketPath, Near(250.f, 80.f));
    });
    if (fx.fk.empty() || fx.fk == L"None" || fx.fk2.empty() || fx.fk2 == L"None" || fx.fk == fx.fk2 || fx.box.empty())
        return Invalid("two faucets and a prop could not be made");
    // The faucet is in the object index only once the drain after its birth ran, which a later task does not promise: wait
    // until the index's backlog is empty and the connector reads.
    return UntilGame("the faucet's connector readable", kBoundSec, [&] {
        if (!ue_wrap::object_index::IsSeeded() || ue_wrap::object_index::Backlog() != 0) return false;
        void* f = Faucet(fx.fk);
        return f && H::FaucetConnector(f, fx.connector);
    });
}

bool ForgeCopyFaucet(const Fix& fx) {
    std::wstring mine;
    OnGameThread([&] { mine = SpawnFaucet(fx.fk2, fx.fk2At); });
    if (mine != fx.fk2) return Invalid("this peer's faucet did not take the host's key");
    // The host lays its hose on the faucet by its key: it must be findable here before the host does.
    return UntilGame("the host's faucet in the object index here", kBoundSec, [&] { return Faucet(fx.fk2) != nullptr; });
}

// ---- the legs: the host's half ---------------------------------------------------------------------------------------

bool ForgeHost(const Fix& fx, const Counters& before) {
    // hose: the host's hose on its far faucet, by its record; the client must be laid it.
    if (!Act("hose", true, true, [&] {
            void* h = LayHose(kHoseKey, Faucet(fx.fk2), nullptr);
            if (!h) return Invalid("the host's hose could not be laid");
            SaveRecord rec;
            if (!H::Capture(h, rec) || rec.vectors.empty() || rec.vectors[0].empty())
                return Invalid("the host's hose could not be read");
            g_hostEnd = rec.vectors[0].back();
            return TiedHose(h, fx.fk2, L"") || Fail("hose", "the host's hose is not tied right after the host laid it");
        }))
        return false;

    // forge: every route refused by its reason, none laid, each answered, and no answer dropped.
    if (!Judge(
            "forge", "the host refuses each forged route by its reason, lays none, and answers each", IntentsAnswered,
            [&] {
                const Counters c = S::ReadCounters();
                return c.routesLaid == before.routesLaid && Since(c, before, S::Refusal::BadStart) == 1 &&
                       Since(c, before, S::Refusal::BadStep) == 1 && Since(c, before, S::Refusal::NotSprinkler) == 1 &&
                       Since(c, before, S::Refusal::TooLong) == 1 && RefusedTotal(c) - RefusedTotal(before) == kForged &&
                       c.answersSent - before.answersSent == kForged && c.answersDropped == before.answersDropped;
            },
            [&] {
                const Counters c = S::ReadCounters();
                return "routes laid +" + std::to_string(c.routesLaid - before.routesLaid) + ", refused: first point +" +
                       std::to_string(Since(c, before, S::Refusal::BadStart)) + ", step +" +
                       std::to_string(Since(c, before, S::Refusal::BadStep)) + ", sprinkler end +" +
                       std::to_string(Since(c, before, S::Refusal::NotSprinkler)) + ", too long +" +
                       std::to_string(Since(c, before, S::Refusal::TooLong)) + ", all refused +" +
                       std::to_string(RefusedTotal(c) - RefusedTotal(before)) + "; answers sent +" +
                       std::to_string(c.answersSent - before.answersSent) + ", dropped +" +
                       std::to_string(c.answersDropped - before.answersDropped);
            }))
        return false;

    // relay: the client's re-lay of the host's hose is refused and answered, and the host's hose is as it was.
    if (!Judge(
            "relay", "the host refuses the client's re-lay of its hose, leaves it as it was, and answers", IntentsAnswered,
            [&] {
                const Counters c = S::ReadCounters();
                Point now{};
                return c.routesLaid == before.routesLaid && RefusedTotal(c) - RefusedTotal(before) == kForged + 1 &&
                       c.answersSent - before.answersSent == kForged + 1 && c.answersDropped == before.answersDropped &&
                       LastPoint(kHoseKey, now) && Same(now, g_hostEnd);
            },
            [&] {
                const Counters c = S::ReadCounters();
                Point now{};
                const bool read = LastPoint(kHoseKey, now);
                return "routes laid +" + std::to_string(c.routesLaid - before.routesLaid) + ", all refused +" +
                       std::to_string(RefusedTotal(c) - RefusedTotal(before)) + ", answers sent +" +
                       std::to_string(c.answersSent - before.answersSent) + ", dropped +" +
                       std::to_string(c.answersDropped - before.answersDropped) + "; the host's hose ends at " +
                       (read ? Text(now) : std::string("(none)")) + ", laid at " + Text(g_hostEnd);
            }))
        return false;

    // answer: the client has handled the host's words, and its copy is the host's hose again.
    return Act("answer", true, false, nullptr);
}

// ---- the legs: the client's half -------------------------------------------------------------------------------------

bool ForgeClient(const Fix& fx) {
    // hose: the host's hose is laid here, tied to the faucet this peer made under the host's key. Its end is the host's truth.
    if (!Judge("hose", "the host's hose is laid on the client, tied to its faucet", StatesHandled,
               [&] { return Tied(kHoseKey, fx.fk2, L""); }, [&] { return Reading(kHoseKey, fx.fk2, L""); }))
        return false;
    bool read = false;
    OnGameThread([&] { read = LastPoint(kHoseKey, g_truthEnd); });
    if (!read) return Invalid("this peer's copy of the host's hose could not be read");

    // forge: the four forged routes.
    const ue_wrap::FVector c = fx.connector;
    const Point at{c.X, c.Y, c.Z};
    const std::vector<SaveRecord> forged = {
        // The first point is far from the faucet's connector, then walks to it in small steps.
        Route(kStartKey, {{c.X + kStartAwayCm, c.Y, c.Z}, {c.X + kStartAwayCm / 2, c.Y, c.Z}, at}, fx.fk, L"None"),
        // The first point is at the connector, the second a step past what a walked hose makes.
        Route(kStepKey, {at, {c.X, c.Y + kStepCm, c.Z}}, fx.fk, L"None"),
        // Right in every field but one: the sprinkler end names a prop that is no sprinkler.
        Route(kSprinklerKey, {at, {c.X + 100.f, c.Y, c.Z}}, fx.fk, fx.box),
        // Right in every field but one: one point more than the host takes of a client.
        Route(kLongKey, LongRoute(c), fx.fk, L"None"),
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
    if (!Act("forge", false, false, nullptr)) return false;

    // relay: this player re-lays its copy of the host's hose, and the lane sends the route as it sends any change.
    if (!Act("relay", false, true, [&] {
            void* hose = HoseByKey(kHoseKey);
            void* faucet = Faucet(fx.fk2);
            SaveRecord rec;
            if (!hose || !faucet || !H::Capture(hose, rec) || rec.vectors.empty() || rec.vectors[0].empty())
                return Invalid("this player's copy of the host's hose could not be re-laid");
            rec.vectors[0].back()[1] += kRelayMoveCm;
            if (!H::Apply(hose, rec, faucet, nullptr, ue_wrap::save_record::ClassLoad::Immediate))
                return Invalid("this player's copy of the host's hose would not take the re-lay");
            Point edited{};
            return (LastPoint(kHoseKey, edited) && !Same(edited, g_truthEnd)) ||
                   Fail("relay", "this player's copy is not changed right after its own re-lay");
        }))
        return false;

    // answer: the host's answer was laid here, and the copy is the host's hose again.
    return Judge(
        "answer", "the client's copy is the host's hose again, its refused re-lay undone by the host's answer",
        [](const Counters& c, uint32_t sent) { return StatesHandled(c, sent) && c.answersApplied >= 1; },
        [&] {
            Point now{};
            return LastPoint(kHoseKey, now) && Same(now, g_truthEnd);
        },
        [&] {
            Point now{};
            const bool read = LastPoint(kHoseKey, now);
            return "this player's hose ends at " + (read ? Text(now) : std::string("(none)")) + ", the host's at " +
                   Text(g_truthEnd) + "; answers applied " + std::to_string(S::ReadCounters().answersApplied);
        });
}

}  // namespace harness::autotest::ground_hose_drill
