// coop/building/building_inert_rug.cpp -- see coop/building/building_inert_rug.h.

#include "coop/building/building_inert_rug.h"

#include "coop/building/building_inert.h"
#include "coop/building/building_watch.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::building_inert_rug {
namespace {

namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace BW = coop::building_watch;
namespace BI = coop::building_inert;

UE_FACT_FN(kRowRugAction, "building_inert", L"rug_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRollAction, "building_inert", L"prop_rug_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowPlaceHand, "building_inert", L"prop_rug_C", L"placeFromHand", Declared);
UE_FACT_FN(kRowPlaceGround, "building_inert", L"prop_rug_C", L"placeOnGround", Declared);

constexpr int kTagRugAction = 0x42495230;  // 'BIR0'
constexpr int kTagRollAction = 0x42495231;
constexpr int kTagPlaceHand = 0x42495232;
constexpr int kTagPlaceGround = 0x42495233;
constexpr uint8_t kActionLay = 4;  // the roll's action that lays it

// A player's own act: cancelled, with the hint.
SG::Verdict CancelAct(const char* row) {
    BI::AskHint(row);
    return SG::Verdict::Cancel;
}

SG::Verdict OnRugActionPre(const SG::Call& c) {
    if (BI::TakeOrPickerAction(c) == 0 || !BI::ClientMustCancel()) return SG::Verdict::Run;
    return CancelAct("rug_C::actionOptionIndex");
}

R::ParamOffset g_rollActionOff{L"action"};
SG::Verdict OnRollActionPre(const SG::Call& c) {
    const int32_t off = g_rollActionOff.Of(c.function);
    if (off < 0 || !c.locals || c.locals[off] != kActionLay || !BI::ClientMustCancel()) return SG::Verdict::Run;
    return CancelAct("prop_rug_C::actionOptionIndex");
}

SG::Verdict OnPlaceHandPre(const SG::Call&) {
    if (!BI::ClientMustCancel()) return SG::Verdict::Run;
    return CancelAct("prop_rug_C::placeFromHand");
}

SG::Verdict OnPlaceGroundPre(const SG::Call&) {
    return BI::ClientMustCancel() ? SG::Verdict::Cancel : SG::Verdict::Run;
}

BW::Row g_rows[] = {
    {&kRowRugAction, kTagRugAction, &OnRugActionPre, nullptr},
    {&kRowRollAction, kTagRollAction, &OnRollActionPre, nullptr},
    {&kRowPlaceHand, kTagPlaceHand, &OnPlaceHandPre, nullptr},
    {&kRowPlaceGround, kTagPlaceGround, &OnPlaceGroundPre, nullptr},
};
BW::Set g_set{g_rows, sizeof(g_rows) / sizeof(g_rows[0]), "building_inert_rug"};

}  // namespace

void InstallWatches() { BW::Register(g_set); }

}  // namespace coop::building_inert_rug
