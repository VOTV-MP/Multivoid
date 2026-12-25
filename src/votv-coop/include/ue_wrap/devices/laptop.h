// ue_wrap/devices/laptop.h -- the stationary base PC (Alaptop_C) engine wrapper. Offsets are
// resolved live via reflection (version-portable); the Alpha 0.9.0-n values are logged fallbacks.
//
// What the wrapper reaches:
//   - the power and boot axis: isOpened, powered, anim, beginplayTurnOn and the chain's own shortener
//   - the file-buffer quad (floppyData, floppyBuffer, floppyBufferUIDs, floppyReadwrites), and the
//     widget rebuild a write to it must be followed by
//
// The floppy SLOT is not here: every device that has one holds the same fields, so they live in
// ue_wrap/devices/floppy_slot. floppyData is the one field the two share -- the game keeps the
// disc's rows and the laptop's file buffer in it -- so a quad write and a slot write both reach
// it, and the quad is the one that rebuilds the widget's own copy.
//
// No network logic, no coop state (principle 7). Game thread only.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::laptop {

// Resolve classes/offsets/functions: the first call asks class_ready to do it when laptop_C is loaded (at once when it
// is). True once ready.
bool EnsureResolved();

// The single placed stationary laptop (cached ptr + IsLiveByIndex re-check).
void* Instance();

// The five loose parts of a laptop: the child actors of its pcpart_* components, in the game's own order (the case,
// the keyboard, the mouse, the speaker, the ZIP slot).
inline constexpr int kPartCount = 5;
const wchar_t* PartComponent(int i);
void* PartOf(void* laptop, int i);  // null when the component or its child is not there. Game thread.
// The laptop's setPcPartsDefaults, the settings screen's reset of the five to their places. False when the call did
// not run. Game thread.
bool CallResetParts(void* laptop);

// The actor the laptop's interface is shown on: the laptop itself, or a portable PC a player works it through as
// its remote terminal (the interface widget's nearestActor, which each writes as a player enters it); null before
// any has. Game thread.
void* TerminalInUse();

// ---- power/boot axis ----
struct PowerState {
    bool powered  = false;  // wall power (mirrors gamemode.powerChanged)
    bool isOpened = false;  // PC booted/ON
    bool anim     = false;  // boot/shutdown latent in progress
    int8_t beginplayTurnOn = -1;  // BeginPlay presses the button a second later; -1: the field did not resolve
};
bool ReadPower(PowerState& out);  // the placed laptop
// A laptop_C instance the caller holds (a call's own object). False when null or unresolved. Game thread.
bool ReadPowerOf(void* laptop, PowerState& out);

// The game's own shortener of a chain its button press has just started: `instantHit` set makes the second delay a
// tenth of a second, and the start-up sound component is deactivated. Written after the press, which clears the flag.
// False when the class or the fields did not resolve. Game thread.
bool SkipChainWait(void* laptop);

// [dev] The laptop's own insert, as the game's overlap runs it with no player: processFloppy through its floppy
// hitbox with `disc` as the manual actor, which casts it to a disc and runs insertFloppy (the disc destroyed, the
// slot filled). And its ejectFloppy. False when unresolved or the call failed.
bool CallInsertDisc(void* disc);
bool CallEjectDisc();

// The slot timeline is still sliding a disc in or out (laptop_C.floppyProcess): both insertFloppy and ejectFloppy
// return at once while it is (`if (floppyProcess) return;`), so a verb dispatched now does nothing. False when
// unresolved. Game thread.
bool FloppyBusy();

// ---- the file-buffer quad ----
struct BufferQuad {
    std::vector<std::wstring> data;      // floppyData (also slot-owned; quad reads it whole)
    std::vector<std::wstring> buffer;    // floppyBuffer
    std::vector<int32_t>      bufferUids; // floppyBufferUIDs (parallel to buffer)
    int32_t readWrites = -1;             // floppyReadwrites
};
bool ReadQuad(BufferQuad& out);

// The cheap int pre-filter: the three array counts and rw, without any string copies. Measured:
// every native buffer verb changes at least one of them, and rw only decreases between inserts.
bool ReadQuadInts(int32_t& fdNum, int32_t& fbNum, int32_t& uidNum, int32_t& rw);

// Receiver-side quad apply: raw-write the four fields, then the WIDGET REBUILD
// (measured invariant: updFloppy regenerates floppyBuffer FROM bufferSlots, so
// stale widgets stomp wire values): RemoveFromParent each bufferSlots row +
// bufferSlots.num=0 (native removeBuffer per-row semantics), genFloppyBuffer
// (native loadData recipe), updFloppy. False if the widget is unreachable
// (fields are still written).
bool WriteQuadAndRebuild(const BufferQuad& in);

}  // namespace ue_wrap::laptop
