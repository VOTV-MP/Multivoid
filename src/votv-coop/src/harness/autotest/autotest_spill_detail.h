// harness/autotest/autotest_spill_detail.h -- co-located private header of the spill drill (autotest_spill*.cpp): the reads the
// drill's steps share and the blood and world steps' halves. Not a public header.
#pragma once

#include "coop/session/rig_verdict.h"
#include "coop/world/spill_sync.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/types.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {

// Runs `fn` on the game thread and waits for it.
template <class Fn>
void OnGameThread(Fn&& fn) {
    ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); });
}

// Polls `pred` on the game thread every 100 ms for at most `seconds`; true when it held.
bool WaitFor(const std::function<bool()>& pred, int seconds = 10);

// The local player's pawn, or null.
void* Me();

// A sponge this player spawns and takes into its hand as a pickup does (autotest_spill.cpp). Null when it did not spawn or was
// not held. Not on the game thread: it waits on it.
void* HoldSponge();

// Every live decal of exactly `cls`, the class resolved first. Game thread.
std::vector<void*> Decals(const wchar_t* cls);

// One decal as the peers pass it: its class and place. Rows() writes them as one line of whitespace-separated tokens,
// ParseRows() reads them back, AllHere() says whether every row lies here at its place as many times as the rows hold it,
// and LogOff() logs the rows that do not.
struct Row {
    std::wstring cls;
    ue_wrap::FVector at{};
};
std::string Rows(const std::vector<void*>& decals);
std::vector<Row> ParseRows(const std::string& s);
bool AllHere(const std::vector<Row>& rows);
void LogOff(const char* what, const std::vector<Row>& rows);

// The drill's own reads and its verdict word, which the legs of the other files report through (autotest_spill.cpp). `Clean` is
// the decal's own clean by `sub` (past its dirt it ends the decal), `Pour` every decal of `cls` a bottle leaves while it
// pours, `Near` the decals of `cls` within `cm` of `at`, `Check` a PASS or FAIL line that counts, `RejoinSays` the rejoined
// client's word to the host.
extern int g_fails;
inline constexpr const wchar_t* kWinePath = L"/Game/objects/prop_snack_wine.prop_snack_wine_C";   // step C's
std::string Narrow(const std::wstring& w);
std::wstring Widen(const std::string& s);
void Check(bool ok, const char* what);
bool Clean(void* decal, float sub, void* sponge);
std::vector<void*> Pour(const wchar_t* path, const wchar_t* cls, float side, bool open, bool breakIt, const char* what);
size_t Near(const wchar_t* cls, const ue_wrap::FVector& at, float cm);
void RejoinSays(const std::string& word);

// The class-load leg (autotest_spill_load.cpp), the rejoin step's last word. REJOINED CLIENT: once its replay is checked it names the
// first class of the lane's table its process has not loaded (none: it says NOT MEASURED and the verdict goes on) and judges the host's
// word of it; HOST: asks its lane for a decal of that class once the client has said so. Each returns false when the run ends there.
bool ClassLoadClient();
bool ClassLoadHost();

