// ue_wrap/core/call_decode.h -- the call and jump targets a stretch of x64 code names.
//
// Pure byte decoding, no length disassembler: every `E8 rel32` (call) and `E9 rel32` (jump) at any byte offset is read, and
// a target counts only when it lands inside the game module's .text and outside the stretch being read. Bytes that are not
// an instruction (an immediate that holds an E8) give a target that is wrong but inside .text, so a caller that acts on a
// target validates it (script_loop's shape test, a function-start check, a call-and-compare). Engine-wrapper layer
// (principle 7).

#pragma once

#include <cstddef>
#include <cstdint>

namespace ue_wrap::call_decode {

// One call or jump: the address of its first byte, and the address it goes to.
struct Site {
    std::uintptr_t at;
    std::uintptr_t target;
};

// The distinct targets of the calls and jumps in [code, code + budget) (the budget is cut at 1024 bytes and at the end of .text),
// at most `cap` of them, in the order of their first appearance (the site of the first); the count written to `out`. A target
// inside the stretch itself (a jump within the function) is left out. When `code` begins with `E9 rel32` (an
// incremental-link stub) that jump is followed once and the stretch starts at its target. 0 when the code cannot be read
// under SEH or `.text` is absent.
size_t CallTargets(std::uintptr_t code, size_t budget, Site* out, size_t cap);

// `code` when it does not begin with `E9 rel32` into .text, else the jump's target (followed once).
std::uintptr_t FollowStub(std::uintptr_t code);

// Boot check on a byte array of its own (no engine): a call, a jump and a repeat of a call, a target inside the stretch, a
// target outside the text range, a leading stub, the cap, and an unreadable address. Logs "call_decode selftest: ALL PASS
// (<n> checks)" or one FAIL line per check.
bool RunSelftest();

}  // namespace ue_wrap::call_decode
