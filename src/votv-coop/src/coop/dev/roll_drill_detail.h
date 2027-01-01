// coop/dev/roll_drill_detail.h -- the roll drill's private seams between its files (src tree, not include/); see
// coop/dev/roll_drill.h. roll_drill_world.cpp reads and acts on the game; roll_drill_guest.cpp runs the host's commands on
// the guest; roll_drill_host.cpp stages and judges on the host; roll_drill_legs.cpp, _legs_more.cpp and _forged.cpp are
// the legs.

#pragma once

#include "drill_turns.h"

#include "coop/building/roll_ask.h"
#include "coop/props/prop_drop_intent.h"  // BirthSource
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // MainPlayerGrabState

#include <cstdint>
#include <functional>
#include <istream>
#include <string>
#include <vector>

namespace coop::dev::roll_drill::detail {

namespace TU = coop::dev::drill_turns;

constexpr const char* kTag = "roll-act";
constexpr int kStepS = 40;        // the bound of one wait; past it INVALID
constexpr int kCmdS = 200;        // the bound of one guest command, past its own waits
constexpr int kSettlePolls = 10;  // 100 ms polls after an event, for what must not follow it

struct Pose {
    ue_wrap::FVector  at{};
    ue_wrap::FRotator rot{};
};

// ---- roll_drill_world.cpp: the game's reads and acts, either peer, on the game thread ----

void*       LocalPlayer();
uint32_t    EidOf(void* actor);
void*       PropActor(uint32_t eid);   // the live prop of an element id, or null
void*       PieceActor(uint32_t eid);  // the live laid piece of an element id, the host's or a mirror's, or null
std::wstring KeyOf(void* actor);
std::wstring FileOf(void* actor);      // the `filename` FName, "None" included; "?" when it does not read
std::wstring ClassOf(void* actor);

std::string  Hex(const std::wstring& text);   // "-" for empty
std::wstring Unhex(const std::string& hex);
std::string  Vec(const ue_wrap::FVector& v);  // "x y z"
std::string  PoseText(const Pose& p);
bool         ReadPose(std::istream& in, Pose& out);
float        Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
float        YawDiff(float a, float b);
float        AngleDiff(const ue_wrap::FRotator& a, const ue_wrap::FRotator& b);  // degrees between the two turns

bool Pieces(bool rug, std::vector<void*>& out);  // the laid rugs, or posters; false when not walked
bool LetPiecesThrough();  // the pieces standing here collide with nothing from now on, so a later leg meets the floor and the wall
bool Rolls(bool rug, std::vector<void*>& out);   // the rug rolls, or poster rolls, custom ones included
int  LiveRollsKeyed(const std::wstring& key);    // -1 when the world cannot be walked
bool CountsText(std::string& out);               // "rugs posters rugRolls posterRolls"

// A piece's place, turn, class, type and picture file name as one line, and what differs from `facts` (true when nothing).
std::string FactsOf(void* piece);
bool        FactsMatch(void* piece, const std::string& facts, std::string& why);
bool        ReadFacts(const std::string& facts, Pose& out, std::wstring& file);

bool PreviewOf(void* roll, bool poster, Pose& out);  // where the held roll's preview shows the piece
// The point `dist` cm from `from` along `yaw`, and the floor under it.
ue_wrap::FVector Ahead(const ue_wrap::FVector& from, float yaw, float dist);
bool             FloorAt(const ue_wrap::FVector& from, float yaw, float dist, ue_wrap::FVector& out);

// The local camera sees `point`: nothing but its own surface is on the line.
bool             ClearView(const ue_wrap::FVector& point);
// Directions all round, the nearest to the preferred one first.
constexpr int    kRoundSteps = 36;
float            RoundFrom(float preferred, int step);
// The floor `dist` cm from `from` that the local camera sees, in the direction nearest to `yaw`.
bool             ClearFloor(const ue_wrap::FVector& from, float yaw, float dist, ue_wrap::FVector& out);

void* SpawnRollAt(bool rug, bool custom, const ue_wrap::FVector& at);
void* SpawnBoxAt(const ue_wrap::FVector& at);
void* SpawnPosterAt(const ue_wrap::FVector& at, float yaw);
bool  AimAt(const ue_wrap::FVector& at);  // the local camera turned at the point
bool  PressFire();                        // the fire key's press and release
uint32_t RefusalLines();                  // the Refusal lines the hint feed has said

// On the drill's thread: `polls` game-thread reads 100 ms apart, for what has to run after an event.
void Settle(int polls = kSettlePolls);

ue_wrap::engine::MainPlayerGrabState Hands();  // the local player's hand and grip
bool  IsPosterRoll(const std::wstring& cls);
bool  IsCandleItem(const std::wstring& cls);
bool  IsFaucetItem(const std::wstring& cls);
void* HeldRoll();                              // the roll, candle or faucet in the local player's hand, or null

// ---- roll_drill_guest.cpp, roll_drill_guest_aim.cpp ----

// The guest's answers: ok with its words, FAIL or INVALID with why.
inline std::string Ok(const std::string& words = {}) { return words.empty() ? std::string("ok") : "ok " + words; }
inline std::string Fail(const std::string& why) { return "FAIL " + why; }
inline std::string Bad(const std::string& why) { return "INVALID " + why; }

// The guest's answer to one of the host's commands (drill_turns::RunGuest's run), on the drill's thread.
std::string GuestRun(int n, const std::string& command);
// The aims, the stand being the guest's feet and yaw: the floor or a wall round from the stand; the crate's middle
// or side edge.
std::string GuestAim(std::istream& in, const ue_wrap::FVector& feet, float yaw);
std::string GuestAimCrate(uint32_t eid, bool edge);

// ---- roll_drill_host.cpp: the host's staging and judging, on the drill's thread ----

// A piece a lay made, as the host holds it.
struct Laid {
    uint32_t    eid = 0;
    bool        rug = true;
    bool        painted = false;  // it names the host's picture, so a copy of it is judged painted
    std::string facts;
    ue_wrap::CachedObjRef actor;  // the host's piece: its element id is made anew once the last guest has left
};

struct HostState {
    ue_wrap::FVector      feet{};  // the guest's stand and the yaw its legs are laid out from
    float                 yaw = 0.f;
    std::vector<Laid>     laid;            // the pieces of this run still standing, for the rejoin
    Laid                  plain;           // the hand leg's rug
    std::wstring          leftKey;         // the roll the guest left behind it
    ue_wrap::CachedObjRef leftRoll;
    ue_wrap::CachedObjRef box;       // the drill's crate
    ue_wrap::CachedObjRef birth;           // the last prop the host took from a guest's drop
    std::wstring          picture;         // the host's picture file, once offered
    bool                  pictures = false;  // the run's picture files are written
    bool                  left = false;
};
HostState& H();

bool Wanted(const char* leg);                            // the legs row
bool Cmd(const std::string& command, std::string& reply);  // the guest's answer; false with the verdict said
bool Cmd(const std::string& command);

bool ClearStage();  // the pieces that stand are let through on both peers

// A roll the host spawns `dist` cm from the guest's stand, `angle` degrees round from its yaw, with its element id.
struct Staged {
    uint32_t              eid = 0;
    std::wstring          key;
    ue_wrap::CachedObjRef actor;
};
bool StageItem(const std::function<void*(const ue_wrap::FVector& at)>& spawn, float angle, float dist, Staged& out);
bool SpawnHostRoll(bool rug, bool custom, float angle, float dist, Staged& out);
bool HandOver(Staged& out);  // the staged item goes into the guest's hand, the host's copy gone
bool IntoGuestHand(bool rug, bool custom, Staged& out);  // the guest holds the roll, the host's copy gone

coop::roll_act::dev::Counts Snapshot();
struct Decision {
    bool laid = false, took = false;
    int  reason = -1;  // the refusal's reason, -1 while none
    bool tool = false;      // the refusal of the properties tool's lay
    std::string why;        // the words of the check that refused, empty when it named none
};
bool Decided(const coop::roll_act::dev::Counts& base, Decision& out);  // the host's word on an ask, or INVALID
// The two peers' counts of pieces and rolls, each CountsText's line.
struct World {
    std::string host, guest;
};
bool Look(World& out);
int  CountIn(const std::string& counts, int which);  // one of the line's four, -1 when it did not read
// The guest's aim (`mode` the aim command's words), and the preview of its held roll when asked for.
bool Aim(const std::string& mode, Pose* preview);
// What the guest read at its press: the preview, and its counts just before.
struct PressInfo {
    Pose     preview;
    uint32_t drops = 0, asks = 0, swallowed = 0;
};
bool Press(PressInfo& out);
bool Held(const PressInfo& press, uint32_t& eid);  // the pressed roll is dropped and bound, its ask held: its eid
bool Hold(bool on);                                // the guest's hold=ask armed or released
bool PieceList(bool rug, std::vector<void*>& out);
bool NewPiece(bool rug, const std::vector<void*>& before, Laid& out);  // the one piece the lay added
// The lay is judged: its piece within 1 uu and 1 degree of `preview` when given, the dropped roll gone on the host, the
// guest's copy of the piece the same, the roll gone there (and its hand empty, when `handEmpty`), one piece more on both.
// `guestCounts` is the guest's counts line from before the press.
bool JudgeLay(const Laid& piece, const Pose* preview, const std::wstring& rollKey, const std::string& guestCounts,
              bool handEmpty);
bool EnsurePictures();         // the host's picture offered once, on a roll of each kind
// The guest looks at `thing` (its camera's yaw in `guestYaw`), the host sees that look, and its own camera is turned 90
// degrees from it.
bool HostLooksAway(const ue_wrap::CachedObjRef& thing, float& guestYaw);
bool GuestTakes(uint32_t eid);  // the guest's take-up call on a piece, asked, run on the host and the piece gone there
bool GuestJoined();  // the guest stands in the host's world and its join's bracket and window are closed
void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource source, const std::wstring& key, const std::wstring& cls,
             void* actor);     // the host's subscriber: the roll a guest's drop made
