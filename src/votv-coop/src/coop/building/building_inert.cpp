// coop/building/building_inert.cpp -- see coop/building/building_inert.h.

#include "coop/building/building_inert.h"

#include "coop/building/building_apply.h"
#include "coop/building/building_lifecycle.h"
#include "coop/building/building_watch.h"
#include "coop/dev/building_state_drill.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::building_inert {
namespace {

namespace R   = ue_wrap::reflection;
namespace SG  = ue_wrap::script_gate;
namespace BW  = coop::building_watch;
namespace BSD = coop::dev::building_state_drill;

UE_FACT_FN(kRowDamage, "building_inert", L"customWall_C", L"damage", Declared);
UE_FACT_FN(kRowFix, "building_inert", L"customWall_C", L"fix", Declared);
UE_FACT_FN(kRowWetTick, "building_inert", L"customWall_wetConcrete_C", L"ReceiveTick", Declared);
// One literal on one line: the fact-row tools read a row's function name from a single string.
UE_FACT_FN(kRowOverlap, "building_inert", L"customWall_unfinished_C", L"BndEvt__customWall_unfinished_overlap_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowBuildWall, "building_inert", L"customWall_unfinished_C", L"buildWall", Declared);
UE_FACT_FN(kRowPosterAction, "building_inert", L"poster_C", L"actionOptionIndex", Declared);

constexpr int kTagDamage = 0x42494E30;  // 'BIN0'
constexpr int kTagFix = 0x42494E31;
constexpr int kTagWetTick = 0x42494E32;
constexpr int kTagOverlap = 0x42494E33;
constexpr int kTagBuildWall = 0x42494E34;
constexpr int kTagAction = 0x42494E35;
// The poster's take and its change action (the picker): the two a client may not run.
constexpr uint8_t kActionTake = 7;
constexpr uint8_t kActionPicker = 4;

// Whether this call is a client's own change to a piece: on a client during a session, and not the apply's own. The
// building state drill's red lets it through.
bool MustCancel() {
    if (!coop::building_lifecycle::ActiveSession(coop::net::Role::Client)) return false;
    if (coop::building_apply::InApply()) return false;
    if (BSD::CurrentArm() == BSD::Arm::InertOff) {
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("building_inert: [dev] building_state_drill=inert_off -- a client's own change to a piece runs");
        }
        return false;
    }
    return true;
}

SG::Verdict Verdict() { return MustCancel() ? SG::Verdict::Cancel : SG::Verdict::Run; }

SG::Verdict OnDamagePre(const SG::Call&) { return Verdict(); }
SG::Verdict OnWetTickPre(const SG::Call&) { return Verdict(); }
SG::Verdict OnOverlapPre(const SG::Call&) { return Verdict(); }
SG::Verdict OnBuildWallPre(const SG::Call&) { return Verdict(); }

// The cancelled body leaves its out parameter as the caller set it, and the wallfixer's local starts false, which spends
// concrete on a wall the host did not ask it to fix: `isFine` is written true, "this wall needs nothing".
R::ParamOffset g_isFineOff{L"isFine"};
SG::Verdict OnFixPre(const SG::Call& c) {
    if (!MustCancel()) return SG::Verdict::Run;
    const int32_t off = g_isFineOff.Of(c.function);
    if (uint8_t* out = off >= 0 ? SG::OutParamPtr(c, off) : nullptr) *out = 1;
    return SG::Verdict::Cancel;
}

R::ParamOffset g_actionOff{L"action"};
SG::Verdict OnPosterActionPre(const SG::Call& c) {
    const int32_t off = g_actionOff.Of(c.function);
    if (off < 0 || !c.locals) return SG::Verdict::Run;
    const uint8_t action = c.locals[off];
    if (action != kActionTake && action != kActionPicker) return SG::Verdict::Run;
    return Verdict();
}

BW::Row g_rows[] = {
    {&kRowDamage, kTagDamage, &OnDamagePre, nullptr},
    {&kRowFix, kTagFix, &OnFixPre, nullptr},
    {&kRowWetTick, kTagWetTick, &OnWetTickPre, nullptr},
    {&kRowOverlap, kTagOverlap, &OnOverlapPre, nullptr},
    {&kRowBuildWall, kTagBuildWall, &OnBuildWallPre, nullptr},
    {&kRowPosterAction, kTagAction, &OnPosterActionPre, nullptr},
};
BW::Set g_set{g_rows, sizeof(g_rows) / sizeof(g_rows[0]), "building_inert"};

}  // namespace

void TickWatches() { BW::Drive(g_set); }

}  // namespace coop::building_inert
