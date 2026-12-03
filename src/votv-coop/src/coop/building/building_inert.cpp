// coop/building/building_inert.cpp -- see coop/building/building_inert.h.

#include "coop/building/building_inert.h"

#include "coop/building/building_apply.h"
#include "coop/building/building_lifecycle.h"
#include "coop/building/building_watch.h"
#include "coop/dev/building_state_drill.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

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
UE_FACT_FN(kRowBuilderUse, "building_inert", L"prop_wallbuilder_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowBuilderAdd, "building_inert", L"prop_wallbuilder_C", L"addWall", Declared);
UE_FACT_FN(kRowPosterPut, "building_inert", L"prop_poster_C", L"put", Declared);
UE_FACT_FN(kRowNailUse, "building_inert", L"prop_nail_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowTryGetNail, "building_inert", L"mainPlayer_C", L"tryGetNail", Declared);
UE_FACT_FN(kRowFixing, "building_inert", L"prop_wallfixer_C", L"fixing", Declared);

constexpr int kTagDamage = 0x42494E30;  // 'BIN0'
constexpr int kTagFix = 0x42494E31;
constexpr int kTagWetTick = 0x42494E32;
constexpr int kTagOverlap = 0x42494E33;
constexpr int kTagBuildWall = 0x42494E34;
constexpr int kTagAction = 0x42494E35;
constexpr int kTagBuilderUse = 0x42494E36;
constexpr int kTagBuilderAdd = 0x42494E37;
constexpr int kTagPosterPut = 0x42494E38;
constexpr int kTagNailUse = 0x42494E39;
constexpr int kTagTryGetNail = 0x42494E3A;
constexpr int kTagFixing = 0x42494E3B;
// The poster's take and its change action (the picker): the two a client may not run.
constexpr uint8_t kActionTake = 7;
constexpr uint8_t kActionPicker = 4;

// The hint a player's own act is answered with, and the counters the drill reads.
constexpr float kHintGapS = 10.f;   // world seconds between two hints said
constexpr size_t kActCount = static_cast<size_t>(dev::Act::Count);
float    g_lastHintAt = 0.f;
bool     g_haveHint = false;
uint32_t g_cancelled[kActCount];
uint32_t g_requested[kActCount];

// The display gate: one hint per kHintGapS of the world's own clock, read where the cancel runs.
void SayHint(const char* row) {
    float now = 0.f;
    if (!ue_wrap::engine::TryGetWorldTimeSeconds(now)) return;
    // A world's clock starting over (a new world, a rejoin) opens a new window.
    if (g_haveHint && now >= g_lastHintAt && now - g_lastHintAt < kHintGapS) return;
    void* const local = coop::players::Registry::Get().Local();
    const char* const line = l10n::T("Building is done by the host for now.");
    std::wstring text;
    if (!local || !coop::text::FromUtf8Strict(line, std::strlen(line), &text) ||
        !ue_wrap::votv_lib::AddHint(text, 0, local))
        return;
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

// coop/building/building_ask's hook; see the header.
AskFn g_ask = nullptr;

// The rows this lane added for a client's own tools: each freed by the red client_build_off alone.
bool MustCancelBuild() {
    if (!ClientMustCancel()) return false;
    if (BSD::CurrentArm() != BSD::Arm::ClientBuildOff) return true;
    static bool sSaid = false;
    if (!sSaid) {
        sSaid = true;
        UE_LOGW("building_inert: [dev] building_state_drill=client_build_off -- a client's own build tools run");
    }
    return false;
}

SG::Verdict CancelBuild(dev::Act act, const char* row, AskAct ask, const SG::Call& c) {
    if (!MustCancelBuild()) return SG::Verdict::Run;
    switch (Ask(ask, c)) {
    case AskAnswer::Run: return SG::Verdict::Run;
    case AskAnswer::Cancel: return SG::Verdict::Cancel;
    case AskAnswer::None: break;
    }
    ++g_cancelled[static_cast<size_t>(act)];
    RequestHint(row, &g_requested[static_cast<size_t>(act)]);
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

// The cancelled body leaves its out parameter as the caller set it, and the wallfixer's local starts false, which spends
// concrete on a wall the host did not ask it to fix: `isFine` is written true, "this wall needs nothing".
R::ParamOffset g_isFineOff{L"isFine"};
SG::Verdict OnFixPre(const SG::Call& c) {
    if (!ClientMustCancel()) return SG::Verdict::Run;
    const int32_t off = g_isFineOff.Of(c.function);
    if (uint8_t* out = off >= 0 ? SG::OutParamPtr(c, off) : nullptr) *out = 1;
    if (Ask(AskAct::WallFix, c) != AskAnswer::None) return SG::Verdict::Cancel;   // the hook wrote isFine and asked
    RequestHint("customWall_C::fix", nullptr);
    return SG::Verdict::Cancel;
}

R::ParamOffset g_actionOff{L"action"};
SG::Verdict OnPosterActionPre(const SG::Call& c) {
    const int32_t off = g_actionOff.Of(c.function);
    if (off < 0 || !c.locals) return SG::Verdict::Run;
    const uint8_t action = c.locals[off];
    if (action != kActionTake && action != kActionPicker) return SG::Verdict::Run;
    if (!ClientMustCancel()) return SG::Verdict::Run;
    switch (Ask(action == kActionTake ? AskAct::PosterTake : AskAct::PosterPicker, c)) {
    case AskAnswer::Run: return SG::Verdict::Run;
    case AskAnswer::Cancel: return SG::Verdict::Cancel;
    case AskAnswer::None: break;
    }
    return ActVerdict("poster_C::actionOptionIndex");
}

SG::Verdict OnBuilderUsePre(const SG::Call& c) {
    // With the hook the press runs: the tool's preview and its release's addWall, which the hook asks of the host.
    if (g_ask && BSD::CurrentArm() == BSD::Arm::Off && MustCancelBuild()) return SG::Verdict::Run;
    return CancelBuild(dev::Act::BuilderUse, "prop_wallbuilder_C::playerHandUse_LMB", AskAct::BuilderAdd, c);
}

// A tool's bool property cleared in place.
bool ClearBool(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return false;
    *(static_cast<uint8_t*>(obj) + off) &= static_cast<uint8_t>(~mask);
    return true;
}

// The release is the one caller of addWall. A cancelled one clears the tool's `editing`, so no ghost is left: the tool's
// own tick shows its cube from `isHit && editing`. Its pivot and text widget stay shown until the right click, the one
// path of the tool that hides them.
SG::Verdict OnBuilderAddPre(const SG::Call& c) {
    const SG::Verdict v = CancelBuild(dev::Act::BuilderAdd, "prop_wallbuilder_C::addWall", AskAct::BuilderAdd, c);
    if (v == SG::Verdict::Cancel && c.object) ClearBool(c.object, L"editing");
    return v;
}

SG::Verdict OnPosterPutPre(const SG::Call& c) {
    return CancelBuild(dev::Act::PosterPut, "prop_poster_C::put", AskAct::PosterPut, c);
}
SG::Verdict OnNailUsePre(const SG::Call& c) {
    return CancelBuild(dev::Act::NailUse, "prop_nail_C::playerHandUse_LMB", AskAct::NailUse, c);
}

// The one nail source of the nailgun and the hammer: `success` is written false, as `isFine` is written above, so the
// caller spawns nothing and spends no pocket nail.
R::ParamOffset g_successOff{L"success"};
SG::Verdict OnTryGetNailPre(const SG::Call& c) {
    const SG::Verdict v = CancelBuild(dev::Act::TryGetNail, "mainPlayer_C::tryGetNail", AskAct::TryGetNail, c);
    if (v != SG::Verdict::Cancel) return v;
    const int32_t off = g_successOff.Of(c.function);
    if (uint8_t* out = off >= 0 ? SG::OutParamPtr(c, off) : nullptr) {
        *out = 0;
        return v;
    }
    static bool sSaid = false;
    if (!sSaid) {
        sSaid = true;
        UE_LOGW("building_inert: tryGetNail's `success` out slot did not resolve (param offset %d) -- the cancel still runs, "
                "but a stale true in the caller's frame can let a nailgun shot through (said once)", static_cast<int>(off));
    }
    return v;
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
    return CancelBuild(dev::Act::FixerFixing, "prop_wallfixer_C::fixing", AskAct::WallFix, c);
}

BW::Row g_rows[] = {
    {&kRowDamage, kTagDamage, &OnDamagePre, nullptr},
    {&kRowFix, kTagFix, &OnFixPre, nullptr},
    {&kRowWetTick, kTagWetTick, &OnWetTickPre, nullptr},
    {&kRowOverlap, kTagOverlap, &OnOverlapPre, nullptr},
    {&kRowBuildWall, kTagBuildWall, &OnBuildWallPre, nullptr},
    {&kRowPosterAction, kTagAction, &OnPosterActionPre, nullptr},
    {&kRowBuilderUse, kTagBuilderUse, &OnBuilderUsePre, nullptr},
    {&kRowBuilderAdd, kTagBuilderAdd, &OnBuilderAddPre, nullptr},
    {&kRowPosterPut, kTagPosterPut, &OnPosterPutPre, nullptr},
    {&kRowNailUse, kTagNailUse, &OnNailUsePre, nullptr},
    {&kRowTryGetNail, kTagTryGetNail, &OnTryGetNailPre, nullptr},
    {&kRowFixing, kTagFixing, &OnFixingPre, nullptr},
};
BW::Set g_set{g_rows, sizeof(g_rows) / sizeof(g_rows[0]), "building_inert"};

}  // namespace

void TickWatches() { BW::Drive(g_set); }

void SetAskHook(AskFn fn) { g_ask = fn; }

AskAnswer Ask(AskAct act, const SG::Call& call) {
    if (!g_ask || BSD::CurrentArm() != BSD::Arm::Off) return AskAnswer::None;
    return g_ask(act, call);
}

namespace dev {
uint32_t Cancelled(Act a) { return g_cancelled[static_cast<size_t>(a)]; }
uint32_t HintRequested(Act a) { return g_requested[static_cast<size_t>(a)]; }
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
