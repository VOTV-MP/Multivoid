// ue_wrap/actors/funguy.cpp -- see ue_wrap/actors/funguy.h.

#include "ue_wrap/actors/funguy.h"

#include "ue_wrap/core/field_io.h"

#include <cstdint>

namespace ue_wrap::funguy {

bool HoldStepCount(void* funguy) { return ue_wrap::field_io::WriteIntProperty(funguy, L"i", INT32_MAX); }

}  // namespace ue_wrap::funguy
