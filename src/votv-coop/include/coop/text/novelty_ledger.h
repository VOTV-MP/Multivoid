// coop/text/novelty_ledger.h -- how much NEW alphabet a remote peer may introduce.
//
// Chat text is the one attacker-controlled string in this process, and every codepoint in the
// repertoire is rasterisable on demand from it. A few hundred bytes of deliberately diverse
// UTF-8 therefore forces thousands of FreeType rasterisations on EVERY receiving peer, inside
// the frame that draws them; nothing in ImGui bounds per-frame rasterisation.
//
// WHAT THIS DOES AND DOES NOT PREVENT. It BOUNDS A STUTTER -- CPU cost paid on the render
// thread -- by capping how fast new codepoints may ENTER. It DOES NOT PREVENT PACK EXHAUSTION
// and never could: the ledger is monotone, so a patient peer reaches the whole repertoire
// within its budget and a long-lived multilingual server gets there for free, after which one
// snapshot carrying everything passes with ZERO novelty. Capacity answers that instead -- the
// pathological demand (chat feed + overhead bubble + the Players page, all asking for the entire
// repertoire at once) is 3,589,892 px2 against 2048^2's 4,194,304 -- and ui/atlas_watch.cpp's
// pack-failure detector is the tripwire for what that arithmetic missed.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::text {

// Admit a decoded remote string. Returns true if the peer stays within its novelty budget;
// false means the caller must REFUSE THE WHOLE FIELD, exactly as it already refuses ill-formed
// UTF-8 -- a partially-admitted string is a sentence nobody typed. `peerSlot` scopes the budget
// so one hostile peer cannot spend everyone's. GAME THREAD only.
//
// BOUNDED HERE, NOT IN A DRAW LOOP. At least THREE surfaces rasterise remote-authored text --
// the feed rows, the overhead chat bubble (which bakes through CalcTextSizeA before any
// draw-time budget could be consulted) and the Players page's remote nicks -- so a cap in one
// draw loop is a SITE LIST, and the other two are the ones an attacker would use. Bounded where
// the text ENTERS, every surface that later draws the string is bounded by construction.
//
// WIRED AT CHAT ONLY, a measurement rather than an oversight. The other remote text field is
// the nickname, bounded by CONSTRUCTION: kNickMaxChars codepoints x kMaxPeers is at most 80
// codepoints for the whole lobby, ever, and a field that cannot exceed a small constant is not
// an amplification vector. Chat is unbounded in count and attacker-chosen in content.
bool AdmitRemoteText(uint8_t peerSlot, const std::wstring& text);

// There is deliberately no ForgetPeer here. Slots RECYCLE lowest-free, so a slot
// goes person X -> person Y with no absence in between and a stale window would
// be inherited by the incoming occupant -- but that clear belongs to the roster
// ledger's per-slot teardown, which the window declares itself into
// (PerSlotState<T>). A manual clear beside an automatic one is a second owner.

// Everything a fresh process would have: an empty seen-set and no windows. The seen-set is
// deliberately NOT cleared on a session end -- what it models is what this PROCESS's atlas has
// been asked to rasterise, which does not un-happen.
//
// The set being reset here is OURS, and asking ImGui's atlas what it has already baked would be
// wrong twice. THREAD: AdmitRemoteText runs on the GAME thread while ImFontBaked::IndexLookup
// is render-thread state that ClearOutputData reallocates from inside the packer's own
// MakeSpace. SEMANTICS: a pressure-triggered discard ERASES "already seen", so an atlas-backed
// budget would forget precisely under the pressure it exists to bound, and a cooperative peer's
// next message would be refused after an unrelated repack.
void ResetForTests();

// Machine-asserted at boot beside the codec and repertoire selftests: the budget
// refuses a burst, admits the same text again for free (monotone), scopes per
// peer, and never counts a codepoint the atlas cannot bake anyway.
bool RunNoveltyLedgerSelftest();

}  // namespace coop::text
