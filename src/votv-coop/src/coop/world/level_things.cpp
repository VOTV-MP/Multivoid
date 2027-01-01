// coop/world/level_things.cpp -- see coop/world/level_things.h.

#include "coop/world/level_things.h"

#include "level_things_kinds.h"  // co-located private header

#include "coop/creatures/serve_near.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/client_sight.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/hand_give.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/puppet.h"  // DisableMovementTick
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <unordered_map>

namespace coop::level_things {
namespace {

namespace CC = ue_wrap::component_calls;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace WI = ue_wrap::world_instances;
namespace sg = ue_wrap::script_gate;
using namespace kinds;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr const wchar_t* kNote = L"prop_notebook_paper_fp_C";   // the note that shows the footprint


constexpr ULONGLONG kLookMs = 100;       // a lamp's flick lasts 200 to 400 ms
constexpr ULONGLONG kMendMs = 1000;      // CLIENT: how often a copy is held against the host's word
constexpr ULONGLONG kWalkMs = 500;
constexpr ULONGLONG kAskEveryMs = 500;
constexpr N::IntentBudget kBudget{4.f, 2.f};
constexpr float kWalkMinCm = 30.f;       // a walker that moved less is standing
constexpr float kWalkJumpCm = 4000.f;    // CLIENT: farther than this the copy is put there, not walked
constexpr float kPictureSeenCm = 1.0e6f;  // the picture stands a kilometre and more off
constexpr float kPrintSeenCm = 5000.f;   // a client looking at the footprint from within this holds the roll
constexpr float kFreezerCm = 2000.f;     // a rustle is of the box this near its point
constexpr float kGraffitiSeenCm = 5000.f;
constexpr float kGraffitiSameCm = 1.f;
constexpr float kReachCm = 500.f;        // a use of a thing: the arm, and the pose stream's slack
constexpr float kWalksCmS = 100.f;       // the bones' own test of a walk
constexpr float kNoteCm = 800.f;         // a note this near its reader

std::atomic<N::Session*> g_session{nullptr};

N::Session* Live(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

float DistSq(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return x * x + y * y + z * z;
}

uint32_t WordKey(size_t kind, uint32_t id) { return (static_cast<uint32_t>(kind) << 24) | id; }

std::unordered_map<uint32_t, uint32_t> g_words;   // HOST: each thing as it was last told; CLIENT: as the host told it
uint32_t g_sent = 0, g_put = 0, g_stirs = 0, g_places = 0, g_bones = 0;

bool Send(N::Session& s, int slot, uint32_t cue, float x, float y, float z) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = x;
    p.y = y;
    p.z = z;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (ok) ++g_sent;
    return ok;
}

struct LookCtx {
    N::Session* session;
    size_t kind;
    int slot;   // -1: a change, to everyone; else every thing, to this joiner
};

void HostLook(void* ctx, void* thing) {
    const LookCtx& c = *static_cast<const LookCtx*>(ctx);
    uint32_t on = 0;
    if (!kStates[c.kind].read(thing, on)) return;
    const uint32_t id = IdOf(thing);
    if (c.slot < 0) {
        const auto it = g_words.find(WordKey(c.kind, id));
        if (it != g_words.end() && it->second == on) return;
        const bool first = it == g_words.end();
        if (!Send(*c.session, -1, kCueLevelState, static_cast<float>(id), static_cast<float>(c.kind), static_cast<float>(on))) return;
        g_words[WordKey(c.kind, id)] = on;
        if (!first && c.kind != static_cast<size_t>(Kind::Lamp))
            UE_LOGI("level_things: HOST the %s is %u -- sent", kStates[c.kind].what, on);
        return;
    }
    Send(*c.session, c.slot, kCueLevelState, static_cast<float>(id), static_cast<float>(c.kind), static_cast<float>(on));
}

void ClientMend(void* ctx, void* thing) {
    const size_t kind = *static_cast<const size_t*>(ctx);
    const auto it = g_words.find(WordKey(kind, IdOf(thing)));
    uint32_t on = 0;
    if (it == g_words.end() || !kStates[kind].read(thing, on) || on == it->second) return;
    kStates[kind].put(thing, it->second);
    ++g_put;
    if (kind != static_cast<size_t>(Kind::Lamp))
        UE_LOGI("level_things: CLIENT the %s is %u, as the host's", kStates[kind].what, it->second);
}

// `put` may bear or end an actor (the dish's), which a visit of the index must not: the things are collected first.
struct Found {
    void* at[128];
    int n = 0;
};
void Collect(void* ctx, void* thing) {
    Found& f = *static_cast<Found*>(ctx);
    if (f.n < static_cast<int>(std::size(f.at))) f.at[f.n++] = thing;
}

void Mend(size_t kind) {
    Found f;
    WI::ForEach(kStates[kind].cls, &Collect, &f);
    for (int i = 0; i < f.n; ++i) ClientMend(&kind, f.at[i]);
}

// ---- the freezer's rustle ----

struct NearCtx {
    FVector at;
    float bestSq;
    void* best;
};
void NearestTo(void* ctx, void* thing) {
    NearCtx& c = *static_cast<NearCtx*>(ctx);
    FVector p{};
    if (!E::TryGetActorLocation(thing, p)) return;
    const float d = DistSq(p, c.at);
    if (d < c.bestSq) {
        c.bestSq = d;
        c.best = thing;
    }
}

void PlayStir(const FVector& at) {
    NearCtx c{at, kFreezerCm * kFreezerCm, nullptr};
    WI::ForEach(kFreezer, &NearestTo, &c);
    void* const audio = Ref(c.best, L"audio_snow");
    if (!audio) return;
    E::SetComponentWorldLocationAndRotation(audio, at, FRotator{});
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(audio), L"Play"));
    if (f.valid() && f.Set<float>(L"StartTime", 0.f) && ue_wrap::Call(audio, f) && g_stirs++ == 0)
        UE_LOGI("level_things: CLIENT the host's freezer rustles here");
}

