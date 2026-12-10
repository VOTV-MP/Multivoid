// coop/props/prop_synth_key.h -- mint synthetic FName Key strings on non-Aprop_C keyed
// interactables (the chipPile, clump and trashBitsPile families).
//
// An Aprop_C blueprint's construction script auto-mints a NewGuid Key when ResetKey is true or
// Key is None. The three non-Aprop_C classes here do NOT auto-mint -- a probe reads clump.GetKey
// as FName(NAME_None) at fresh spawn -- so without a synthetic Key the "None" guard in the Init
// POST broadcast path would silently drop every chipPile, clump and trashBits morph.
//
// The callers have no session or role dependency: the Init-POST grab observer, the
// trash-collect held path and the host census's duplicate re-key.
// Keep this file under 200 lines: it is a single-concern utility.
//
// Synthetic format: `cs_<process-low32>_<monotonic-counter>`, a per-peer namespace plus a
// monotonic counter, so two peers minting concurrently cannot collide on identity lookup.

#pragma once

#include <string>

namespace coop::prop_synth_key {

// Returns the (possibly newly minted) Key string for `self`. An already non-None GetKey comes back
// unchanged. For a non-Aprop_C keyed interactable it mints a synthetic Key, calls setKey and
// returns it. For an Aprop_C-derived actor with a None Key it returns "None" unchanged, so the
// caller skips and the construction script mints on its own pass -- unless `mintForAprop` is set.
//
// `mintForAprop` forces the mint for Aprop_C lineage too, which the trash-pile collect needs:
// trashBitsPile::playerTryToCollect spawns an Aprop_C item AND auto-grabs it in the SAME frame,
// before the construction script has minted a NewGuid Key, so the held actor reads "None" and would
// never broadcast or match a held pose. The item's own setKey accepts our synthetic Key exactly as
// the clump and chip classes do. The default of false leaves the normal Init-POST broadcast path
// trusting the construction script.
//
// Game thread only -- calls ProcessEvent through ue_wrap::Call.
std::wstring EnsureKeyForBroadcast(void* self, const std::wstring& currentKey,
                                   bool mintForAprop = false);

// KEY-UNIQUENESS AUTHORITY mint: force-mint a fresh unique Key onto `self` REGARDLESS of its
// current Key. The host census calls it when a second live actor is found carrying an
// already-indexed Key, which the level's content produces -- its clone families share one GUID,
// and a New Game saves them as they are, and the identity layer assumes uniqueness. Resolves
// setKey by climbing from the actual class to the nearest ancestor that declares it, since
// FindFunction matches the exact owner: actorChipPile and prop_garbageClump declare their own,
// trashBitsPile takes actor_save's, the prop lineage Aprop_C's. Returns the CONFIRMED re-read key,
// or an empty string on any failure, where the caller keeps the old key and logs. The host also mints the
// keyless sleepingbag successor through it (prop_lifecycle): its key persists into the save. Game thread
// only.
std::wstring MintFreshKeyForDuplicate(void* self);

// `key` written onto `self` through its setKey (resolved as MintFreshKeyForDuplicate resolves it), and confirmed by a re-read: true
// only when the live key is `key` after it. For a caller that gave a copy a key of its own for a while and puts the old one back.
// Game thread only.
bool SetKey(void* self, const std::wstring& key);

// The setKey UFunction that `cls` reaches: the nearest ancestor that declares it, since FindFunction matches the
// exact owner and a subclass of actor_save (the trash pile, a building piece) takes actor_save's. Cached per
// starting class, a null included. A caller that writes a key on a class of that lineage calls it. Game thread.
void* ResolveSetKeyFn(void* cls);

// The key format that mint uses, on its own: `rk_<64-bit-random-hex>`, 19 characters, inside the
// 31-character wire key field; random rather than the cs_ counter, so a key PERSISTED into a save
// cannot collide with a later boot's mints. For a caller that re-keys a save RECORD rather than
// a live actor: a record copied out of another inventory must not keep its source's key, since
// the game's key index holds one object per key. Any thread.
std::wstring RandomKeyString();

}  // namespace coop::prop_synth_key
