// coop/dev/kerfur_convert_drill.cpp -- see coop/dev/kerfur_convert_drill.h. The arms, the words, the verdict, the two
// watches and the reads both peers make; the host's and the guest's steps are in this file's siblings.

#include "coop/dev/kerfur_convert_drill.h"

#include "kerfur_convert_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/kerfur_inline_turn_on.h"  // kAction
#include "coop/dev/drill_marker.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/profile.h"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::kerfur_convert_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;
using detail::Arm;
using detail::Word;

UE_FACT_FN(kRowAward, "kerfur_convert_drill", L"save_main_C", L"progressAchievement", Declared);
UE_FACT_FN(kRowAction, "kerfur_convert_drill", nullptr, L"actionOptionIndex", AnyClass);

constexpr int kTagAward = 1, kTagAction = 2;
constexpr const wchar_t* kBoxAchievement = L"kerfuro";   // what a kerfur box's BeginPlay progresses
constexpr const wchar_t* kNoSuchAchievement = L"kerfur_convert_drill_none";  // the game has no row of this name
constexpr const char* kTag = "kerfur-convert";

coop::net::Session* g_session = nullptr;
bool     g_saidArm = false, g_ended = false;
bool     g_watchAsked = false, g_awardWatched = false;
uint32_t g_seenAwards = 0;
uint32_t g_markBase = 0, g_read = 0;

// The watched box.
void*    g_box = nullptr;
int32_t  g_boxIdx = -1;
uint32_t g_boxRuns = 0;
bool     g_boxStood = false;

sg::Verdict OnAward(const sg::Call& c) {
    static R::ParamOffset s_achievement(L"achievement");
    ++g_seenAwards;
    const int32_t off = c.function && c.locals ? s_achievement.Of(c.function) : -1;
    if (off < 0 || !R::NameEquals(*reinterpret_cast<const R::FName*>(c.locals + off), kBoxAchievement))
        return sg::Verdict::Run;
    UE_LOGI("[KERFUR-DRILL] achievement kerfuro cancelled");
    return sg::Verdict::Cancel;
}

void OnActionPost(const sg::Call& c) {
    if (!g_box || c.object != g_box) return;
    ++g_boxRuns;
    g_boxStood = R::IsLiveByIndex(g_box, g_boxIdx);
}

void Say(RV::Outcome outcome, const char* fmt, va_list ap) {
    if (g_ended) return;
    g_ended = true;
    char buf[400];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    RV::Say(kTag, outcome, "%s", buf);
    if (g_session && g_session->role() == coop::net::Role::Host && g_session->connected()) detail::Send(Word::kDone);
}

}  // namespace

namespace detail {

const char* Text(Why why) {
    switch (why) {
    case Why::CreatureRanHere:  return "the creature was destroyed on the guest's machine by its turn_off";
    case Why::BoxRanHere:       return "the box's turn-on ran on the guest's machine";
    case Why::NotOneBox:        return "the guest saw more than one box mirror";
    case Why::NotOneCreature:   return "the guest saw other than one new creature mirror";
    case Why::LocalCreature:    return "the guest holds a creature of the class that is no mirror";
    case Why::OwnDiscGone:      return "the guest's own disc is gone";
    case Why::CarriedDisc:      return "the carried disc did not arrive once";
    case Why::NoCreatureMirror: return "the spawned creature's mirror gave no location";
    case Why::NoGreenDisc:      return "the guest's own disc did not spawn";
    case Why::NoDispatch:       return "a verb's call did not dispatch";
    case Why::BoxGone:          return "the box mirror was gone before its press";
    case Why::NoRequest:        return "the guest's request was refused by its own send";
    default:                    return "an unknown reason";
    }
}

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::kerfur_convert_drill);
        return v == "omega" ? Arm::Omega : v == "gamer" ? Arm::Gamer : v == "col" ? Arm::Col
               : v == "alone" ? Arm::Alone : Arm::Off;
    }();
    return arm;
}

const Kind& CurrentKind() {
    static constexpr Kind kOmega{L"kerfurOmega_C", L"prop_kerfurOmega_C"};
    static constexpr Kind kGamer{L"kerfurOmega_col_gamer_C", L"prop_kerfurOmega_col_gamer_C"};
    static constexpr Kind kCol{L"kerfurOmega_col_C", L"prop_kerfurOmega_col_C"};
    const Arm arm = CurrentArm();
    return arm == Arm::Omega ? kOmega : arm == Arm::Col ? kCol : kGamer;
}

coop::net::Session* Sess() { return g_session; }

