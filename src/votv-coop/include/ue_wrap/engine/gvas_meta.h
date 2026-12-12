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

// One top-level property of a save as the file stores it: its name, its type, and the payload bytes of its tag
// (the tag's own extras, a struct's name and the guids, are not part of `bytes`; a BoolProperty's one value byte, which
// the file keeps in its tag, is `bytes`).
struct TopProperty {
    std::wstring         name;
    std::wstring         type;
    std::wstring         inner;   // the tag's one extra name: a struct's name, an array's inner type, a byte's enum
    std::vector<uint8_t> bytes;
};

// A run of bytes of a property's payload, [begin, end).
struct ByteRange {
    size_t begin = 0;
    size_t end = 0;
};

// The ranges of `p.bytes` that hold the characters of an FName: a NameProperty's string, and each string of an
// ArrayProperty of NameProperty, found by walking the tag stream, down into the elements of an array of structs and into
// a struct of the game's own (tagged properties). In file order. A region the walk cannot parse to its exact end is left
// out whole, so a byte in it is never attributed to a name. An FName compares without regard to case, and the engine
// writes the spelling its name table registered first in the process, so the same name can be written in another case by
// another process; a StrProperty or a TextProperty is data and is never in these ranges. Any thread.
std::vector<ByteRange> NameValueRanges(const TopProperty& p);

// One tagged property found under a top-level one: where it sits ("objectsData[3].obj"), its type, its tag's extra name and its
// payload (an ObjectProperty's is the path as an FString).
struct Leaf {
    std::wstring         path;
    std::wstring         type;
    std::wstring         inner;
    std::vector<uint8_t> bytes;
};

// Every tagged property under `p`, flattened in file order, by the walk NameValueRanges makes: a struct of the game's own and an
// array of such structs are descended into (an element's properties are "name[i].property"), and the string of each element of
// an ArrayProperty of ObjectProperty is a leaf of its own ("name[i]"); every other property is one leaf with its payload. For
// comparing two states of a property tag by tag, so that one value that changed in size is one difference and not a shift of
// every byte after it. Empty when `p` has nothing to descend into or the walk cannot parse it to its exact end. Any thread.
std::vector<Leaf> Leaves(const TopProperty& p);

// Every top-level property of a saveSlot_C file in file order, each with its raw payload: for a dev check that
// two states of one file differ only where they should (the hosting window's rules write). The same tag walk as
// ReadSlotMeta and ReadSlotPreview. Reads the whole file's payload into memory, so a dev tool's call, not a
// picker's. Any thread. False when the file does not open, is not a saveSlot_C, or the stream is cut short or
// malformed before its terminator; `out` is then partial.
bool ReadTopProperties(const std::wstring& savPath, std::vector<TopProperty>& out);

// A string-shaped payload (a StrProperty, a NameProperty, an ObjectProperty's path) as text: an int32 length counting the
// null, then ANSI bytes, or UTF-16 units when the length is negative. False when the bytes are not exactly one such string.
bool DecodeFString(const std::vector<uint8_t>& bytes, std::wstring& out);

enum class PreviewRefusal : uint8_t { Truncated, Oversized, Malformed, kCount };

// How many times ReadSlotPreview refused a block for `why`, since the process began. Any thread.
uint32_t PreviewRefusals(PreviewRefusal why);

}  // namespace ue_wrap::gvas_meta