// ---- the wandering graffiti ----

FVector g_inkAt{};      // HOST: the place last sent; CLIENT: the host's
FRotator g_inkTurn{};
FVector g_inkNext{};    // CLIENT: a place whose turn has not come yet
bool g_inkKnown = false;

void* TheGraffiti() {
    void* one[1];
    return WI::Find(kGraffiti, one, 1) > 0 && R::IsLive(one[0]) ? one[0] : nullptr;
}
void SendGraffiti(N::Session& s, int slot) {
    Send(s, slot, kCueGraffitiPlace, g_inkAt.X, g_inkAt.Y, g_inkAt.Z);
    Send(s, slot, kCueGraffitiTurn, g_inkTurn.Pitch, g_inkTurn.Yaw, g_inkTurn.Roll);
}
void HostGraffiti(N::Session& s) {
    void* const g = TheGraffiti();
    FVector at{};
    FRotator turn{};
    if (!g || !ReadGraffiti(g, at, turn) || (g_inkKnown && DistSq(at, g_inkAt) < kGraffitiSameCm * kGraffitiSameCm)) return;
    g_inkAt = at;
    g_inkTurn = turn;
    g_inkKnown = true;
    InkGraffiti(g, at);
    SendGraffiti(s, -1);
}
void ClientGraffiti() {
    void* const g = g_inkKnown ? TheGraffiti() : nullptr;
    FVector at{};
    FRotator turn{};
    if (!g || (ReadGraffiti(g, at, turn) && DistSq(at, g_inkAt) < kGraffitiSameCm * kGraffitiSameCm)) return;
    PutGraffiti(g, g_inkAt, g_inkTurn);
    UE_LOGI("level_things: CLIENT the graffiti stands where the host's does");
}

// ---- the unseen walker ----

ue_wrap::CachedObjRef g_walker;    // CLIENT: the copy parked
FVector g_walkerAt{};              // HOST: the place last sent; CLIENT: the place it walks to
bool g_walkerKnown = false;
float g_walkerSpeed = 0.f;         // CLIENT: cm/s to be there when the next place comes
ULONGLONG g_walkerTickAt = 0;

void* TheWalker() {
    void* one[1];
    return WI::Find(kWalker, one, 1) > 0 && R::IsLive(one[0]) ? one[0] : nullptr;
}

void HostWalker(N::Session& s) {
    void* const w = TheWalker();
    FVector at{};
    if (!w || !E::TryGetActorLocation(w, at)) return;
    if (g_walkerKnown && DistSq(at, g_walkerAt) < kWalkMinCm * kWalkMinCm) return;
    if (!Send(s, -1, kCueWalkerPlace, at.X, at.Y, at.Z)) return;
    g_walkerAt = at;
    g_walkerKnown = true;
}

