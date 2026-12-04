// coop/dev/craft_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the craft drill's files share.
// craft_drill.cpp holds the arm, the verdict and the reads; craft_drill_host.cpp the host's steps and its word to a joiner;
// craft_drill_client.cpp the client's walk, ask and judgement. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::craft_drill::detail {

inline constexpr const char* kTag = "craft";

// The recipe the drill crafts (list_craftrecipes' row), the pick the menu writes for its own side (the row and a 0), the one
// ingredient and the one product, as their props' `name` reads.
inline constexpr const wchar_t* kRecipe = L"ironIngotScrap";
inline constexpr const wchar_t* kPick = L"ironIngotScrap0";
inline constexpr const wchar_t* kIngot = L"ironingot";
inline constexpr const wchar_t* kScrap = L"scrap_metal";

// The bench the host stands: the workbench, or in the kind arm the portable bench, a prop_workbench_C child.
inline constexpr const wchar_t* kBenchClass = L"prop_workbench_C";
inline constexpr const wchar_t* kKindClass = L"prop_workbench_portable_C";

// The join arm's recipe: the host crafts it while a joiner is connected but not yet world-ready (one ingredient, not reversed).
inline constexpr const wchar_t* kJoinRecipe = L"cementToPaper";
inline constexpr const wchar_t* kJoinPick = L"cementToPaper0";
inline constexpr const wchar_t* kCement = L"cement";

// The marker words (drill_marker::Tag::kCraft's tokens). The first marker of a life is the host's bench, its token the bench's
// element id (above every word); then the words, in order.
inline constexpr uint32_t kAsked = 1;   // client to host, after its craftItem ran (ordered after its CraftAsk)
inline constexpr uint32_t kDone = 2;    // host to client: the craft ran and settled on the host (to a joiner: its world is whole)
inline constexpr uint32_t kEnded = 3;   // either peer: it said its verdict, the other stops
inline constexpr uint32_t kAskNow = 4;  // host to client: its puppet stands beside the bench, ask for the craft

inline constexpr float kNearCm = 250.f;       // props this near the bench's box centre belong to its craft
inline constexpr float kPuppetNearCm = 300.f; // the host sends "ask now" once the client's puppet is this near the bench
inline constexpr float kWalkReachCm = 200.f;
inline constexpr int kWalkDeadlineS = 120;
inline constexpr uint64_t kBoundMs = 60000;   // every wait that ends on no event says INVALID after this
inline constexpr uint64_t kWalkBoundMs = static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000;

// What one peer holds round the bench's box: the registered props named as the ingredient and as the product, and the join
// arm's cement.
struct Tally {
    int ingots = 0;
    int scraps = 0;
    int cements = 0;
};

bool On();
bool JoinMode();   // craft_drill=join: the host crafts again while a joiner loads, and the joiner of life 2 judges its save
bool KindMode();   // craft_drill=kind: the bench is a portable bench, a kind of the workbench
bool IsHostRole();   // this peer's role as the last tick saw it
void Fact(const char* fmt, ...);
// The verdicts: said once, the other peer told (`kEnded`), nothing after them runs.
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* why);
// The other peer said its verdict: this one stops without one.
void EndedByPeer();
bool Ended();
// The marker words, read since this life began.
void MarkBase();
// A new session of this process: the run may be judged again, and the markers of the old one are behind.
void NewLife();
uint32_t MarkersSince();
uint32_t LastToken();
// The token of the k-th marker of this life (0-based; 0 until it has arrived).
uint32_t MarkerToken(uint32_t k);
bool PeerEnded();

uint64_t Now();

// The bench: its box centre in the world (the component's own location, which is not the actor's origin).
bool BoxCentre(void* bench, ue_wrap::FVector& out);
// The registered props round `centre` named as the ingredient and the product.
Tally TallyAt(const ue_wrap::FVector& centre);
// This machine's save slot holds the recipe (`crafts`); -1 when the save or the list does not read.
int SaveHolds(const wchar_t* recipe);

void HostTick(coop::net::Session& s);
void HostOnDisconnect();
void HostNoteCaptured(int peerSlot);
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

}  // namespace coop::dev::craft_drill::detail
