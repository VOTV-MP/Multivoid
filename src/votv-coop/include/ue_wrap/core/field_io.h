// ue_wrap/core/field_io.h -- raw UObject field readers/writers for FString /
// TArray<FString> / TArray<int32> slots, with the swap-and-EngineFree doctrine.
//
// The doctrine: the fstring_utils PIN rule ("leak it, the engine's later reassign frees it")
// holds only for FRESH buffers. Device fields are overwritten REPEATEDLY on live instances,
// with no native reassign between our writes on a non-presser peer -- so WE free what WE
// replaced (EngineFree is GMalloc-matched).
//
// Game thread only. No network logic, no coop state (principle 7).

#pragma once

#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap {
struct FVector;  // ue_wrap/core/types.h
}  // namespace ue_wrap

namespace ue_wrap::field_io {

struct FStringView { wchar_t* data; int32_t num; int32_t max; };
struct TArrayView  { uint8_t* data; int32_t num; int32_t max; };

// Read the FString at (base + off). Empty on null/short.
std::wstring ReadFStringAt(const void* base, int32_t off);

// Overwrite the FString slot: mint fresh, free the replaced buffer.
// False (old value intact) on mint failure or off < 0.
bool WriteFStringField(void* base, int32_t off, const std::wstring& s);

// TArray<FString> read/write (16 B per element header).
std::vector<std::wstring> ReadFStringArrayField(const void* base, int32_t off);
bool WriteFStringArrayField(void* base, int32_t off, const std::vector<std::wstring>& in);

// TArray<int32> read/write.
std::vector<int32_t> ReadInt32ArrayField(const void* base, int32_t off);
bool WriteInt32ArrayField(void* base, int32_t off, const std::vector<int32_t>& in);

// Plain-element TArray slots (pointers, FNames: elements the engine copies bitwise).
// Append one element of `elemSize` bytes: a fresh engine-allocated buffer one longer than the old one, the old elements
// copied, the old buffer EngineFree'd. False (array intact) on a bad offset, size or allocation.
bool AppendToArrayField(void* base, int32_t off, const void* element, int32_t elemSize);
// The first index whose element equals `element` byte for byte, or -1; `outNum`, when set, receives the live count.
int32_t FindInArrayField(const void* base, int32_t off, const void* element, int32_t elemSize, int32_t* outNum = nullptr);
// Remove the element at `index`: the ones after it move down one, the count falls by one, the buffer stays (a plain element
// needs no destructor). False (array intact) on a bad offset, size or an index outside the array.
bool RemoveAtArrayField(void* base, int32_t off, int32_t index, int32_t elemSize);

// Typed writes of one property by name, its declared type checked first: an object whose class changed shape refuses the write
// (false, said) instead of storing through a foreign layout. The object is live and of the class the caller expects.
bool WriteIntProperty(void* obj, const wchar_t* prop, int32_t v);
bool WriteFloatProperty(void* obj, const wchar_t* prop, float v);
bool WriteBoolProperty(void* obj, const wchar_t* prop, bool v);   // a bit of a packed flag byte: its mask alone
bool WriteObjectProperty(void* obj, const wchar_t* prop, void* v);
bool WriteNameProperty(void* obj, const wchar_t* prop, const wchar_t* name);
bool WriteVectorProperty(void* obj, const wchar_t* prop, const FVector& v);  // a struct property of type Vector
// The text is minted fresh and left to the engine (the fstring_utils pin rule): for a property written once on a new object.
bool WriteTextProperty(void* obj, const wchar_t* prop, const wchar_t* s);
// The element count of a TArray property by name; -1 when the object has no such property.
int32_t ArrayPropertyNum(void* obj, const wchar_t* prop);

// An FKey held by `obj`: the struct property `prop` itself (`member` null), or the member of the struct property `prop` whose
// name starts with `member` (a Blueprint struct's members carry a "_NN_GUID" tail). A write puts the key's name in and zeroes the
// rest of the FKey, so the engine looks its details up again from the name; a stale pointer there would name the old key.
// False, said, when the property or member is not an FKey of this build's layout.
bool WriteKeyProperty(void* obj, const wchar_t* prop, const wchar_t* member, const reflection::FName& key);
// The text of an FText member of the struct property `prop` (the first member whose name starts with `member`): minted fresh and
// left to the engine, as WriteTextProperty does.
bool WriteTextMember(void* obj, const wchar_t* prop, const wchar_t* member, const wchar_t* s);
// A bool member (a whole byte, as a Blueprint struct keeps it) of the struct property `prop`, found as above.
bool WriteBoolMember(void* obj, const wchar_t* prop, const wchar_t* member, bool v);

}  // namespace ue_wrap::field_io