// The copy is the level's own actor, walked by the host's places alone. Its tick, refused, also gave it this machine's player
// as its owner, for whom its mesh is not drawn: that is done here once.
void Park(void* w) {
    g_walker.Set(w);
    ue_wrap::puppet::DisableMovementTick(w);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(w), L"SetOwner"));
    void* const me = coop::players::Registry::Get().Local();
    if (f.valid() && me && f.Set<void*>(L"NewOwner", me)) ue_wrap::Call(w, f);
    UE_LOGI("level_things: CLIENT the unseen walker goes where the host's does");
}

void ClientWalker(ULONGLONG now) {
    if (!g_walkerKnown) return;
    void* w = g_walker.Get();
    if (!w) {
        w = TheWalker();
        if (!w || !coop::players::Registry::Get().Local()) return;
        Park(w);
        g_walkerTickAt = now;
    }
    const float dt = static_cast<float>(now - g_walkerTickAt) / 1000.f;
    g_walkerTickAt = now;
    FVector at{};
    if (dt <= 0.f || !E::TryGetActorLocation(w, at)) return;
    const float dist = std::sqrt(DistSq(at, g_walkerAt));
    if (dist < 1.f) return;
    const float step = dist > kWalkJumpCm ? dist : std::fmin(dist, g_walkerSpeed * dt);
    const float k = step / dist;
    const FVector to{at.X + (g_walkerAt.X - at.X) * k, at.Y + (g_walkerAt.Y - at.Y) * k, at.Z + (g_walkerAt.Z - at.Z) * k};
    const float yaw = std::atan2(g_walkerAt.Y - at.Y, g_walkerAt.X - at.X) * 57.29578f;
    E::SetActorLocationAndRotation(w, to, FRotator{0.f, yaw, 0.f});
}

void OnWalkerPlace(const FVector& at) {
    FVector from{};
    void* const w = g_walker.Get();
    const bool read = w && E::TryGetActorLocation(w, from);
    g_walkerAt = at;
    g_walkerKnown = true;
    g_walkerSpeed = read ? std::sqrt(DistSq(from, at)) / (static_cast<float>(kWalkMs) / 1000.f) : 0.f;
    ++g_places;
}

// ---- the bodies watched ----

