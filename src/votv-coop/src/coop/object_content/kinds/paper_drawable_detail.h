// coop/object_content/kinds/paper_drawable_detail.h -- what the paper kind's files share (see
// coop/object_content/kinds/paper_drawable.h): the papers by key, the reach, and the lane's claim state. Private to
// coop/object_content/kinds. Game thread unless a member says otherwise.

#pragma once

#include "coop/object_content/content_adapter.h"
#include "coop/net/bulk/bulk_types.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace coop::object_content::paper_drawable::impl {

// The claim key is "draw_" and the 16 hex digits of the prop key's hash (ue_wrap::device_screen::PropKey): 21 characters.
inline constexpr size_t kClaimKeyCap = 24;
// How far from a paper a client's player may be to claim it or write it: 8 m, the whiteboard's number
// (whiteboard_detail.h kReachCm), in all three axes.
inline constexpr float kReachCm = 800.f;
// The framing a PNG adds to its rows: signature, IHDR, IEND and the chunk headers (the whiteboard's number).
inline constexpr uint32_t kFramingBytes = 1024;
// The DEADLINE, in our ticks, of a paper that never calls setRt (one born with no index): its own BeginPlay makes `rt` three latent
// resumes after the birth (prop_paper_drawable.cpp, Delay x3) and its setRt wakes the index; a paper whose setRt has not run by this
// many ticks is read anyway and resolves without a target, which the apply then makes.
inline constexpr uint64_t kBirthFrames = 8;

// The claim key string of a key and back.
bool ClaimKeyOf(Key key, wchar_t* out, size_t cap);
bool ParseClaimKey(const wchar_t* claimKey, Key& key);

// ---- paper_drawable_index: the papers of this world by their key ----

// Registers the watch on a paper's setRt, once, at boot: a refusal is said and the index reads a paper at its deadline only.
void RegisterRtWatch();

// Each game tick: the object-index listener and its seed, the papers whose key or render target was not yet known, and the wake
// of a copy held for one.
void IndexTick();
// The paper `key` names with its render target made (by its BeginPlay, or, after kBirthFrames, by the apply): null when this
// peer has none. A miss is remembered, and the paper's arrival wakes the copy held for it.
void* PaperOfKey(Key key);
// The paper `key` names whether its target is made or not: what a claim asks, whose paper may be a frame old. Null: none here.
void* PaperListed(Key key);
// The key `paper` is known by: false for a paper with no prop key yet.
bool KeyOfPaper(void* paper, Key& out);
// Whether `cls` is the paper class.
bool OwnsClass(void* cls);
// The key of a paper that died since the last call, for the lane to drop its claim; false when none.
bool TakeGone(Key& out);
void ForgetPapers();

// ---- paper_drawable_reach: who stands near a paper ----

// Whether a player at `body` is within kReachCm of `paper`; a place that is null is out of reach.
bool WithinReach(const ue_wrap::FVector* body, const ue_wrap::FVector* paper);
// HOST: whether `slot`'s puppet, by its streamed location, is within reach of the live paper `key` names. The host's own slot
// always is; a puppet or a paper this peer has no place for is not. The drill's red (content_reach_off) makes it true.
bool Reaches(int slot, Key key);
void ReachSelfTest(const std::function<void(bool, const char*)>& check);

// ---- paper_drawable_lane: the claim, the close and the baseline ----

// Once at boot: the claim lane, the host's verdict hook, the claim-began and claim-ended hooks.
void InstallLane();
// Game thread each tick: the watch on `ui_paperDraw_C::quit`, taken once the script gate takes it, and the baselines owed.
void LaneTick();
// A key died, the world changed: the lane's state for it goes, with no engine call.
void DropPaper(Key key);
void ForgetAll();
// The send of this peer's picture of `key` reached its end (Hooks::onSendEnd).
void OnSendEnd(Key key, bool applied);
// Hooks::unchangedSinceOpen: the capture of `key` `bytes` equals the paper's picture as its screen opened.
bool UnchangedSinceOpen(Key key, const coop::net::bulk::Bytes& bytes);
// Hooks::writeWaits: this peer's claim of `key` has no answer of the host's yet.
bool WriteWaits(Key key);
// The hash of a capture, the baseline's form.
uint64_t HashOf(const coop::net::bulk::Bytes& bytes);

}  // namespace coop::object_content::paper_drawable::impl
