// coop/dev/prop_act_drill.h -- [dev] the act drill: a client's take or use of a shared prop asks the host first
// (ini prop_act_drill=honest|race|depart|edge|snack|convert, env VOTVCOOP_PROP_ACT_DRILL; BOTH peers, the same value).
//
//   HOST   -- spawns each step's target in front of the client's puppet, waits until it is announced, preps it, checks
//             the judge's census of it against the row (logged), says a ready line (step, eid) in the lobby chat, and
//             judges its counters on the client's done line; a grab row also waits for the grab and the drive.
//   CLIENT -- reads the line, resolves the mirror by eid, walks within reach with the director, grabs it with the
//             game's grab on a grab row, runs the verb by reflection as a press would, waits until no request is
//             pending, judges what its own copies show, and says its done line.
// honest: one client takes and uses each family of shared prop. race: two clients and the host contend for one prop
// (with --observer; prop_act_drill_race.cpp, prop_act_drill_race_client.cpp). depart: a client leaves holding a
// reservation and a newcomer takes its slot (with --rejoin; prop_act_drill_depart.cpp). edge: the windows of the ask
// (prop_act_drill_edge.cpp, prop_act_drill_edge_client.cpp). convert: a client's use of the bomb box, each raw food and the lantern
// prank's notepad is run on the host, and a rejoined client sees what it made (prop_act_drill_convert.cpp). A FAIL is the lane failing; every wait on the other peer
// ends on a chat line or a counter, and a bound that runs out first only says INVALID (a verdict is decided by an event, never by a clock).

#pragma once

#include "coop/element/element.h"
#include "coop/props/prop_act_host.h"

#include "ue_wrap/actors/effects.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::prop_act_drill {

// Game thread, called every pump tick: the first call of a session resolves the phase from the loaded config (off included,
// latched, since a resolve scans the ini) and says it is armed (a phase this build has no
// steps for ends the run INVALID).
void Install(coop::net::Session* s);

// Advances this peer's steps; one bool read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