UE_FACT_FN(kRowDishTick, "level_things", L"dish_Child_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowLampTick, "level_things", L"lampPost_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowLampBlink, "level_things", L"lampPost_C", L"blink", Declared);
UE_FACT_FN(kRowPrintTick, "level_things", L"fprints_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowPrintShow, "level_things", L"fprints_C", L"show", Declared);
UE_FACT_FN(kRowFreezerTick, "level_things", L"freezerAudioBox_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowWalkerBegin, "level_things", L"NewBlueprint16_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowWalkerTick, "level_things", L"NewBlueprint16_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowWalkerGraph, "level_things", L"NewBlueprint16_C", L"ExecuteUbergraph_NewBlueprint16", Declared);
UE_FACT_FN(kRowPlushGraph, "level_things", L"ABplushSpawner_C", L"ExecuteUbergraph_ABplushSpawner", Declared);
UE_FACT_FN(kRowPictureTick, "level_things", L"NewBlueprint41_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowPictureGraph, "level_things", L"NewBlueprint41_C", L"ExecuteUbergraph_NewBlueprint41", Declared);
UE_FACT_FN(kRowGraffitiMove, "level_things", L"rorGraf_C", L"move", Declared);
UE_FACT_FN(kRowGraffitiCheck, "level_things", L"rorGraf_C", L"check", Declared);
UE_FACT_FN(kRowCandleLight, "level_things", L"rockcandle_C", L"attemptIgnite", Declared);
UE_FACT_FN(kRowRackUse, "level_things", L"winerack_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowWarpUse, "level_things", L"warpbox_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowScore, "level_things", L"mg_invaders_C", L"died", Declared);
UE_FACT_FN(kRowBonesWalk, "level_things", L"NewBlueprint1_C", L"CustomEvent", Declared);
UE_FACT_FN(kRowBonesRoll, "level_things", L"NewBlueprint1_C", L"CustomEvent_0", Declared);
UE_FACT_FN(kRowBonesShow, "level_things", L"NewBlueprint1_C", L"spawn", Declared);
UE_FACT_FN(kRowWarpTile, "level_things", L"warpbox_C",
           L"BndEvt__tilebox_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
constexpr int32_t kEntryPictureRoll = 15;
constexpr int32_t kEntryWalkOn = 15;      // after a walk ended, the next point is chosen
constexpr int32_t kEntryPlushLook = 15;   // each 3 s the hour and the player are looked at

struct Row {
    const ue_wrap::facts::Function* row;
    const char* label;
    int32_t entry = -1;            // of an ubergraph, the one entry refused; -1: every call
    sg::PostFn post = nullptr;     // HOST: after the body ran
    bool (*asks)(const sg::Call&) = nullptr;   // CLIENT: the body is asked of the host; false: it runs here after all
    float seenCm = 0.f;            // HOST: a client that looks at the thing from within this holds its body
    void (*looked)(void* thing) = nullptr;   // HOST: such a look, told
    bool holds = true;             // HOST: false: the body runs all the same
    const wchar_t* place = nullptr;   // HOST: the body's own parameter that says where; else the thing's place
};

void PostFreezer(const sg::Call& c) {
    N::Session* const s = Live(N::Role::Host);
    void* const audio = s && s->connected() ? Ref(c.object, L"audio_snow") : nullptr;
    FVector at{};
    if (audio && E::TryGetComponentLocation(audio, at)) Send(*s, -1, kCueFreezerStir, at.X, at.Y, at.Z);
}

// The bones' roll asks whether this machine's player walks, looked at every ten seconds: a client's walk counts too.
void PostBonesWalk(const sg::Call& c) {
    static R::BoolOffset s_walks{L"can"};
    if (!Live(N::Role::Host) || Is(s_walks, c.object)) return;
    for (int slot = 1; slot < N::kMaxPeers; ++slot) {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
        if (!rp || !rp->valid() || DistSq(E::GetActorVelocity(rp->GetActor()), FVector{}) <= kWalksCmS * kWalksCmS) continue;
        PutFlag(s_walks, c.object, true);
        return;
    }
}
void PostBones(const sg::Call& c) {
    N::Session* const s = Live(N::Role::Host);
    // Its class's name is five classes' of the game, so the body's own word is read: the figure it finished, or null.
    const int32_t off = c.locals ? R::FindPropertyOffset(c.function, L"CallFunc_FinishSpawningActor_ReturnValue") : -1;
    void* bones = nullptr;
    FVector at{};
    if (off >= 0) std::memcpy(&bones, c.locals + off, sizeof(bones));
    if (s && s->connected() && bones && E::TryGetActorLocation(bones, at)) Send(*s, -1, kCueBones, at.X, at.Y, at.Z);
}

constexpr uint8_t kOptionUse = 4;   // the action menu's number of a rack's bottle and a warp box's switch

// CLIENT: one ask of one thing at a time; a flame beside a candle tries it on every tick.
void AskFor(uint8_t what, void* thing, uint32_t points = 0) {
    static ULONGLONG s_at = 0;
    static uint32_t s_id = 0;
    N::Session* const s = Live(N::Role::Client);
    N::LevelThingAskPayload p{};
    p.what = what;
    p.id = what == N::kLevelThingPrint ? 0 : what == N::kLevelThingScore ? points : IdOf(thing);
    const ULONGLONG now = ::GetTickCount64();
    if (!s || (p.id == s_id && now - s_at < kAskEveryMs)) return;
    s_id = p.id;
    s_at = now;
    const bool sent = s->SendReliable(N::ReliableKind::LevelThingAsk, &p, sizeof(p));
    UE_LOGI("level_things: CLIENT thing %u of ask %u asked of the host (sent=%d)", p.id, static_cast<unsigned>(what), sent ? 1 : 0);
}
bool AskPrint(const sg::Call& c) { return AskFor(N::kLevelThingPrint, c.object), true; }
bool AskCandle(const sg::Call& c) {
    uint32_t lit = 0;
    if (!kStates[static_cast<size_t>(Kind::Candle)].read(c.object, lit) || !lit) AskFor(N::kLevelThingCandle, c.object);
    return true;
}
bool OptionIsUse(const sg::Call& c) {
    static R::ParamOffset s_action(L"action");
    const int32_t off = c.locals ? s_action.Of(c.function) : -1;
    return off >= 0 && c.locals[off] == kOptionUse;
}
bool AskRack(const sg::Call& c) { return OptionIsUse(c) && (AskFor(N::kLevelThingRack, c.object), true); }
// A round's end sets the machine's record from its score: a record over the host's is asked of it. The end itself runs here.
bool AskScore(const sg::Call& c) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(c.object), L"score");
    int32_t score = 0;
    uint32_t record = 0;
    if (off >= 0) std::memcpy(&score, static_cast<const uint8_t*>(c.object) + off, sizeof(score));
    if (kStates[static_cast<size_t>(Kind::Arcade)].read(c.object, record) && score > static_cast<int32_t>(record) && score <= 0xFFFFFF)
        AskFor(N::kLevelThingScore, c.object, static_cast<uint32_t>(score));
    return false;
}
bool AskWarp(const sg::Call& c) { return OptionIsUse(c) && (AskFor(N::kLevelThingWarp, c.object), true); }

// HOST: a client that looks at the picture is a look its own render test cannot know: a shown picture was seen, and a look at the
// roll's moment is a roll.
void PictureLooked(void* pic) {
    if (Is(g_isVis, pic)) PutFlag(g_seen, pic, true);
}
void PictureRoll(void* pic) {
    if (!Is(g_vis, pic) && !Is(g_seen, pic) && !Is(g_isVis, pic) && std::rand() % 100 == 0)
        PutFlag(g_vis, pic, true);
}

constexpr Row kRows[] = {
    {&kRowDishTick, "dish tick"},
    {&kRowLampTick, "lamp tick"},
    {&kRowLampBlink, "lamp blink"},
    {&kRowPrintTick, "footprint tick", -1, nullptr, nullptr, kPrintSeenCm},
    {&kRowPrintShow, "footprint show", -1, nullptr, &AskPrint},
    {&kRowFreezerTick, "freezer tick", -1, &PostFreezer},
    {&kRowWalkerBegin, "walker begin"},
    {&kRowWalkerTick, "walker tick"},
    {&kRowWalkerGraph, "walker choice", kEntryWalkOn},
    {&kRowPlushGraph, "plush look", kEntryPlushLook},
    {&kRowPictureTick, "picture tick", -1, nullptr, nullptr, kPictureSeenCm, &PictureLooked},
    {&kRowPictureGraph, "picture roll", kEntryPictureRoll, nullptr, nullptr, kPictureSeenCm, &PictureRoll, false},
    {&kRowGraffitiMove, "graffiti move", -1, nullptr, nullptr, kGraffitiSeenCm},
    {&kRowGraffitiCheck, "graffiti place", -1, nullptr, nullptr, kGraffitiSeenCm, nullptr, true, L"NewLocation"},
    {&kRowCandleLight, "rock candle", -1, nullptr, &AskCandle},
    {&kRowRackUse, "wine rack", -1, nullptr, &AskRack},
    {&kRowWarpUse, "warp box", -1, nullptr, &AskWarp},
    {&kRowWarpTile, "warp box tile"},
    {&kRowScore, "arcade record", -1, nullptr, &AskScore},
    {&kRowBonesWalk, "bones walk", -1, &PostBonesWalk},
    {&kRowBonesRoll, "bones roll"},
    {&kRowBonesShow, "bones", -1, &PostBones},
};
constexpr int kTagBase = 0x4C565400;   // 'LVT', then the row
sg::EntryReader g_entries[std::size(kRows)];
bool g_watched[std::size(kRows)] = {};
uint64_t g_refused[std::size(kRows)] = {};

// Where a body's look is judged: its own parameter's place, else its thing's.
bool PlaceOf(const Row& row, const sg::Call& c, FVector& at) {
    if (!row.place) return E::TryGetActorLocation(c.object, at);
    const int32_t off = c.locals ? R::FindParamOffset(c.function, row.place) : -1;
    if (off >= 0) std::memcpy(&at, c.locals + off, sizeof(at));
    return off >= 0;
}

sg::Verdict OnPre(const sg::Call& c) {
    const int i = c.tag - kTagBase;
    if (i < 0 || i >= static_cast<int>(std::size(kRows)) || !c.object) return sg::Verdict::Run;
    const Row& row = kRows[i];
    if (Live(N::Role::Host)) {
        FVector at{};
        const bool seen = row.seenCm > 0.f && PlaceOf(row, c, at) && coop::client_sight::AnyLooksAt(at, row.seenCm);
        if (!seen || (row.entry >= 0 && g_entries[i].Of(c) != row.entry)) return sg::Verdict::Run;
        if (row.looked) row.looked(c.object);
        return row.holds ? sg::Verdict::Cancel : sg::Verdict::Run;
    }
    if (!Live(N::Role::Client)) return sg::Verdict::Run;
    if (row.entry >= 0 && g_entries[i].Of(c) != row.entry) return sg::Verdict::Run;
    if (row.asks && !row.asks(c)) return sg::Verdict::Run;
    const uint64_t n = ++g_refused[i];
    if ((n & (n - 1)) == 0)
        UE_LOGI("level_things[%s]: client-refuse %p (call #%llu)", row.label, c.object, static_cast<unsigned long long>(n));
    return sg::Verdict::Cancel;
}

void OnPost(const sg::Call& c) {
    const int i = c.tag - kTagBase;
    if (i >= 0 && i < static_cast<int>(std::size(kRows)) && kRows[i].post && c.object) kRows[i].post(c);
}

// ---- the bodies that measure from a player: the nearest one ----

// Both read the camera's place and nothing else of it.
constexpr const wchar_t* kNearest[] = {kDish, kPlushSpawner};

void ServeTheNearest() {
    for (const wchar_t* cls : kNearest) {
        void* found[8];
        const int n = WI::Find(cls, found, static_cast<int>(std::size(found)));
        for (int i = 0; i < n; ++i) {
            FVector at{};
            if (E::TryGetActorLocation(found[i], at)) SP::ServeNearest(found[i], at, SP::kPlayerCamera);   // not ready: it reads the host
        }
    }
}

struct NoteCtx {
    FVector by;
    bool found;
};
void NoteNear(void* ctx, void* note) {
    NoteCtx& c = *static_cast<NoteCtx*>(ctx);
    FVector at{};
    c.found = c.found || (E::TryGetActorLocation(note, at) && DistSq(at, c.by) < kNoteCm * kNoteCm);
}

// ---- HOST: a client's use of a thing ----

N::IntentBucket g_buckets[N::kMaxPeers];
uint32_t g_served = 0;

struct IdCtx {
    uint32_t id;
    void* found;
};
void ById(void* ctx, void* thing) {
    IdCtx& c = *static_cast<IdCtx*>(ctx);
    if (!c.found && IdOf(thing) == c.id) c.found = thing;
}
void* ThingOf(Kind kind, uint32_t id) {
    IdCtx c{id, nullptr};
    WI::ForEach(kStates[static_cast<size_t>(kind)].cls, &ById, &c);
    return c.found && R::IsLive(c.found) ? c.found : nullptr;
}

const char* ShowPrint(uint8_t slot, void* body, const FVector& by) {
    NoteCtx c{by, false};
    c.found = coop::hand_item::HeldClassIsA(slot, kNote);
    if (!c.found) WI::ForEach(kNote, &NoteNear, &c);
    void* print[1];
    if (!c.found || WI::Find(kPrint, print, 1) < 1) return "no note in its hand or beside it";
    CC::CallParamlessNamed(print[0], L"show");   // the game shows it once
    return nullptr;
}

// A record is the client's word: it must stand at a cabinet, and a record only grows.
const char* TakeRecord(uint32_t points, const FVector& by) {
    void* arcade[1];
    void* cabinets[16];
    const int n = WI::Find(L"prop_arcade_C", cabinets, static_cast<int>(std::size(cabinets)));
    bool beside = false;
    for (int i = 0; i < n; ++i) {
        FVector at{};
        beside = beside || (E::TryGetActorLocation(cabinets[i], at) && DistSq(at, by) < kReachCm * kReachCm);
    }
    if (!beside) return "no arcade beside it";
    if (points > 0xFFFFFFu || WI::Find(L"mg_invaders_C", arcade, 1) < 1) return "no such record";
    return kStates[static_cast<size_t>(Kind::Arcade)].put(arcade[0], points) ? nullptr : "the record did not take";
}

const char* UseThing(uint8_t slot, const N::LevelThingAskPayload& p, void* body, const FVector& by) {
    const Kind kind = p.what == N::kLevelThingCandle ? Kind::Candle : p.what == N::kLevelThingRack ? Kind::Rack : Kind::Warp;
    void* const thing = ThingOf(kind, p.id);
    FVector at{};
    if (!thing || !E::TryGetActorLocation(thing, at)) return "no such thing";
    if (DistSq(at, by) > kReachCm * kReachCm) return "out of its reach";
    if (kind == Kind::Candle) {
        constexpr const wchar_t* kFlames[] = {L"prop_lighter_C", L"prop_torch_C", L"prop_flamethrower_C"};
        bool flame = false;
        for (const wchar_t* cls : kFlames) flame = flame || coop::hand_item::HeldClassIsA(slot, cls);
        if (!flame) return "nothing in its hand to light it with";
        return CC::CallParamlessNamed(thing, L"attemptIgnite") ? nullptr : "the light did not run";
    }
    if (kind == Kind::Warp)   // its own body asks for the nine tiles and turns both ends
        return ue_wrap::prop_use::CallActionOptionIndex(thing, body, nullptr, at, kOptionUse, nullptr) ? nullptr : "the use did not run";
    // The rack's own body puts the bottle into its caller's hand, which a puppet has none of: the bottle is given instead.
    const StateRow& rack = kStates[static_cast<size_t>(kind)];
    uint32_t left = 0;
    if (!rack.read(thing, left) || left == 0) return "the rack is empty";
    void* const cls = ue_wrap::item_spawn::LoadedClass(L"prop_snack_wine_C");
    void* const wine = cls ? E::SpawnActor(cls, by) : nullptr;
    if (!wine) return "no bottle was made";
    rack.put(thing, left - 1);
    coop::hand_give::Give(slot, wine, coop::hand_give::Into::Hand);
    return nullptr;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    int fresh = 0;
    for (size_t i = 0; i < std::size(kRows); ++i) {
        if (g_watched[i]) continue;
        g_watched[i] = true;   // a refusal is final for this game build
        ++fresh;
        if (!sg::WatchName(*kRows[i].row, kTagBase + static_cast<int>(i), &OnPre, &OnPost))
            UE_LOGE("level_things: the watch on the %s was refused -- each player has its own", kRows[i].label);
    }
    if (fresh) UE_LOGI("level_things: %d watches asked for", fresh);
}

void Tick() {
    static ULONGLONG s_look = 0, s_walk = 0;
    const ULONGLONG now = ::GetTickCount64();
    if (N::Session* const s = Live(N::Role::Host)) {
        if (!s->connected()) return;
        if (now >= s_look) {
            s_look = now + kLookMs;
            ServeTheNearest();
            for (size_t k = 0; k < kKinds; ++k) {
                LookCtx c{s, k, -1};
                WI::ForEach(kStates[k].cls, &HostLook, &c);
            }
        }
        if (now >= s_walk) {
            s_walk = now + kWalkMs;
            HostWalker(*s);
            HostGraffiti(*s);
            SettleFences();
        }
        return;
    }
    if (!Live(N::Role::Client)) return;
    ClientWalker(now);
    if (now < s_look) return;
    s_look = now + kMendMs;
    ClientGraffiti();
    if (coop::players::Registry::Get().Local()) SettleFences();
    for (size_t k = 0; k < kKinds; ++k) Mend(k);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId < kCueLevelState || p.cueId > kCueBones) return false;
    if (!Live(N::Role::Client) || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    if (p.cueId == kCueLevelState) {
        if (p.x < 0.f || p.x > 16777215.f || p.y < 0.f || p.y >= static_cast<float>(Kind::Count) || p.z < 0.f || p.z > 16777215.f)
            return true;
        const size_t kind = static_cast<size_t>(p.y);
        g_words[WordKey(kind, static_cast<uint32_t>(p.x))] = static_cast<uint32_t>(p.z);
        Mend(kind);
        return true;
    }
    const FVector at{p.x, p.y, p.z};
    if (std::fabs(at.X) > N::kMaxCoord || std::fabs(at.Y) > N::kMaxCoord || std::fabs(at.Z) > N::kMaxCoord) return true;
    if (p.cueId == kCueFreezerStir) PlayStir(at);
    else if (p.cueId == kCueWalkerPlace) OnWalkerPlace(at);
    else if (p.cueId == kCueBones) g_bones += RaiseBones(at) ? 1 : 0;
    else if (p.cueId == kCueGraffitiPlace) g_inkNext = at;
    else {   // its turn, told right after its place
        g_inkAt = g_inkNext;
        g_inkTurn = FRotator{p.x, p.y, p.z};
        g_inkKnown = true;
        ClientGraffiti();
    }
    return true;
}

void OnAsk(int senderSlot, const N::LevelThingAskPayload& p) {
    N::Session* const s = Live(N::Role::Host);
    if (!s || senderSlot < 1 || senderSlot >= N::kMaxPeers || p.what < N::kLevelThingPrint || p.what > N::kLevelThingScore) return;
    if (p.pad[0] || p.pad[1] || p.pad[2] || !g_buckets[senderSlot].Take(kBudget, N::NowMs())) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    FVector by{};
    const char* why = nullptr;
    if (!s->IsSlotWorldReady(slot) || !body || coop::players::Registry::Get().LifeOf(slot) != coop::players::PuppetLife::Alive ||
        !E::TryGetActorLocation(body, by)) {
        why = "no living body";
    } else {
        coop::hand_item::ApplyOwedNow(*s, slot);
        why = p.what == N::kLevelThingPrint ? ShowPrint(slot, body, by)
              : p.what == N::kLevelThingScore ? TakeRecord(p.id, by)
                                              : UseThing(slot, p, body, by);
    }
    if (why) {
        UE_LOGW("level_things: HOST slot %d's ask %u refused -- %s", senderSlot, static_cast<unsigned>(p.what), why);
        return;
    }
    ++g_served;   // the look tells everyone what it changed
    UE_LOGI("level_things: HOST slot %d's ask %u of thing %u ran", senderSlot, static_cast<unsigned>(p.what), p.id);
}

void SendJoin(int slot) {
    N::Session* const s = Live(N::Role::Host);
    if (!s || slot < 1) return;
    ServeTheNearest();
    for (size_t k = 0; k < kKinds; ++k) {
        LookCtx c{s, k, slot};
        WI::ForEach(kStates[k].cls, &HostLook, &c);
    }
    FVector at{};
    void* const w = TheWalker();
    if (w && E::TryGetActorLocation(w, at)) Send(*s, slot, kCueWalkerPlace, at.X, at.Y, at.Z);
    HostGraffiti(*s);
    if (g_inkKnown) SendGraffiti(*s, slot);
    g_buckets[slot].Reset();
}

void OnDisconnect() {
    uint64_t refused = 0;
    for (uint64_t& n : g_refused) {
        refused += n;
        n = 0;
    }
    if (g_sent || g_put || refused)
        UE_LOGI("level_things: session end -- told %u, put right %u, rustles %u, walker places %u, own bodies refused %llu", g_sent,
                g_put, g_stirs, g_places, static_cast<unsigned long long>(refused));
    g_sent = g_put = g_stirs = g_places = g_bones = 0;
    g_words.clear();
    g_inkKnown = false;
    g_served = 0;
    g_walker.Set(nullptr);
    g_walkerKnown = false;
    g_walkerSpeed = 0.f;
}

namespace dev {

bool ShowBones() {
    constexpr FVector kPlace{507.179f, 1768.683f, 6409.697f};   // the game's own
    N::Session* const s = Live(N::Role::Host);
    return s && RaiseBones(kPlace) && Send(*s, -1, kCueBones, kPlace.X, kPlace.Y, kPlace.Z);
}
uint32_t BonesSeen() { return g_bones; }

Look Read(Kind kind) {
    Look out;
    const size_t k = static_cast<size_t>(kind);
    Found f;
    WI::ForEach(kStates[k].cls, &Collect, &f);
    for (int i = 0; i < f.n; ++i) {
        uint32_t on = 0;
        if (!kStates[k].read(f.at[i], on)) continue;
        ++out.count;
        out.on += on ? 1 : 0;
        out.digest += (IdOf(f.at[i]) * 31u + on) * 2654435761u;   // a sum: the order does not count
    }
    return out;
}

void* First(Kind kind) {
    Found f;
    WI::ForEach(kStates[static_cast<size_t>(kind)].cls, &Collect, &f);
    void* first = nullptr;
    uint32_t least = ~0u;
    for (int i = 0; i < f.n; ++i)
        if (IdOf(f.at[i]) < least) {
            least = IdOf(f.at[i]);
            first = f.at[i];
        }
    return first;
}

bool Put(Kind kind, void* thing, uint32_t on) {
    uint32_t now = 0;
    const StateRow& row = kStates[static_cast<size_t>(kind)];
    return thing && row.put(thing, on) && row.read(thing, now) && now == on;
}

uint32_t StateOf(Kind kind) {
    uint32_t now = 0;
    void* const thing = First(kind);
    return thing && kStates[static_cast<size_t>(kind)].read(thing, now) ? now : 0;
}

uint64_t Refused() {
    uint64_t n = 0;
    for (const uint64_t r : g_refused) n += r;
    return n;
}
uint32_t StirsPlayed() { return g_stirs; }
uint32_t WalkerPlaces() { return g_places; }
uint32_t AsksServed() { return g_served; }
bool GraffitiAt(FVector& at) { return TheGraffiti() && E::TryGetActorLocation(TheGraffiti(), at); }
bool MoveGraffiti() {
    void* const g = TheGraffiti();
    FVector at{};
    if (!g || !E::TryGetActorLocation(g, at)) return false;
    PutGraffiti(g, FVector{at.X + 100.f, at.Y, at.Z}, FRotator{0.f, 90.f, 0.f});
    return true;
}

}  // namespace dev

}  // namespace coop::level_things