void RunHost(const std::string& arm);

// ---- the legs: each true when it passed, `facts` its line's facts, the verdict said when it did not ----

bool LegStart(std::string& facts);
bool LegHere(std::string& facts);
bool LegHand(std::string& facts);
bool LegPicRug(std::string& facts);
bool LegPicPoster(std::string& facts);
bool LegTwice(std::string& facts);
bool LegFar(std::string& facts);
bool LegTaken(std::string& facts);
bool LegCrate(std::string& facts);
bool LegEdge(std::string& facts);
bool LegWall(std::string& facts);
bool LegTakeRug(std::string& facts);
bool LegTakePoster(std::string& facts);
bool LegTool(std::string& facts);
bool LegLeave(std::string& facts);
bool LegJoin(std::string& facts);

bool LegAway(std::string& facts);
bool LegMidAir(std::string& facts);
bool LegHostRoll(std::string& facts);
bool LegAgain(std::string& facts);
bool LegRuleOff(std::string& facts);
bool LegHerePoster(std::string& facts);
bool LegNan(std::string& facts);
bool LegTilted(std::string& facts);
bool LegJunk(std::string& facts);
bool LegRecord(std::string& facts);

// ---- roll_drill_candle.cpp: a candle laid, lit, met by a rejoin and taken up ----

bool LegCandle(std::string& facts);
bool LegCandleLight(std::string& facts);
bool LegCandleLeave(std::string& facts);
bool LegCandleJoin(std::string& facts);
bool LegCandleTake(std::string& facts);
void*       SpawnCandleItemAt(const ue_wrap::FVector& at);
bool        CandleItems(std::vector<void*>& out);  // the prop_candle items; false when not walked
std::string GuestCandle(std::istream& in);         // the guest's `candle <word> ...` commands

// ---- roll_drill_faucet.cpp: a faucet refused over a dry floor, put in earth over water, run, met by a rejoin and taken up ----

bool LegFaucetDry(std::string& facts);
bool LegFaucet(std::string& facts);
bool LegFaucetTap(std::string& facts);
bool LegFaucetLeave(std::string& facts);
bool LegFaucetJoin(std::string& facts);
bool LegFaucetTake(std::string& facts);
void*       SpawnFaucetItemAt(const ue_wrap::FVector& at);
bool        FaucetItems(std::vector<void*>& out);  // the prop_faucet items; false when not walked
std::string GuestFaucet(std::istream& in);         // the guest's `faucet <word> ...` commands

}  // namespace coop::dev::roll_drill::detail