// What the core (prop_act_drill.cpp), the client half (prop_act_drill_client.cpp) and a phase's steps
// (prop_act_drill_<phase>.cpp) share: the core runs the host's step machine and the client half the client's, over a
// phase's table, and the phase says what each step is and how the host judges it.
namespace detail {

inline constexpr int kClientSlot = 1;   // the client a single-client phase drives
inline constexpr const char* kTag = "[ACT-DRILL]";
inline constexpr uint64_t kPollEveryMs = 200;   // a chat walk, a few times a second

inline constexpr float kReachCm = 120.f;       // the client's stop beside the mirror
inline constexpr int kWalkDeadlineS = 60;      // the director's own bound on the walk
inline constexpr float kPairGapCm = 60.f;      // a pair's second prop, further along the spawn line
inline constexpr float kClearOfPushCm = 250.f; // the mirror-spill arm: the client's least distance from the mirror (push reach 150)

// Bounds: each ends a step that did not get its line or its count, and says INVALID: the run measured nothing, which is no verdict on the lane.
inline constexpr uint64_t kReadyBoundMs = 120000;   // CLIENT: a step's start to the host's ready line
inline constexpr uint64_t kMirrorBoundMs = 60000;   // CLIENT: the ready line to the mirror being here
inline constexpr uint64_t kReplyBoundMs = 30000;    // CLIENT: the call to no request pending
inline constexpr uint64_t kGatherBoundMs = 10000;   // CLIENT: the walk's arrival to the mirror being gatherable
inline constexpr uint64_t kDriveEndBoundMs = 30000; // CLIENT: the walk's arrival to a dropped copy's drive having ended here
inline constexpr uint64_t kHandClearBoundMs = 10000; // CLIENT: the hand's clear before a grab to both slots reading empty
inline constexpr uint64_t kGrabBoundMs = 45000;    // CLIENT: a grab row's grab step, a wall-clock backstop; the grab ends itself
inline constexpr uint64_t kDrivenBoundMs = 20000;   // CLIENT: its grabbed line to the host's driven line
inline constexpr uint64_t kContentsBoundMs = 15000; // CLIENT: an opened row's removal to the host's contents being here
inline constexpr uint64_t kDragBoundMs = 15000;     // HOST: the client's grabbed line to the prop driven by the client
inline constexpr uint64_t kAnnounceBoundMs = 60000; // HOST: the spawn to the target having a row
inline constexpr uint64_t kDoneBoundMs = 180000;    // HOST: the ready line to the client's done line
inline constexpr uint64_t kJudgeBoundMs = 30000;    // HOST: the done line to the counters it must show

// The targets two phases share.
inline constexpr const wchar_t* kCrowbar = L"/Game/objects/prop_crowbar.prop_crowbar_C";
inline constexpr const wchar_t* kFood    = L"/Game/objects/prop_food.prop_food_C";

// putObjectInventory2, Hold Object, actionOptionIndex 4, playerUsedOn, simulateDrop (the game's own drop of the hand's item,
// as the drop key calls it: a native call that opens no request).
enum class Verb : uint8_t { Pocket, Hold, Use, Soap, Drop };

// Where a consumed target ends, on the client's own copies: the inventory gains one of its class, the hand holds one
// of its class, or nowhere (an eaten or used-up prop). Stays: the take bails (a full inventory) and the mirror and the
// inventory are as they were. Unchecked: the call runs natively and only the absence of a request is judged. NativeGone:
// the same, and the eaten copy is gone from this client afterwards. Refused: the host answered WrongFamily (this
// client's RefusedCount for it rose by one), no request is open, and the mirror, the inventory and the hand are as
// they were. Taken: the mirror is gone after the commit and the hand is not asserted (a heavy item's hand view is
// unmeasured).
// Unpacked: Gone, and the contents the host's unpack rolled (its births, named by prop_act_host's capture) have reached
// this client as mirrors (an MRE's open, a first aid kit's unpack).
// Snack arms (prop_act_drill_snack.cpp): Applied leaves the snack on both copies with the host's count; Ended is the
// last use (gone here, one wrapper, the host's, stands); Respawn the client's copy ending while the host's lives, whose
// birth is sent again; Unspilled the mirror hung upside down, its own tick refused and none ran (no request).
// Dropped (Verb::Drop): the hand is empty and the drop's intent went to the host. Converted (prop_act_drill_convert.cpp):
// Unpacked's end for a raw food or the notepad, whose conversion the host runs: its contents line, mirrors and count.
// Exploded (the bomb box): the host runs the use, its explosion reaches this client and the prop is destroyed; nothing is made.
enum class Ends : uint8_t { Inventory, Hand, Gone, Stays, Unchecked, NativeGone, Refused, Taken, Unpacked, Applied, Ended,
                            Respawn, Converted, Dropped, Exploded, Unspilled, Minted };  // Minted: a world actor made (snowball)

// The ends whose step waits for the host's contents line (the births the host's own run of the act made).
inline bool SaysContents(Ends e) { return e == Ends::Unpacked || e == Ends::Converted; }

// One snack arm's facts, read by the row's host prep, its client setup and the judges.
struct SnackArm {
    int32_t hostUses;     // HOST prep: the host copy's uses, written through its record and published; -1 keeps it
    int8_t  hostOpen;     // HOST prep: a beer's `open`; -1 keeps it
    int32_t clientUses;   // CLIENT before the act: the mirror's own uses written (the drill's instrument); -1 none
    bool    full;         // CLIENT: the eater is full, so the act spends nothing
    bool    spends;       // the act spends one use of the shared copy
    bool    opens;        // the act opens a closed beer
    bool    cancelHost;   // HOST prep: with a reservation held for the client, the host's own action 4 is cancelled
    bool    spill;        // HOST prep: the beer is tilted until its own tick spills a use, then set upright
    float   aheadCm = 0.f;   // HOST spawn: this far ahead of slot 1's puppet and no nearer; 0 keeps the default distances
};

// Who makes a step's target: the host, on the floor in front of the client's puppet (HostTwo: a second one beside it;
// HostKerfur: a kerfur NPC the host turns off into its prop), or the client itself (the host spawns nothing), or the copy a
// client's drop put into the world (Dropped: the host spawns nothing and takes the born copy, SeamsDroppedActor).
enum class Target : uint8_t { Host, HostTwo, HostKerfur, Client, Dropped };

struct Row {
    const char* name;           // the step's name in every line
    const wchar_t* path;        // the target's class path, which the host spawns
    const wchar_t* leaf;        // its class name, as an inventory record and the hand's actor carry it
    Verb verb;
    Ends ends;
    const char* (*setup)(void* player, void* mirror);   // client, before the act: null when done, else why not; or null
    Target target = Target::Host;
    bool asks = true;         // the call opens a request; false: it runs natively and none is open
    bool hostKeeps = false;   // !asks: the host's prop is still live after the step
    // Target::Client: the client's own target, spawned and its cell read back; null when made, else why not.
    const char* (*make)(void* player, void** out) = nullptr;
    // One own spawn pocketed natively per tick, `*full` set once the native return is false (the take then bails);
    // null when done, else why not. The step starts only once the addHint watch is live.
    const char* (*fillStep)(void* player, bool* full) = nullptr;
    // The client grabs the mirror with the game's grab (the director's aimed grab) before its act, and the host must
    // see the prop driven by the client before the act runs.
    bool grab = false;
    // A refused row: the term of the host's judge that refuses it, the tally its count must rise by one.
    coop::prop_act_host::Tally fitTally = coop::prop_act_host::Tally::kCount;
    // HOST, after the target is announced and before the ready line: called each poll until `*done`. `sinceMs` is 0 on
    // the first call, then the time since it. A non-null return FAILs the step with it, or, with the prefix "INVALID: ", says the bound ran out.
    const char* (*hostPrep)(void* actor, uint64_t sinceMs, bool* done) = nullptr;
    const SnackArm* snack = nullptr;   // a snack arm: the ready line carries the host copy's uses and open
    // An Unpacked row whose contents are foods (an MRE's): the host's contents line counts the foods and the poisoned, and
    // the client checks the poison's bite. Else the contents are the unpack's prop births, whatever their class.
    bool foodContents = false;
};

// The host's commit counters for the client's slot when it said the step was ready, and the second prop's eid; the
// raw PropDestroy counts live in the watch (remote_prop.h).
struct Baseline {
    uint32_t destroys = 0;      // CommitsOf(slot, Destroy)
    uint32_t aborts = 0;        // CommitsOf(slot, Abort)
    coop::element::ElementId eid2 = coop::element::kInvalidId;   // a HostTwo row's second prop, as the host holds it
    uint32_t answered = 0;      // AnsweredTotal(slot)
    uint32_t wrongFamily = 0;   // AnsweredFor(slot, WrongFamily)
    uint32_t fit = 0;           // TallyOf(the row's fitTally)
    bool kerfurBound = false;   // GetKerfurIdForEid(eid) named a kerfur record
    uint32_t unpacksRolled = 0; // UnpacksRolled()
    uint32_t snackApplied = 0;  // CommitsOf(slot, SnackApplied)
    uint32_t snackEnded = 0;    // CommitsOf(slot, SnackEnded)
    uint32_t conversions = 0;   // ConversionsRun()
    uint32_t explosionsCaptured = 0;   // explosion_sync::GetCounters().captured
    int snowmen = 0;            // the live snowmen (snowman_C) here
};

enum class Judged : uint8_t { Wait, Pass, Fail };

// The host's verdict on a step once its client said it was done; `why` says what a Wait is on or what failed, and on a
// Pass what held. Wait is called again each check until the step's bound.
using JudgeFn = Judged (*)(const Row& row, coop::element::ElementId eid, const Baseline& base, std::string* why);

// A phase's last leg, past its last row's judge, and the one way a phase ends across a client's leave and rejoin: called each
// poll until it returns true, on the host (`host`) from its last row's pass, the host's end of the phase said by it, and on the
// client from its last row's line. The peer's slot may leave in it. A client's finale is polled from its first step too, so a
// life admitted after the rows (a rejoined one, whose feed holds the host's lines as history) can take over: it then enters
// CStep::Finale itself (prop_act_drill_client_steps.h), which ends the first step's own reads. It reads that step to bound
// itself only from there (convert's does), and answers true only once it has ended.
using FinaleFn = bool (*)(coop::net::Session* s, bool host);

struct Phase {
    const char* name;
    const Row* rows;
    size_t count;
    JudgeFn judge;
    FinaleFn finale = nullptr;
};

const Phase& Honest();   // prop_act_drill_honest.cpp
const Phase& Snack();    // prop_act_drill_snack.cpp
const Phase& Convert();  // prop_act_drill_convert.cpp
// The phase of the seams drill, named by ini seams_drill=1 and not by this drill's row (coop/dev/seams_drill.h): one client's
// take, drop, retake, pocket, soap and snack, with the host judging the held-item lane's five announces at each done line.
const Phase& Seams();    // seams_drill.cpp

// A row of the honest or snack table by its name, for a phase that runs the same act (prop_act_drill_honest.cpp,
// prop_act_drill_snack.cpp); null when the table has no such row.
const Row* HonestRow(const char* name);
const Row* SnackRow(const char* name);
// The name of the row the seams phase borrowed and its table lacks, or null when it holds every one (seams_drill.cpp).
const char* SeamsMissingRow();

// The seams phase (coop/dev/seams_drill.h): the copy a client's drop put into the world (seams_drill.cpp); its finale
// (seams_drill_finale.cpp); the rejoined client's life, which runs by itself as the depart phase's does; the finale's state
// back to the start.
void* SeamsDroppedActor();
bool SeamsFinale(coop::net::Session* s, bool host);
void SeamsRejoinedTick(coop::net::Session* s);
void SeamsFinaleReset();

// An Unpacked or Converted step's host events (prop_act_drill_honest.cpp). UnpackHostReady is called when the step is said
// ready; UnpackHostWatch each poll while the host waits for the client: a FAIL text when the host processed the commit with
// no unpack (a conversion: no conversion), else null, and once the contents are on the wire it says ContentsHead +
// "n=<contents> poisoned=<poisoned> eids=<a,b,..>" (n=0 when the roll made none); LastContentsEids is that list.
std::string ContentsHead(const Row& r);
void UnpackHostReady();
const char* UnpackHostWatch(const Row& row, coop::element::ElementId eid, const Baseline& base);
const std::string& LastContentsEids();

// The convert phase's finale (prop_act_drill_convert.cpp). HOST: it says RowsDoneHead once the last row passed, waits for the
// first life to leave and a new client to be admitted to its slot with its snapshot sent, and says JoinedHead + "eids=<made
// props> raw=<consumed eids>" as the host holds them then; it has no verdict of its own. CLIENT: the first life prints
// ConvertLifeOneMarker when the rows-done line arrives live (the rig's --rejoin-marker); a rejoined client finds that line as
// history and judges the joined line once its own snapshot has been applied.
std::string RowsDoneHead();
std::string JoinedHead();
std::string ConvertLifeOneMarker();
// The phase's row filter (ini prop_act_convert_rows): empty when it names only rows of the table, else the INVALID text for
// the first name that is none.
const std::string& ConvertRowsInvalid();
// HOST, each poll of an Exploded row's AwaitDone: once the client's destroy commit is processed and the eid is dead, the FAIL
// text when the host ran no conversion or captured no explosion since the baseline; null before that and when both happened.
const char* ExplodedHostWatch(const Row& row, coop::element::ElementId eid, const Baseline& base);
// HOST, each poll of a Minted row's AwaitDone: once the commit is processed and the eid is dead, the FAIL text when the host ran
// no conversion or no snowman stands beyond the baseline's; null before that and when both happened.
const char* MintedHostWatch(const Row& row, coop::element::ElementId eid, const Baseline& base);
// The live snowmen (snowman_C) on this peer.
int LiveSnowmen();
bool ConvertFinale(coop::net::Session* s, bool host);
void ConvertReset();

// The snack arms' shared reads (prop_act_drill_snack.cpp). HOST: SnackReadyTail is " uses=<n> open=<0|1>" of the copy, kept
// as what the step was said ready on. CLIENT: SnackClientCopy judges this client's copies against that line (`was` is
// the mirror the act ran on); SnackHeldVerdict is null when the held item carries the host's uses and open.
std::string SnackReadyTail(void* hostActor);
// `settled`: the host's marker (SnackSettledHead) has come, so what this client shows is final: a mismatch is a FAIL, and
// before it a Wait.
Judged SnackClientCopy(const Row& row, const ue_wrap::CachedObjRef& was, coop::element::ElementId eid,
                       const std::string& tail, bool settled, std::string* why);
std::string SnackSettledHead(const Row& row);
std::string SnackCopyNow(void* mirror);   // "uses <n> open <0|1>" of this client's copy, for a FAIL line
void SnackHostMarker(const Row& row, coop::element::ElementId eid, const Baseline& base);   // HOST, each poll in AwaitDone
void SnackStepReset();
void SnackRestoreTilt();   // a tilted beer is put back as it was (the phase ended, or a bound ran out mid-tilt)
// CLIENT, the "mirror spill" arm: Begin hangs the mirror upside down and starts counting the gate's refusals of it and its ticks that ran (null
// when done, else why not); Hold, polled, is null while it holds, with `*done` once the refusals are enough and none ran; a FAIL
// text at the first tick that ran, or one with the prefix "INVALID: " (InvalidText) when it measured nothing. Both put the pose
// back on every end (and log the mirror's uses once). Refusals is the count.
const char* SnackTiltHoldBegin(void* mirror, const std::string& tail);
const char* SnackTiltHold(void* mirror, bool* done);
uint64_t SnackTiltRefusals();
const char* SnackHeldVerdict(void* held, const std::string& tail);
bool SnackMirrorHoldsReady(void* mirror, const std::string& tail);   // CLIENT: the mirror's uses and open are the line's

// The race phase runs all three peers by itself (prop_act_drill_race.cpp is the host's half,
// prop_act_drill_race_client.cpp the clients'): the host's steps, then a client's by its slot, 1 or 2. The core routes
// to them.
void RaceHostTick(coop::net::Session* s);
void RaceClientTick(coop::net::Session* s);
void RaceReset();

// The depart and edge phases run their peers by themselves too, each routed by role as race is. The edge client half
// also holds this client's announce from the session's start (EdgeInstall).
void DepartHostTick(coop::net::Session* s);
void DepartClientTick(coop::net::Session* s);
void DepartReset();
void EdgeInstall(coop::net::Session* s);
void EdgeHostTick(coop::net::Session* s);
void EdgeClientTick(coop::net::Session* s);
void EdgeReset();

// The core's, which the client half uses: the clock, the armed phase's name, the two lines the peers say to each other
// in the lobby chat (the host's ready head and the client's done head) and the chat send.
uint64_t NowMs();
const std::string& PhaseName();
std::string ReadyHead(const Row& r);
std::string DoneHead(const Row& r, int slot = kClientSlot);
// The head of a grab row's two mid-step lines: the client's "grabbed" and the host's "driven" follow it.
std::string DragHead(const Row& r, bool fromHost);
void Say(const std::string& line);

// The client's step words to the host ride the reliable DevDrillMarker, not the chat: the host refuses a client's chat past its
// bucket and the line is lost, where a marker word is never refused. A word is its kind, the row's place in the phase's table and,
// for Done, the verdict of the step; the reason of a failed step is in the client's own log. Upright: the client's player stands after
// a step and another row follows, so the host places the next row's target; Grabbed: a grab row's grab took; Done: the step's verdict.
enum class Word : uint8_t { Upright = 1, Grabbed = 2, Done = 3 };
enum class WordStatus : uint8_t { Ok = 0, Fail = 1, Invalid = 2 };
// CLIENT: sends the word; false when the session refused it (the caller tries again next tick).
bool SayWord(Word word, const Row& row, WordStatus status = WordStatus::Ok);
// HOST: whether the client said the word for the row at `rowIndex`, and its status.
bool WordSaid(Word word, size_t rowIndex, WordStatus* status);

// The verdict a rig stops on (coop/session/rig_verdict.h), tagged act-<phase>, beside the drill's own lines. HostEnds is
// the host's end of the phase: the verdict, and for a FAIL or an INVALID the line a client stops on (EndedHead; HostEnded
// reads it live), so no client runs on to its own bound after the host has decided.
enum class End : uint8_t { Pass, Fail, Invalid };
void RigSay(End e, const std::string& why);
void HostEnds(End e, const std::string& why);
// A host's FAIL or INVALID (`e`, never Pass), the one pair every phase file calls: logs "[ACT-DRILL] host <who> FAIL|INVALID --
// <prefix><why>" and ends with the verdict "<prefix><why>". `who` is the name the log carries (the phase, or its row), `prefix`
// the text the phase puts before the reason (a row's "<name>: ", the finale's "finale: ", or none). The caller then stops its machine.
void HostVerdict(End e, const std::string& who, const std::string& prefix, const std::string& why);
std::string EndedHead();
bool HostEnded();

// An Unpacked step's client reads (prop_act_drill_mre.cpp): the prop mirrors of any class this client holds that `had`
// lacks (`*all` collects every one's id), and the host-born food mirrors
// (`*all` collects every food mirror's id; `*poisoned` names the first carrying poison; `*waiting` says a FoodState for
// one of the new ones still waits for its copy), the live foodPoison effects and the poisoned food's own bite.
size_t PropMirrorsNotIn(const std::unordered_set<coop::element::ElementId>& had,
                        std::unordered_set<coop::element::ElementId>* all);
size_t FoodMirrorsNotIn(const std::unordered_set<coop::element::ElementId>& had,
                        std::unordered_set<coop::element::ElementId>* all, void** poisoned = nullptr,
                        bool* waiting = nullptr);
int FoodPoisonLive(const std::vector<ue_wrap::effects::Entry>& list);
bool CallBitten(void* food, void* player);

// The text after `head` in the first row of the lobby record that `slot` said; false when none yet. HOST.
bool ClientSaid(int slot, const std::string& head, std::string* rest);

// Spawns the row's class on the first floor round slot 1's puppet (its facing first, then a fan of 8 directions) that
// a NavMesh route from the puppet reaches within kReachCm, `extraCm` further along the same direction when it is a
// pair's second. Null on success, else why not: a no-floor miss is a SETUP failure (the puppet may have fallen) and carries the
// prefix InvalidText reads, so the host says INVALID, not FAIL. HOST. ClientPuppetReady is what an arm gate waits on before it:

const char* SpawnTarget(const Row& row, float extraCm, void** out);

// The text after the "INVALID: " prefix a setup or prep returns for a bound or a precondition that was not met, else null: the
// host then says INVALID, never FAIL.
inline const char* InvalidText(const char* text) { return text && std::strncmp(text, "INVALID: ", 9) == 0 ? text + 9 : nullptr; }
bool ClientPuppetReady();

// True when the mirror is there and the host's drive no longer parks it: the state a player meets it in. The host's
// drive of a prop that fell parks the mirror with physics off until the drive ends, and a take then bails. A pocket
// also needs the game's own gather test (ue_wrap::prop_gather::IsGatherable). CLIENT.
bool MirrorGatherable(void* mirror, Verb verb);

// The mirror's state for a FAIL line, " (child=%d frozen=%d simulating=%d parked=%d)" from the reads MirrorGatherable
// makes, or " (no mirror)". CLIENT.
std::string MirrorState(void* mirror);

// What a client's steps use (prop_act_drill_client.cpp). HostSaid reads the text after `head` in the first row of this
// client's feed that carries it. RunVerb is the row's verb on this player and the mirror, the call a press makes: null
// on success, else why it could not run. InventoryCount is -1 when the store cannot be read.
bool HostSaid(const std::string& head, std::string* rest);
// The same, but only a row that arrived live: a row the join seeded from the host's record is history.
bool HostSaidLive(const std::string& head, std::string* rest);
bool OwnJoinOver();
int InventoryCount(const wchar_t* leaf);
void* RootOf(void* actor);
const char* RunVerb(const Row& row, void* player, void* mirror);

// A client's copy on its last use, so an eat of it is a destroy the watch asks the host about (prop_act_drill_honest.cpp).
const char* SetLastUse(void* player, void* mirror);

// The client half: one check of its steps, and its state back to the start.
void ClientTick(coop::net::Session* s, const Phase& ph);
void ClientReset();

// What the honest rows need of the engine (prop_act_drill_honest.cpp). The hint watch tells a full inventory's refusal
// ("Not enough space") from any other game hint.
bool HintWatchLive();   // registered and its names resolved; a tick drives the resolve
void HintWatchOff();    // retired when the phase ends: a live name watch costs every script call
void ClearHint();
bool HintSeen();        // the hint was shown since ClearHint
void* FindKerfurProp(coop::element::ElementId kerfurId);        // the live prop whose eid names that kerfur record

}  // namespace detail
}  // namespace coop::dev::prop_act_drill
