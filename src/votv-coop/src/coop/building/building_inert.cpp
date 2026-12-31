// coop/building/building_inert.cpp -- see coop/building/building_inert.h.

#include "coop/building/building_inert.h"

#include "coop/building/building_apply.h"
#include "coop/building/building_lifecycle.h"
#include "coop/building/building_watch.h"
#include "coop/dev/building_state_drill.h"
#include "coop/notice/hint_feed.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::building_inert {
namespace {

namespace R   = ue_wrap::reflection;
namespace SG  = ue_wrap::script_gate;
namespace BW  = coop::building_watch;
namespace BSD = coop::dev::building_state_drill;

UE_FACT_FN(kRowDamage, "building_inert", L"customWall_C", L"damage", Declared);
UE_FACT_FN(kRowWetTick, "building_inert", L"customWall_wetConcrete_C", L"ReceiveTick", Declared);
// One literal on one line: the fact-row tools read a row's function name from a single string.
UE_FACT_FN(kRowOverlap, "building_inert", L"customWall_unfinished_C", L"BndEvt__customWall_unfinished_overlap_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowBuildWall, "building_inert", L"customWall_unfinished_C", L"buildWall", Declared);
UE_FACT_FN(kRowFixing, "building_inert", L"prop_wallfixer_C", L"fixing", Declared);
UE_FACT_FN(kRowCandleDest, "building_inert", L"candle_C", L"dest", Declared);

constexpr int kTagDamage = 0x42494E30;  // 'BIN0'
constexpr int kTagWetTick = 0x42494E32;
constexpr int kTagOverlap = 0x42494E33;
constexpr int kTagBuildWall = 0x42494E34;
constexpr int kTagFixing = 0x42494E3B;
constexpr int kTagCandleDest = 0x42494E3C;
// The hint a player's own act is answered with, and the counters the drill reads.
constexpr float kHintGapS = 10.f;   // world seconds between two hints said
float    g_lastHintAt = 0.f;
bool     g_haveHint = false;
uint32_t g_cancelled = 0;
uint32_t g_requested = 0;

// The display gate: one hint per kHintGapS of the world's own clock, read where the cancel runs.
void SayHint(const char* row) {
    float now = 0.f;
    if (!ue_wrap::engine::TryGetWorldTimeSeconds(now)) return;
    // A world's clock starting over (a new world, a rejoin) opens a new window.
    if (g_haveHint && now >= g_lastHintAt && now - g_lastHintAt < kHintGapS) return;
    coop::hint_feed::Style style;
    style.level = 0;
    if (!coop::hint_feed::Say(l10n::T("Building is done by the host for now."), coop::hint_feed::Kind::Refusal, style)) return;
    g_haveHint = true;
    g_lastHintAt = now;
    UE_LOGI("building_inert: hint said (%s)", row);
}

// A player's act, cancelled, asks for a hint before the display gate (the red build_hint_off asks for none). `counter`
// is the new row's own request count, or null for a row that is not counted.
void RequestHint(const char* row, uint32_t* counter) {
    if (BSD::CurrentArm() == BSD::Arm::BuildHintOff) return;
    if (counter) ++*counter;
    SayHint(row);
}

SG::Verdict Verdict() { return ClientMustCancel() ? SG::Verdict::Cancel : SG::Verdict::Run; }

// The row of a client's own cheat tool: freed by the red client_build_off alone.
bool MustCancelBuild() {
    if (!ClientMustCancel()) return false;
    if (BSD::CurrentArm() != BSD::Arm::ClientBuildOff) return true;
    static bool sSaid = false;
    if (!sSaid) {
        sSaid = true;
        UE_LOGW("building_inert: [dev] building_state_drill=client_build_off -- a client's own cheat wallfixer runs");
    }
    return false;
}

SG::Verdict CancelBuild(const char* row) {
    if (!MustCancelBuild()) return SG::Verdict::Run;
    ++g_cancelled;
    RequestHint(row, &g_requested);
    return SG::Verdict::Cancel;
}

// A player's act on a piece by a row that is not counted: cancelled with its hint.
SG::Verdict ActVerdict(const char* row) {
    if (!ClientMustCancel()) return SG::Verdict::Run;
    RequestHint(row, nullptr);
    return SG::Verdict::Cancel;
}

// The passive rows cancel in silence: no player acted.
SG::Verdict OnDamagePre(const SG::Call&) { return Verdict(); }
SG::Verdict OnWetTickPre(const SG::Call&) { return Verdict(); }
SG::Verdict OnOverlapPre(const SG::Call&) { return Verdict(); }

SG::Verdict OnBuildWallPre(const SG::Call&) { return ActVerdict("customWall_unfinished_C::buildWall"); }

// A laid candle's answer to its support's end, which spawns a prop_candle in its place: the host's candle does it, and its
// prop reaches the client. Cancelled inside the apply too, whose destroy of a support fires the same delegate.
SG::Verdict OnCandleDestPre(const SG::Call&) {
    return coop::building_lifecycle::ActiveSession(coop::net::Role::Client) ? SG::Verdict::Cancel : SG::Verdict::Run;
}

// A wallfixer's loop is cancelled only when the tool is the cheat one: its direct `health = 99` is a write no host op
// names. A normal fixer's loop still runs, so its repair of a grime crack is the grime lane's.
SG::Verdict OnFixingPre(const SG::Call& c) {
    if (!c.object || !ClientMustCancel()) return SG::Verdict::Run;
    // The slot is looked up once per class object, a miss included, so the loop's 2 Hz tick scans nothing.
    static void*   sCls = nullptr;
    static int32_t sOff = -1;
    static uint8_t sMask = 0;
    void* const cls = R::ClassOf(c.object);
    if (cls != sCls) {
        sCls = cls;
        sOff = -1;
        sMask = 0;
        if (!R::FindBoolProperty(cls, L"cheat", sOff, sMask) || sOff < 0) {
            sOff = -1;
            UE_LOGW("building_inert: the wallfixer's `cheat` property did not resolve -- its loop runs, so a cheat fixer's "
                    "health write is not cancelled (said once per class)");
        }
    }
    if (sOff < 0 || (*(static_cast<const uint8_t*>(c.object) + sOff) & sMask) == 0) return SG::Verdict::Run;
    return CancelBuild("prop_wallfixer_C::fixing");
}

BW::Row g_rows[] = {
    {&kRowDamage, kTagDamage, &OnDamagePre, nullptr},
    {&kRowWetTick, kTagWetTick, &OnWetTickPre, nullptr},
    {&kRowOverlap, kTagOverlap, &OnOverlapPre, nullptr},
    {&kRowBuildWall, kTagBuildWall, &OnBuildWallPre, nullptr},
    {&kRowFixing, kTagFixing, &OnFixingPre, nullptr},
    {&kRowCandleDest, kTagCandleDest, &OnCandleDestPre, nullptr},
};
BW::Set g_set{g_rows, sizeof(g_rows) / sizeof(g_rows[0]), "building_inert"};

}  // namespace

void InstallWatches() { BW::Register(g_set); }

namespace dev {
uint32_t Cancelled() { return g_cancelled; }
uint32_t HintRequested() { return g_requested; }
}  // namespace dev

bool ClientMustCancel() {
    if (!coop::building_lifecycle::ActiveSession(coop::net::Role::Client)) return false;
    if (coop::building_apply::InApply()) return false;
    if (BSD::CurrentArm() == BSD::Arm::InertOff || BSD::CurrentArm() == BSD::Arm::NailInertOff) {
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("building_inert: [dev] building_state_drill=%s -- a client's own change to a piece runs",
                    BSD::CurrentArm() == BSD::Arm::InertOff ? "inert_off" : "nail_inert_off");
        }
        return false;
    }
    return true;
}

}  // namespace coop::building_inert
