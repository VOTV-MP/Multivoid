// ue_wrap/engine/gvas_meta.h -- direct .sav (GVAS) metadata reader for the save picker.
//
// Engine-wrapper layer (principle 7): understands UE4's SaveGameToSlot on-disk format -- an
// uncompressed GVAS header followed by a tagged property stream -- just enough to harvest the
// handful of saveSlot_C scalars a picker row shows, without deserializing the save. A VOTV save is
// 15-20 MB of world arrays and LoadGameFromSlot parses all of it on the game thread, so a picker
// that opened every slot that way froze the game for the whole scan. Here each unwanted payload is
// SKIPPED via its tag's Size field, so the cost follows the number of top-level properties rather
// than the file size. Pure file I/O -- no engine access, callable from ANY thread.
//
// SaveGameToSlot serializes DELTA-VS-CDO: a property equal to its class default is not in the file
// at all, which is why health and maxHealth go missing at 100/100. Every harvested field therefore
// ships a has* flag, and "missing" means "CDO default" -- the caller fills those from the live
// saveSlot_C CDO on the game thread, which is LoadGameFromSlot's own new-then-apply semantics.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::gvas_meta {

struct GvasSlotMeta {
    bool parsed = false;          // GVAS header + SaveGameClassName read OK
    bool isSaveSlotClass = false; // class name contains "saveSlot_C" -- data.sav
                                  // self-excludes exactly like the native
                                  // loadSlots DynamicCast filter
    bool hasSavedTimeZ = false; int32_t savedTimeZ = 0;  // savedtime FIntVector.Z (day - 1)
    bool hasPoints = false;     int32_t points = 0;
    bool hasHealth = false;     float   health = 0.f;
    bool hasMaxHealth = false;  float   maxHealth = 0.f;
    bool hasVersion = false;    std::wstring version;
    bool hasLastSavedDate = false; int64_t lastSavedDateTicks = 0;  // FDateTime ticks
};

// Parse the file's GVAS header + walk the TOP-LEVEL tagged-property stream, harvesting the
// fields above and seeking past everything else. Any thread.
//
// Returns false (out.parsed = false) for a file that never got as far as a class name: an IO
// failure, or magic that is not GVAS. The caller drops those. A stream that goes malformed AFTER
// the class name -- a bad tag, a negative size, a truncated payload -- only stops the walk, and
// still returns true: the row shows, with CDO defaults standing in for whatever was not
// reached.
bool ReadSlotMeta(const std::wstring& savPath, GvasSlotMeta& out);

// The largest preview block ReadSlotPreview accepts. The game writes the preview from a SQUARE render
// target a quarter of the primary monitor's height on a side (mainGamemode::getShot), so an 8K monitor
// (4320 px) gives 1080 x 1080: 4.7 MB even as raw RGBA, and the encoded image is smaller. 8 MiB covers
// the largest screen with room for an encoder's overhead; a block above it is not a screenshot.
constexpr int32_t kMaxPreviewBytes = 8 * 1024 * 1024;

// Harvest only `saveSlot_C::preview` (TArray<uint8> raw PNG/JPG screenshot bytes) from a `.sav`
// file without deserializing the save. Any thread, and it NEVER reaches the engine: pure file I/O, so
// it is safe off the game thread. A save whose preview equals the class default has no such property
// in the file (delta-vs-CDO, above); a fallback that asks the live save CDO for it is
// engine access and belongs to the caller on the GAME thread, never here.
//
// Returns false when the file does not open, is not a saveSlot_C, holds no `preview`, or the block is
// refused: cut short inside the block (Truncated), above kMaxPreviewBytes (Oversized), or a count the
// tag does not hold (Malformed). Each refusal is counted and the first of each kind said once.
bool ReadSlotPreview(const std::wstring& savPath, std::vector<uint8_t>& outBytes);

// The same read over a copy of the file already in memory (a dev check that cuts a copy short, or a
// caller that holds the bytes). Same thread and bounds contract.
bool ReadSlotPreview(const uint8_t* data, size_t size, std::vector<uint8_t>& outBytes);

enum class PreviewRefusal : uint8_t { Truncated, Oversized, Malformed, kCount };

// How many times ReadSlotPreview refused a block for `why`, since the process began. Any thread.
uint32_t PreviewRefusals(PreviewRefusal why);

}  // namespace ue_wrap::gvas_meta
