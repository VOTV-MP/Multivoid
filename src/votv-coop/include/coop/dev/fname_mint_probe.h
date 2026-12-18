// coop/dev/fname_mint_probe.h -- [dev] is the engine's FName constructor one call below Conv_StringToName's exec thunk, and is it
// safe to call? (`[dev] fname_mint_probe=1`; the HOST, default off). A measure; nothing is judged and nothing in play changes.
//
// On the first game-thread tick after the string library resolves, the probe reads the exec thunk of KismetStringLibrary.
// Conv_StringToName (the UFunction's Func), lists the call and jump targets in 0x200 bytes of it and in 0x200 bytes of each target
// (depth 2, 64 candidates at most), and tries each candidate the way UE4SS validates its FName constructor (Signatures.cpp:178-190):
// `void ctor(FName* out, const wchar_t* s, int findType = 1)`, called under SEH, the result compared with the ProcessEvent mint
// (fname_utils::StringToFName) for five strings, one of them new. A candidate passes when all five are equal.
//
// When exactly one passes it is timed (10000 mints of new strings against 100 ProcessEvent mints) and run from a second thread
// while the game thread mints too. Lines start `fname_mint_probe:`. The end is
// `rig: VERDICT fname-mint-probe DONE candidates=<n> pass=<k> rva=<hex>` (rva of the one that passed, 0 when pass is not 1), or
// INVALID when the thunk cannot be read, the reference mint does not work, or the string library never resolves.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::fname_mint_probe {

// Per frame. A latched flag read when off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::fname_mint_probe
