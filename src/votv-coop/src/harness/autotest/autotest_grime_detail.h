// harness/autotest/autotest_grime_detail.h -- co-located private header of the grime twin drill (config spill_drill: twin_layer,
// twin_clean, client_sponge, client_refused, mixed_class, crack_twins, and the join arms): the sponge the arms clean with, the compare of the
// host's decals against the client's, and the fences that order the two peers. Not a public header.
#pragma once

#include "autotest_spill_detail.h"

#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {

// A copy lies at the host's own floats; the rows carry them to the thousandth. Two marks within this are at one place.
inline constexpr float kSpotCm = 0.05f;

// ---- the sponge (autotest_spill_sponge.cpp): on whichever peer holds it ---------------------------------------------------------
// The row with the most marks of one class at its place, null when none; `twins` is that count.
const Row* PickSpot(const std::vector<Row>& rows, size_t& twins);
// The live decals of `r`'s class at its place, and their dirt, the dirtiest first, and the dirt as the drill's lines write it. Game thread.
std::vector<void*> AtSpot(const Row& r);
std::vector<float> ValuesAt(const Row& r);
std::string Text(const std::vector<float>& v, const char* sep = " ");
// This peer walked by the director to a stand beside `spot`, a sponge in its hand as a pickup puts it, and the view turned until the
// player's own trace lands on the place; when a prop on the marks blocks that first aim, the player steps aside to another stand
// round the place, as a blocked stroke does. False with the reason.
bool StageSponge(const Row& spot, std::string& why);
// Clicks of the sponge, each waited out until its stroke moves a mark at `spot`: until `done` (a game-thread predicate) holds, or for
// one stroke. `onStroke`, when given, runs on the game thread at each stroke's applied event. False with the reason when a verb does
// not run, a run of clicks moves nothing, or the bound is spent.
bool StrokeUntil(const Row& spot, const std::function<bool()>& done, std::string& why, const std::function<void()>& onStroke = nullptr);
bool StrokeOnce(const Row& spot, std::string& why);

// ---- the verdict and the fences (autotest_grime_fence.cpp) ----------------------------------------------------------------------
// Each arm's verdict, said once, in the family's form `rig: VERDICT spill-drill <word> -- <arm>: <text>`; a FAIL or an INVALID also
// ends the other peer's waits (Stop), as does every bound and refused walk of the grime arms. Pass says no Stop: the host's last word
// to the client is the end carrier.
void Stop(const std::string& why);   // the other peer's waits end, whatever they wait for
void Pass(const char* arm, const std::string& text);
void Fail(const char* arm, const std::string& text);
void Invalid(const char* arm, const std::string& text);
// Both peers: the drill marker door opened and the peers ready. The host waits for the client; the client has walked to the host
// and heard the host's drain of its decals applied (DecalDrainDone), then says it is ready. Both waits end on the other peer's stop.
bool HostReady();
bool ClientReady(const char* arm);

// The decals an arm names, read on the game thread each time it asks.
using DecalsFn = std::function<std::vector<void*>()>;
// HOST: the decals as the carrier line writes them: `<eid> <clsHash hex> <value> <x y z bits hex> <q0..q3>`, one per decal, joined by
// ';'. Empty with `why` set when a decal has no element or does not read; `count` is how many decals there were. Not on the game thread.
std::string HostLines(const DecalsFn& decalsAt, size_t& count, std::string& why);
// HOST: fence `k`. Reads the decals' lines now, lays the marker mark with the game's own falling body at least 1.5 m from `clear`,
// tells the client how many host words it must have met (`extraWords` laid since the last fence, and the marker's) with the lines,
// and waits for the client's answer. False: the arm ended, the verdict said.
bool HostFence(const char* arm, int k, size_t extraWords, const ue_wrap::FVector& clear, const DecalsFn& decalsAt);
// HOST: the arm's end: PASS said and the client told.
void HostEnd(const char* arm, const std::string& text);
// CLIENT: this peer's count of the host's words begins here. Not on the game thread.
void ClientBegin();
// CLIENT: its count begun, then the host told (the carrier gt_armed). HOST: waits for that word; its fences begin after it, so no
// marker word of the host's precedes the client's baseline. False: the arm ended, the verdict said.
void ClientArmed();
bool HostAwaitArmed();
// A carrier wait that also ends on the other peer's stop: false when stopped (nothing said) or at the bound (INVALID said, stop left).
bool AwaitCarrier(const char* name, std::string& out, int seconds);
// Polls `pred` on the game thread until it holds or the other peer says stop. False when stopped (nothing said) or at the bound: then
// `*bound` is set and the INVALID is the caller's to say (Invalid leaves the stop), and without `bound` it is said here and the stop left.
bool AwaitState(const char* what, int seconds, const std::function<bool()>& pred, bool* bound = nullptr);
// CLIENT: the world is up and the host's puppet exists here. False: the other peer stopped, or the puppet never came (INVALID said,
// stop left).
bool ClientHostPuppetUp();
// CLIENT: fences `firstFence` on, until the host's end (or after `lastFence` when it is not 0), each judged: the host's decals each
// bound here, of the host's class and value, with `orient` the orientation too, and with `spot` the count of decals at the place
// the host's. False: the verdict said (a FAIL here), or the arm stopped.
bool ClientLoop(const char* arm, bool orient, const Row* spot, int firstFence = 1, int lastFence = 0);

// CLIENT: the strokes are made and every ask is sent: the drill marker behind them. HOST: the judge's fence after it.
bool ClientSendStrokesMarker(const char* arm);
bool HostAwaitJudgeFence(const char* arm, uint64_t base);

// ---- the stage the twin arms and the join arms share (autotest_grime_twin.cpp) ------------------------------------------------------
// What the host's falling body left, and the place the arm works at.
struct Stage {
    std::vector<Row> rows;
    Row spot;
    size_t twins = 0;
    ue_wrap::FVector origin{};   // where the host stood for the first body: the second begins over the same place after the walk
};
// HOST: the falling body's marks (with `solo`, before any client is launched), the place the arm works at in `st`, at least `minTwins`
// identical marks there. False: the arm ended (a step said its verdict, or this said INVALID).
bool HostMarks(const char* arm, size_t minTwins, Stage& st, bool solo);
// The decals of `spot`'s class at its place, and the place named to the client (the carrier gt_arm, `<class> x y z`).
DecalsFn SpotDecals(const Row& spot);
void SendPlace(const Row& spot);
// HOST: the marks sponged to about 40, then a second falling body lays marks on them; `second` is how many. With `fences`, a fence is
// asked after each stroke and the count advances; with null, the strokes are not fenced. False: the arm ended.
bool HostLayer(const char* arm, const Stage& st, int* fences, size_t& second);

// ---- the arms of autotest_grime_join.cpp (config spill_drill: layer_join_a, layer_join_b, mid_join_end, mid_join_born) ---------------
void LayerJoinAHost();
void LayerJoinAClient();
void LayerJoinBHost();
void LayerJoinBClient();
void MidJoinEndHost();
void MidJoinEndClient();
void MidJoinBornHost();
void MidJoinBornClient();

// ---- the arms of autotest_grime_class.cpp (the others, and the dispatch, are autotest_grime_twin.cpp's) -----------------------------
void MixedClassHost();
void MixedClassClient();
void CrackTwinsHost();
void CrackTwinsClient();

}  // namespace harness::autotest::spill_drill
