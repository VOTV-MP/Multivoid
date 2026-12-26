// coop/building/building_inert_rug.cpp -- see coop/building/building_inert_rug.h.

#include "coop/building/building_inert_rug.h"

#include "coop/building/building_inert.h"
#include "coop/building/building_watch.h"
#include "coop/dev/building_state_drill.h"  // [dev] the drill's red
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>

namespace coop::building_inert_rug {
namespace {

namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace BW = coop::building_watch;
namespace BI = coop::building_inert;
namespace BSD = coop::dev::building_state_drill;

UE_FACT_FN(kRowRugAction, "building_inert", L"rug_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRollAction, "building_inert", L"prop_rug_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowPlaceHand, "building_inert", L"prop_rug_C", L"placeFromHand", Declared);
UE_FACT_FN(kRowPlaceGround, "building_inert", L"prop_rug_C", L"placeOnGround", Declared);

constexpr int kTagRugAction = 0x42495230;  // 'BIR0'
constexpr int kTagRollAction = 0x42495231;
constexpr int kTagPlaceHand = 0x42495232;
constexpr int kTagPlaceGround = 0x42495233;
constexpr uint8_t kActionLay = 4;  // the roll's action that lays it, and the rug's that opens its picker

constexpr size_t kRowCount = static_cast<size_t>(RugRow::Count);
uint32_t g_cancelled[kRowCount];

// The session rule of every row, freed by the drill's red rug_inert_off alone.
bool MustCancel() {
    if (!BI::ClientMustCancel()) return false;
    if (BSD::CurrentArm() != BSD::Arm::RugInertOff) return true;
    static bool sSaid = false;
    if (!sSaid) {
        sSaid = true;
        UE_LOGW("building_inert_rug: [dev] building_state_drill=rug_inert_off -- a client's own rug and roll calls run");
    }
    return false;
}

SG::Verdict Cancel(RugRow row) {
    ++g_cancelled[static_cast<size_t>(row)];
    return SG::Verdict::Cancel;
}

// A player's own act: cancelled, with the hint.
SG::Verdict CancelAct(RugRow counted, const char* row) {
    BI::AskHint(row);
    return Cancel(counted);
}

SG::Verdict OnRugActionPre(const SG::Call& c) {
    const uint8_t action = BI::TakeOrPickerAction(c);
    if (action == 0 || !MustCancel()) return SG::Verdict::Run;
    return CancelAct(action == kActionLay ? RugRow::Picker : RugRow::TakeUp, "rug_C::actionOptionIndex");
}

R::ParamOffset g_rollActionOff{L"action"};
SG::Verdict OnRollActionPre(const SG::Call& c) {
    const int32_t off = g_rollActionOff.Of(c.function);
    if (off < 0 || !c.locals || c.locals[off] != kActionLay || !MustCancel()) return SG::Verdict::Run;
    return CancelAct(RugRow::RollAct, "prop_rug_C::actionOptionIndex");
}

SG::Verdict OnPlaceHandPre(const SG::Call&) {
    if (!MustCancel()) return SG::Verdict::Run;
    return CancelAct(RugRow::PlaceHand, "prop_rug_C::placeFromHand");
}

SG::Verdict OnPlaceGroundPre(const SG::Call&) {
    return MustCancel() ? Cancel(RugRow::PlaceGround) : SG::Verdict::Run;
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

uint32_t Cancelled(RugRow row) { return g_cancelled[static_cast<size_t>(row)]; }

}  // namespace coop::building_inert_rug
