// coop/comms/novelty_ledger.h -- how much NEW alphabet a remote peer may introduce.
//
// Chat text is the one attacker-controlled string in this process, and a letter the process has not drawn before is
// rasterised when it is first drawn, on the game's side too. This caps how fast new codepoints of the repertoire may
// enter, so a peer cannot make the process draw an arbitrary alphabet anew at once. It bounds the RATE, not the total:
// the ledger is monotone, so a patient peer reaches the whole repertoire within its budget, and a long-lived
// multilingual server gets there by itself.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::novelty_ledger {

// Admit a decoded remote string. Returns true if the peer stays within its novelty budget;
// false means the caller must REFUSE THE WHOLE FIELD, exactly as it already refuses ill-formed
// UTF-8 -- a partially-admitted string is a sentence nobody typed. `peerSlot` scopes the budget
// so one hostile peer cannot spend everyone's. GAME THREAD only.
//
// BOUNDED HERE, NOT WHERE IT IS DRAWN. At least THREE surfaces draw remote-authored text -- the
// feed rows, the overhead chat bubble and the Players page's remote nicks -- so a cap at one of
// them is a SITE LIST, and the other two are the ones an attacker would use. Bounded where the
// text ENTERS, every surface that later draws the string is bounded by construction.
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
// deliberately NOT cleared on a session end -- what it models is what this PROCESS has been asked
// to draw, which does not un-happen.
void ResetForTests();

// Machine-asserted at boot beside the codec and repertoire selftests: the budget
// refuses a burst, admits the same text again for free (monotone), scopes per
// peer, and never counts a codepoint outside the repertoire.
bool RunNoveltyLedgerSelftest();

}  // namespace coop::novelty_ledger