// The grime twin arms (autotest_grime_twin.cpp, config spill_drill: twin_layer, twin_clean, client_sponge, client_refused, mixed_class,
// crack_twins, layer_join_a, layer_join_b, mid_join_end, mid_join_born): whether one is set, and the whole drill of it on each peer.
bool GrimeTwinArm();
void GrimeTwinHost();
void GrimeTwinClient();
// They stage on step G's blood half (autotest_spill_world.cpp): the
// host's falling body and its marks on both peers. `HostPuppetUp` is the client's start (the world is up and the host's puppet
// exists). `TwinLayerBody` is the host's second falling body, begun over the place the first began over (`origin` is where the
// host stood for the first), its marks taken by the lane and recorded as the first's; false (the verdict said) when none spawned,
// ended, left a mark or was taken. `FenceBody` is the host's marker for a fence: a falling body begun 2.5 m beside this player,
// away from `clear`, its marks taken by the lane and left out of the rejoin step's record; `marks` is how many, and false with
// `why` (no verdict said) when none spawned, ended, was taken, or left a mark within 1.5 m of `clear`.
bool HostPuppetUp();
// The stage waits for the other peer's word (g_rows, g_done) through `await`: the grime arms pass their stop-aware wait, so the other
// peer's stop ends the step with nothing said.
using StageAwait = bool (*)(const char* name, std::string& out, int seconds);
bool TwinStageHost(StageAwait await);
bool TwinStageClient(StageAwait await);
// `TwinStageSolo` is the host's falling body and its marks with no client (the join arms stage before the client launches): taken by
// its lane and kept for the rejoin step's record, the verdict said when it fails.
bool TwinStageSolo();
bool TwinLayerBody(const ue_wrap::FVector& origin, std::vector<void*>& marks);
bool FenceBody(const ue_wrap::FVector& clear, size_t& marks, std::string& why);
// The key_walk arm (autotest_spill_keywalk.cpp, config spill_drill=key_walk): the host walks with the director to the KPP gate and
// back to the base's bed spot, so the grime decals stream out and in, and says what the bind key measure counted of them.
bool KeyWalkArm();
void KeyWalkHost();
void KeyWalkClient();

// Step F, a bleeding body's blood (autotest_spill_blood.cpp). Each returns false when the run ends there: its verdict is said
// and the other peer told.
bool BloodHostStep();
bool BloodClientStep();

// Steps G and H, the marks a monster, a body and a poo leave (autotest_spill_world.cpp, autotest_spill_poo.cpp). Each returns false
// when the run ends there: its verdict is said and the other peer told.
bool WorldHostStep();
bool WorldClientStep();
// HOST: a falling body and a poo let fall beside it, their marks taken by its lane and kept for the rejoin step; `when` names the
// moment for the log. False ends the run.
bool HostMakesMarks(const char* when);
// HOST: the rows of the marks the world steps made that still stand, for the rejoined client (empty when none).
std::string HostMarkRows();

// The reads steps G and H share (autotest_spill_world.cpp). `Lane` is the spill lane's tally read on the game thread, `LaneDrained` a
// WaitFor predicate, `EndW` says the verdict and tells the other peer's waits to stop, `NewSince` the live decals of `cls` that
// `before` did not hold (with `near`, only those within `cm` of it on the ground plane), `SpawnBeside` a new actor of `path` beside
// this player and over it (null when none spawned; game thread), `Record` keeps marks for the rejoin step, `HostLaneTook` the
// host's lane having taken `marks` since `t0` (the verdict said otherwise), `Arrived` the client's lane having met `count` words
// of the host's since `s0`.
coop::spill_sync::BloodTally Lane();
bool LaneDrained();
void EndW(coop::rig_verdict::Outcome o, const std::string& why);
std::vector<void*> NewSince(const wchar_t* cls, const std::vector<void*>& before, const ue_wrap::FVector* near = nullptr, float cm = 0.f);
void* SpawnBeside(const wchar_t* path, float dx, float dy);
void Record(const std::vector<void*>& marks);
bool HostLaneTook(const coop::spill_sync::BloodTally& t0, size_t marks, const char* what, bool poo);
bool Arrived(const coop::spill_sync::BloodTally& s0, size_t count, const char* what, bool poo);

// Step H's halves (autotest_spill_poo.cpp). `HostPoo` is a host impact: a poo dropped, its splats recorded and told to the client as
// `mark`, appended to `all`. `DestroyPooProps` ends the host's poo props, their splats staying. Each step returns false when the run
// ends there.
bool PooHost();
bool PooClient();
bool HostPoo(float dx, float dy, const char* mark, std::vector<void*>& all);
void DestroyPooProps();

}  // namespace harness::autotest::spill_drill
