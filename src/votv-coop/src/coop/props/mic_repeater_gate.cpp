// coop/props/mic_repeater_gate.cpp -- see coop/props/mic_repeater_gate.h.

#include "coop/props/mic_repeater_gate.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/mic_toy_drill.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_record_claims.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/mic_repeater.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>

namespace coop::mic_repeater_gate {
namespace {

namespace SG = ue_wrap::script_gate;
namespace SR = ue_wrap::save_record;
namespace MR = ue_wrap::mic_repeater;
namespace R  = ue_wrap::reflection;

// prop_micRepeater.cpp: startStreaming activates the stream's capture; the stream button is actionOptionIndex's action
// 13; loadData and getData carry isStreaming at bools[1][0].
UE_FACT_FN(kRowAction, "mic_repeater_gate", L"prop_micRepeater_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowStart, "mic_repeater_gate", L"prop_micRepeater_C", L"startStreaming", Declared);
UE_FACT_FN(kRowLoad, "mic_repeater_gate", L"prop_micRepeater_C", L"loadData", Declared);
UE_FACT_FN(kRowGet, "mic_repeater_gate", L"prop_micRepeater_C", L"getData", Declared);
constexpr int kTagAction = 0x4D520001, kTagStart = 0x4D520002, kTagLoad = 0x4D520003, kTagGet = 0x4D520004;  // 'MR'

constexpr uint8_t kActionStream = 13;   // enum_interactionActions: the toy's start and stop of the stream
constexpr size_t kStreamOuter = 1, kStreamFirst = 0;   // isStreaming's place in the record's bools

uintptr_t g_pressBit = 0;   // the scope mark of this machine's player's press
// The session's counts, game thread.
uint64_t g_presses = 0, g_refused = 0, g_loadsSetOff = 0, g_records = 0;
bool g_unwrittenSaid = false;

// [dev] The drill's hold: null and false as shipped. Read by the PREs on the game thread.
dev::StartGuard g_guard = nullptr;
bool g_ruleOff = false, g_recordRuleOff = false;
uint32_t g_recordsSeen = 0;

// A parameter of the running body: a reference parameter's storage is the caller's.
const uint8_t* Param(const SG::Call& c, R::ParamOffset& off) {
    const int32_t o = off.Of(c.function);
    if (o < 0 || !c.locals) return nullptr;
    const uint8_t* const ref = SG::OutParamPtr(c, o);
    return ref ? ref : c.locals + o;
}

SG::Verdict OnActionPre(const SG::Call& c) {
    if (!coop::spawn_authority::IsActiveClientSession()) return SG::Verdict::Run;
    static R::ParamOffset sPlayer{L"player"}, sAction{L"action"};
    const uint8_t* const action = Param(c, sAction);
    const uint8_t* const player = Param(c, sPlayer);
    if (!action || !player || *action != kActionStream) return SG::Verdict::Run;
    void* who = nullptr;
    std::memcpy(&who, player, sizeof(who));
    if (!coop::players::Registry::Get().IsLocal(who)) return SG::Verdict::Run;
    ++g_presses;
    SG::MarkScope(c, g_pressBit);
    return SG::Verdict::Run;
}

SG::Verdict OnStartPre(const SG::Call& c) {
    if (!g_ruleOff && coop::spawn_authority::IsActiveClientSession() &&
        SG::FindMarkedScope(c.object, g_pressBit, nullptr) == 0) {
        const uint64_t n = ++g_refused;
        if ((n & (n - 1)) == 0)
            UE_LOGI("mic_repeater_gate: client-refuse %p (call #%llu) -- no press of this player started it", c.object,
                    static_cast<unsigned long long>(n));
        return SG::Verdict::Cancel;
    }
    if (g_guard && g_guard(c.object)) return SG::Verdict::Cancel;   // [dev] asked last: no drill's run starts a stream
    return SG::Verdict::Run;
}

void OnLoadPost(const SG::Call& c) {
    if (g_ruleOff || g_recordRuleOff || !coop::spawn_authority::IsActiveClientSession()) return;
    bool loaded = false, active = false;
    const bool read = MR::ReadStreaming(c.object, loaded);
    MR::ReadCaptureActive(c.object, active);   // false when it does not read
    if (!MR::WriteStreaming(c.object, active)) {
        if (!g_unwrittenSaid) {
            g_unwrittenSaid = true;
            UE_LOGE("mic_repeater_gate: a toy's isStreaming did not resolve -- a loaded value stands on it (said once)");
        }
        return;
    }
    if (read && loaded && !active) ++g_loadsSetOff;
}

void OnGetPost(const SG::Call& c) {
    ++g_recordsSeen;
    if (g_ruleOff || g_recordRuleOff || !coop::spawn_authority::IsActiveClientSession()) return;
    static R::ParamOffset sData{L"data"};
    const int32_t off = sData.Of(c.function);
    uint8_t* const data = off >= 0 ? SG::OutParamPtr(c, off) : nullptr;
    if (data && SR::WriteBoolAt(data, kStreamOuter, kStreamFirst, false)) {
        ++g_records;
        return;
    }
    if (!g_unwrittenSaid) {
        g_unwrittenSaid = true;
        UE_LOGE("mic_repeater_gate: a toy's record has no readable bools[1][0] -- it goes as the game wrote it (said once)");
    }
}

// The host takes no guest's value of the field, on a newborn from a dropped piece and in a hand's mirror too. A record
// that says true is refused; one that says false, or has no such field, asks for nothing: the host's value stays unsaid.
coop::prop_record_claims::Judged JudgeStream(void*, uint8_t, const SR::SaveRecord& rec) {
    const bool asks = rec.bools.size() > kStreamOuter && rec.bools[kStreamOuter].size() > kStreamFirst &&
                      rec.bools[kStreamOuter][kStreamFirst] != 0;
    return asks ? coop::prop_record_claims::Judged::Refuse : coop::prop_record_claims::Judged::Own;
}

struct Watch {
    const ue_wrap::facts::Function* row;
    int tag;
    SG::PreFn pre;
    SG::PostFn post;
};
constexpr Watch kWatches[] = {
    {&kRowAction, kTagAction, &OnActionPre, nullptr},
    {&kRowStart, kTagStart, &OnStartPre, nullptr},
    {&kRowLoad, kTagLoad, nullptr, &OnLoadPost},
    {&kRowGet, kTagGet, nullptr, &OnGetPost},
};

}  // namespace

void Install() {
    static bool s_installed = false;   // game thread
    if (s_installed) return;
    s_installed = true;
    // [dev] The drill's guard stands before the watches do, and a rule is turned off only behind it.
    if (coop::dev::mic_toy_drill::IsEnabled()) dev::SetStartGuard(&coop::dev::mic_toy_drill::StopStart);
    g_ruleOff = g_guard && coop::config::ResolveFlag(coop::config_registry::rows::mic_toy_rule_off);
    g_recordRuleOff = g_guard && coop::config::ResolveFlag(coop::config_registry::rows::mic_toy_own_record_off);
    if (g_guard)
        UE_LOGW("mic_repeater_gate: [dev] the drill's guard is set -- no toy's stream body runs on this machine%s%s",
                g_ruleOff ? "; the rule is off (red)" : "",
                g_recordRuleOff ? "; a guest's two rules on the record are off" : "");
    g_pressBit = SG::ScopeBitFor(&g_pressBit);
    if (g_pressBit == 0)
        UE_LOGE("mic_repeater_gate: no scope mark left -- a client's press cannot start the toy's stream");
    int watched = 0;
    for (const Watch& w : kWatches) {
        if (SG::WatchName(*w.row, w.tag, w.pre, w.post)) {
            ++watched;
        } else {
            UE_LOGE("mic_repeater_gate: the watch on %ls::%ls did not register -- a client runs it unjudged",
                    w.row->Class(), w.row->Name());
        }
    }
    if (!g_ruleOff)
        coop::prop_record_claims::DeclareFieldsOwnedElsewhere(
            MR::kClassName,
            {{SR::RecordGroup::Bools, static_cast<uint8_t>(kStreamOuter), static_cast<uint8_t>(kStreamFirst), 1}},
            coop::prop_record_claims::KeepScope::HostOnly, &JudgeStream);
    UE_LOGI("mic_repeater_gate: %d/%d watches registered by class and name; they act only on an active client session",
            watched, static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0])));
}

void OnDisconnect() {
    if (g_presses || g_refused || g_loadsSetOff || g_records)
        UE_LOGI("mic_repeater_gate: this session saw %llu own presses, refused %llu stream starts, set %llu loaded toys "
                "off and wrote %llu records off", static_cast<unsigned long long>(g_presses),
                static_cast<unsigned long long>(g_refused), static_cast<unsigned long long>(g_loadsSetOff),
                static_cast<unsigned long long>(g_records));
    g_presses = g_refused = g_loadsSetOff = g_records = 0;
    g_unwrittenSaid = false;
}

namespace dev {
void SetStartGuard(StartGuard guard) { g_guard = guard; }
bool GuardLive() { return g_guard && SG::NameWatchLive(kRowStart, kTagStart); }
bool RuleOff() { return g_ruleOff; }
bool RecordRuleOff() { return g_recordRuleOff; }
uint32_t RecordsSeen() { return g_recordsSeen; }
}  // namespace dev

}  // namespace coop::mic_repeater_gate
