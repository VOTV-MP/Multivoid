// ue_wrap/devices/atv_internal.h -- IMPLEMENTATION-PRIVATE shared seam between atv.cpp and atv_engine.cpp ONLY.
//
// NOT a public header (it lives under src/, not include/): the ATV_C class lookup and the by-name field reads the two TUs
// share. Same family pattern as ue_wrap/actors/puppet_internal.h. Do NOT include from outside the ATV wrapper TU family.

#pragma once

#include <cstdint>

namespace ue_wrap::atv::internal {

// ATV_C as the object index holds it, looked up where it is used and never kept (a Blueprint class can come back as a new
// object after a world change; one still loading answers null).
void* AtvClass();

// The object a pointer field of the ATV holds, null when `off` is unresolved or the object is not live.
void* ReadObj(void* atv, int32_t off);

// A field of ATV_C by name, resolved once per field: the layout is the same in every world. -1 while ATV_C is not loaded
// (asked again) or when it has no such field.
struct Field {
    const wchar_t* name;
    int32_t off = -1;
    bool tried = false;
    int32_t Get();
};

}  // namespace ue_wrap::atv::internal