void Send(Word w, uint32_t value) {
    const uint32_t token = static_cast<uint32_t>(w) | (value << 8);
    if (g_session && !DM::Send(*g_session, DM::Tag::kKerfurConvert, token))
        UE_LOGW("[KERFUR-DRILL] word %u refused by the send", static_cast<unsigned>(w));
}

bool NextWord(Word& w, uint32_t& value) {
    if (DM::Count(DM::Tag::kKerfurConvert) - g_markBase <= g_read) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kKerfurConvert, g_markBase + g_read);
    ++g_read;
    w = static_cast<Word>(token & 0xFFu);
    value = token >> 8;
    return true;
}

void Pass(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Pass, fmt, ap);
    va_end(ap);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Fail, fmt, ap);
    va_end(ap);
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Invalid, fmt, ap);
    va_end(ap);
}

bool Ended() { return g_ended; }

// The watch is proven on the call route the mod uses: a progressAchievement of a name the game has no row for does
// nothing in the game, and the watch counts it.
bool AwardWatchLive() {
    if (!g_awardWatched || !sg::IsInstalled() || !sg::IsEnabled() || !sg::NameWatchLive(kRowAward, kTagAward))
        return false;
    const uint32_t before = g_seenAwards;
    if (!ue_wrap::profile::ProgressAchievement(kNoSuchAchievement, false)) return false;
    return g_seenAwards > before;
}

void* Me() {
    void* const p = coop::players::Registry::Get().Local();
    return (p && R::IsLive(p) && E::GetController(p)) ? p : nullptr;
}

bool PressTurnOn(void* box) {
    void* player = coop::players::Registry::Get().Local();
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(box), L"actionOptionIndex");
    if (!player || !fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    // The hit and the looked-at component stay zeroed: a box's graph reads the action alone.
    if (!f.Set<void*>(L"player", player) || !f.Set<uint8_t>(L"action", coop::kerfur_inline_turn_on::kAction))
        return false;
    return ue_wrap::Call(box, f);
}

std::vector<void*> Live(const wchar_t* className) {
    std::vector<void*> out;
    void* cls = OI::ClassByName(className);
    if (!cls) return out;  // not loaded: no instance
    OI::ForEachInstance(cls, [](void* p, void* obj, int32_t index) {
        if (!obj || (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable))) return;
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        static_cast<std::vector<void*>*>(p)->push_back(obj);
    }, &out);
    return out;
}

// Each instance resolved to its element, so a call costs the class's instances, never every mirror of its kind.
std::vector<EL::Element*> Mirrors(const wchar_t* className) {
    std::vector<EL::Element*> out;
    auto& reg = EL::Registry::Get();
    for (void* obj : Live(className)) {
        EL::Element* el = reg.Get(reg.EidForActor(obj));
        if (el && el->IsMirror() && el->GetActor() == obj) out.push_back(el);
    }
    return out;
}

void WatchBox(void* box) {
    g_box = box;
    g_boxIdx = box ? R::InternalIndexOf(box) : -1;
    g_boxRuns = 0;
    g_boxStood = false;
}

uint32_t BoxRuns() { return g_boxRuns; }
bool BoxStood() { return g_boxStood; }

}  // namespace detail

void Install(coop::net::Session* session) {
    const Arm arm = detail::CurrentArm();
    if (arm == Arm::Off) return;
    g_session = session;
    DM::Enable();
    if (g_watchAsked || !sg::IsInstalled()) return;
    g_watchAsked = true;
    g_awardWatched = sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
    const bool action = arm == Arm::Alone || sg::WatchName(kRowAction, kTagAction, nullptr, &OnActionPost);
    UE_LOGI("[KERFUR-DRILL] watches: progressAchievement %s, actionOptionIndex %s", g_awardWatched ? "on" : "REFUSED",
            action ? "on" : "REFUSED");
}

void Tick() {
    const Arm arm = detail::CurrentArm();
    if (arm == Arm::Off || g_ended) return;
    auto* s = g_session;
    if (!s || !s->running()) return;
    const bool host = s->role() == coop::net::Role::Host;
    if (!g_saidArm) {
        g_saidArm = true;
        UE_LOGI("[KERFUR-DRILL] %s armed", host ? "host" : "client");
    }
    if (arm == Arm::Alone) {
        if (host) detail::AloneTick();
        return;
    }
    if (host) detail::HostTick();
    else if (s->connected()) detail::GuestTick();
}

void OnDisconnect() {
    if (detail::CurrentArm() == Arm::Off) return;
    detail::WatchBox(nullptr);
    detail::ResetHost();
    detail::ResetGuest();
    g_saidArm = g_ended = false;
    g_markBase = DM::Count(DM::Tag::kKerfurConvert);
    g_read = 0;
    g_session = nullptr;
}

}  // namespace coop::dev::kerfur_convert_drill
