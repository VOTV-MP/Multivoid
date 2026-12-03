// harness/autotest/ground_hose_drill.h -- what the garden hose drill's files share (autotest_ground_hose.cpp,
// ground_hose_drill_common.cpp, ground_hose_drill_forge.cpp). Private to them: co-located under src/, not include/.
// Counts of the lane's own that a leg reads are `Counters` of coop/world/ground_hose_sync: the host's refusals and answers,
// the client's states received, waiting and applied, and its answers applied.
//
// A leg is one effect crossing. The peer that acts does its verb, waits for ITS lane to say it sent (a counter of the lane,
// coop/world/ground_hose_sync::Counters, rising: an event the lane always makes, withheld sends included), and marks how
// many it sent (`sent_<leg>`). The peer that judges waits for that mark, then for ITS lane to have handled that many (the
// host: routes laid, takes done and refusals; the client: the host's states received and none waiting for an end), and then
// reads the effect ONCE: present, the leg passes (`ok_<leg>`); absent, it says FAIL there and then. A bound only says
// INVALID. Whichever peer decides FAIL or INVALID leaves a mark that every wait of both peers watches, so no second verdict
// and no tail follows.

#pragma once

#include "coop/world/ground_hose_sync.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <functional>
#include <string>

namespace harness::autotest::ground_hose_drill {

using Counters = coop::ground_hose_sync::Counters;

inline constexpr const char* kTag = "ground-hose";
inline constexpr int kBoundSec = 60;    // a peer's word, the lane's own send, an index catching up: past it the leg is INVALID
inline constexpr int kWorldSec = 480;   // a world to stand and be announced

inline constexpr const wchar_t* kHostHose = L"mvdrill_hose_host";
inline constexpr const wchar_t* kClientHose = L"mvdrill_hose_client";
inline constexpr const wchar_t* kJoinHose = L"mvdrill_hose_join";   // the host's hose laid in a joiner's window (join arm)

// Which drill a run is: the chain of legs (green), the forged routes (forge), or the joiner's join set (join).
enum class Mode { Green, Forge, Join };
Mode ModeOfRun();

// This peer's ground_hose_red value.
std::string OwnRed();

// The arm the pair of reds names under `mode` (green, red_state, red_intent, forge, red_judge, join, red_join), said in every
// verdict line from here on; INVALID (said, false) when the pair is no arm of the mode.
bool SetArm(Mode mode, const std::string& hostRed, const std::string& clientRed);

// ---- the verdict ----------------------------------------------------------------------------------------------------

// Each says its verdict and leaves the mark both peers' waits watch. They return false.
bool Fail(const char* leg, const std::string& why);
bool Invalid(const std::string& why);
void Pass(const std::string& what);

// ---- waits: every one stops, saying nothing, when the other peer has said its verdict ------------------------------------

// `pred` on the drill's thread; `sec` is the bound, past which INVALID is said.
bool Until(const std::string& what, int sec, const std::function<bool()>& pred);
// `pred` in a game-thread task.
bool UntilGame(const std::string& what, int sec, const std::function<bool()>& pred);
// The other peer's mark `name` and its text (never empty).
bool AwaitMark(const std::string& name, std::string& text, int sec);

Counters Snap();
uint32_t RefusedTotal(const Counters& c);
// The host has handled `sent` of the client's intents: each was laid, taken up or refused.
bool IntentsHandled(const Counters& c, uint32_t sent);
// The same, and every word the host owed in answer has been sent or dropped (owedPending 0): what a leg that counts the
// answers settles on.
bool IntentsAnswered(const Counters& c, uint32_t sent);
// The client has handled `sent` of the host's states: they arrived and none waits for an end.
bool StatesHandled(const Counters& c, uint32_t sent);

// The acting peer's half of a leg. `verb` runs in a game-thread task (false: it said its own verdict); when `sends`, the
// lane's attempt is awaited, and the lane's send count is marked as `sent_<leg>`; then the judge's `ok_<leg>` is awaited.
bool Act(const char* leg, bool host, bool sends, const std::function<bool()>& verb);

// What a judge settles on, given what the actor marked.
using Settled = std::function<bool(const Counters&, uint32_t)>;

// The judging peer's half: the actor's mark, the settle, then the effect read once (in a task where the object index holds
// every birth). `at` takes this peer's counters as the settle left them. Marks `ok_<leg>` when the effect is there.
bool Judge(const char* leg, const char* what, const Settled& settled, const std::function<bool()>& seen,
           const std::function<std::string()>& detail, Counters* at = nullptr);
// The same effect read, for a leg whose settle the caller did itself.
bool Checked(const char* leg, const char* what, const std::function<bool()>& seen, const std::function<std::string()>& detail);

// ---- the fixture the host makes and the client copies ---------------------------------------------------------------

struct Fix {
    std::string hostRed;
    std::wstring fk, fk2, s1, s2, box;   // two faucets, two sprinklers (green, join); two faucets and a non-sprinkler prop (forge)
    ue_wrap::FVector fkAt{}, fk2At{}, connector{};
};
std::string EndsLine(const Fix& fx);
bool ParseEnds(const std::string& line, Fix& fx);

ue_wrap::FVector Near(float dx, float dy);
// A faucet under `key` ("" asks the game's own) at `at`; its key, or "" when it was not made.
std::wstring SpawnFaucet(const std::wstring& key, const ue_wrap::FVector& at);
// A prop of `path` at `at`; its key, or "".
std::wstring SpawnProp(const wchar_t* path, const ue_wrap::FVector& at);
inline constexpr const wchar_t* kSprinklerPath = L"/Game/objects/prop_sprinkler.prop_sprinkler_C";
inline constexpr const wchar_t* kBucketPath = L"/Game/objects/prop_bucket.prop_bucket_C";

void* Faucet(const std::wstring& key);
void* Prop(const std::wstring& key);
void* HoseByKey(const std::wstring& key);
bool Sprays(void* sprinkler);
bool FaucetOn(void* faucet);
// A hose under `key` from the faucet `faucet` to the sprinkler `sprinkler` (null: it ends 300 cm on, free), laid by its
// record as the game's own load lays one. Game thread; the hose, or null when it could not be laid.
void* LayHose(const std::wstring& key, void* faucet, void* sprinkler);
// The hose `h`, finished and tied to the faucet and the sprinkler under the two keys (`sk` empty: no sprinkler asked).
bool TiedHose(void* h, const std::wstring& fk, const std::wstring& sk);
// The hose under `key` here, as TiedHose.
bool Tied(const std::wstring& key, const std::wstring& fk, const std::wstring& sk);
// What this peer reads of the hose under `key`, for a verdict's reason.
std::string Reading(const std::wstring& key, const std::wstring& fk, const std::wstring& sk);

// ---- the arms ----------------------------------------------------------------------------------------------------------

// Forge arm (legs hose, forge, relay, answer: ground_hose_drill_forge.cpp). HOST, on the drill's thread: the fixture (two
// faucets and a bucket), its own game-thread tasks; false after the INVALID it said. CLIENT: the host's far faucet under
// its key, which the host's hose is laid on. Then each peer walks the legs: the client's half sends the four forged routes
// and re-lays its copy of the host's hose, the host's half judges them against the counters `before` the client acts. Each
// returns false after the verdict it or the other peer said.
bool ForgeFixture(Fix& fx);
bool ForgeCopyFaucet(const Fix& fx);
bool ForgeClient(const Fix& fx);
bool ForgeHost(const Fix& fx, const Counters& before);

}  // namespace harness::autotest::ground_hose_drill
