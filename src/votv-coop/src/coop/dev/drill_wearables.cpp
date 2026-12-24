// coop/dev/drill_wearables.cpp -- see coop/dev/drill_wearables.h.

#include "coop/dev/drill_wearables.h"

#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::dev::drill_wearables {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// Every Blueprint addHint: AddEquipment says why it refused, and only "Not enough space" is the game finding no free slot.
// The other refusals ("This type is already equipped", "This item is already equipped") are the list's, not the game's.
UE_FACT_FN(kRowHint, "dev.drill_wearables", nullptr, L"addHint", AnyClass);
constexpr int kTagHint = 0x45514450;   // 'EQDP'
constexpr const wchar_t* kNoSpace = L"Not enough space";

bool g_watching = false;
bool g_seen = false;

sg::Verdict OnHintPre(const sg::Call& c) {
    static R::ParamOffset sText{L"InText"};
    const int32_t o = sText.Of(c.function);
    if (o >= 0 && c.locals && ue_wrap::ftext_utils::FTextToString(c.locals + o) == kNoSpace) g_seen = true;
    return sg::Verdict::Run;
}

}  // namespace

bool WatchNoSpace() {
    if (!g_watching) g_watching = sg::WatchName(kRowHint, kTagHint, &OnHintPre, nullptr);
    return g_watching && sg::NameWatchLive(kRowHint, kTagHint);
}

void UnwatchNoSpace() {
    if (!g_watching) return;
    sg::UnwatchName(kRowHint, kTagHint, &OnHintPre, nullptr);
    g_watching = false;
}

void ClearNoSpace() { g_seen = false; }
bool SawNoSpace() { return g_seen; }

}  // namespace coop::dev::drill_wearables
