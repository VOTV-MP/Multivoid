// ue_wrap/actors/krampus.cpp -- see ue_wrap/actors/krampus.h.

#include "ue_wrap/actors/krampus.h"

#include "ue_wrap/world/votv_lib.h"

#include <cstdint>

namespace ue_wrap::krampus {
namespace {

constexpr uint8_t kHintKind = 1;  // the enum_notifyType the class passes

}  // namespace

bool ShowArrivalHint(void* krampus) { return ue_wrap::votv_lib::AddHint(L"Krampus is here", kHintKind, krampus); }

}  // namespace ue_wrap::krampus
