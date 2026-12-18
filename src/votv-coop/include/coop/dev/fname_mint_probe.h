// coop/dev/fname_mint_probe.h -- [dev] is the engine's FName constructor one call below Conv_StringToName's exec thunk, and is it
// safe to call? (`[dev] fname_mint_probe=1|2`; the HOST, default off). A measure; nothing is judged and nothing in play changes.
// Every line is flushed to disk as it is written.
//
// Mode 1 (LIST) calls nothing. On the first game-thread tick after the string library resolves, the probe reads the exec thunk of
// KismetStringLibrary.Conv_StringToName (the UFunction's Func), logs its first 128 bytes, lists the call and jump targets in 512
// bytes of it and of each target (depth 2, 64 candidates at most) with the call path and first 32 bytes of each, and says which of
// RE-UE4SS's FName constructor patterns match which candidate (a prologue, or the call site that calls it). `rig: VERDICT
// fname-mint-probe DONE listed=<n> matched=<k>`, or INVALID when the thunk cannot be read.
//
// Mode 2 (CALL) calls ONLY the function at `fname_mint_probe_rva` (hex, from the image base), the way UE4SS validates its FName
// constructor: `void ctor(FName* out, const wchar_t* s, int findType = 1)` under SEH, the result compared with the ProcessEvent
// mint (fname_utils::StringToFName) for five strings, one of them new. When it passes it is timed (10000 mints of new strings
// against 100 ProcessEvent mints) and run from a second thread while the game thread mints too. `rig: VERDICT fname-mint-probe
// DONE candidates=1 pass=<0|1> rva=<hex>`, or INVALID when the row is empty or not code.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::fname_mint_probe {

// Per frame. A latched read when off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::fname_mint_probe
