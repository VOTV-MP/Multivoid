// coop/dev/kerfur_colour_drill.cpp -- see coop/dev/kerfur_colour_drill.h. The arm, the words, the verdict, the
// watch and the acts both peers make; the host's and the guest's steps and the reads are in this file's siblings.

#include "coop/dev/kerfur_colour_drill.h"

#include "kerfur_colour_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_marker.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/profile.h"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::kerfur_colour_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;
using detail::Leg;
using detail::Word;

UE_FACT_FN(kRowAward, "kerfur_colour_drill", L"save_main_C", L"progressAchievement", Declared);

constexpr int kTagAward = 0x4B434F4C;  // 'KCOL'
constexpr const wchar_t* kBoxAchievement = L"kerfuro";  // what a kerfur box's BeginPlay progresses
constexpr const wchar_t* kNoSuchAchievement = L"kerfur_colour_drill_none";  // the game has no row of this name
constexpr uint8_t kActionTurnOn = 8;  // the box's event graph turns on by this action alone
constexpr float kAsideCm = 60.f;  // where an item for a hand is spawned
constexpr const char* kTag = "kerfur-colour";
constexpr const char* kLegNames[] = {
    "brain off",                   "the box the host picked",      "the creature from the box",
    "the gamer's paint",           "the guest's pick",             "the looks",
    "the creature after a rejoin", "the box after a rejoin",       "the looks after a rejoin",
    "the box after the turn-off",  "the end of the copy",          "the end of the murder kerfur",
    "the copy holding the host's disc",             "the copy moved with the disc",
    "the copy holding the disc after the rejoin",   "the copy empty after the host's take back",
    "the item in the guest's hand",                 "the copy holding what the guest gave",
    "the given item back in the guest's hand",      "the guest's note of the discs",
    "the disc the kerfur's end left",               "the item in the guest's inventory",
    "the guest's blow at the kerfur",
    "the Kerfus after the host's pick",             "the Kerfus after the guest's pick",
    "the Kerfus after the rejoin"};
static_assert(sizeof(kLegNames) / sizeof(kLegNames[0]) == static_cast<size_t>(Leg::Count), "one name a leg");

coop::net::Session* g_session = nullptr;
bool     g_saidArm = false, g_ended = false;
bool     g_watchAsked = false, g_awardWatched = false;
uint32_t g_seenAwards = 0;
uint32_t g_markBase = 0, g_read = 0;

const std::string& Arm() {
    static const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::kerfur_colour_drill);
    return s;
}

bool On() { return Arm() != "off"; }

bool IsHost() { return g_session && g_session->role() == coop::net::Role::Host; }

sg::Verdict OnAward(const sg::Call& c) {
    static R::ParamOffset s_achievement(L"achievement");
    ++g_seenAwards;
    const int32_t off = c.function && c.locals ? s_achievement.Of(c.function) : -1;
    if (off < 0 || !R::NameEquals(*reinterpret_cast<const R::FName*>(c.locals + off), kBoxAchievement))
        return sg::Verdict::Run;
    UE_LOGI("[KCOL] achievement kerfuro cancelled");
    return sg::Verdict::Cancel;
}

void Say(RV::Outcome outcome, const char* fmt, va_list ap) {
    if (g_ended) return;
    g_ended = true;
    char buf[360];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    RV::Say(kTag, outcome, "%s", buf);
    if (g_session && g_session->connected()) detail::Send(IsHost() ? Word::kDone : Word::kStop);
}

}  // namespace

namespace detail {

coop::net::Session* Sess() { return g_session; }

void Send(Word w, uint32_t value) {
    const uint32_t token = static_cast<uint32_t>(w) | (value << 8);
    if (g_session && !DM::Send(*g_session, DM::Tag::kKerfurColour, token))
        UE_LOGW("[KCOL] word %u refused by the send", static_cast<unsigned>(w));
}

bool NextWord(Word& w, uint32_t& value) {
    if (DM::Count(DM::Tag::kKerfurColour) - g_markBase <= g_read) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kKerfurColour, g_markBase + g_read);
    ++g_read;
    w = static_cast<Word>(token & 0xFFu);
    value = token >> 8;
    return true;
}

const char* LegName(Leg leg) {
    return leg < Leg::Count ? kLegNames[static_cast<size_t>(leg)] : "?";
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
void Stop() { g_ended = true; }

// The watch is proven on the call route the mod uses: a progressAchievement of a name the game has no row for does
// nothing in the game, and the watch counts it.
bool AwardWatchLive() {
    if (!g_awardWatched || !sg::IsInstalled() || !sg::IsEnabled() || !sg::NameWatchLive(kRowAward, kTagAward))
        return false;
    const uint32_t before = g_seenAwards;
    if (!ue_wrap::profile::ProgressAchievement(kNoSuchAchievement, false)) return false;
    return g_seenAwards > before;
}

bool SecondLife() {
    static const bool second = coop::config::ReadEnv("VOTVCOOP_KERFUR_COLOUR_REJOIN") == "1";
    return second;
}

void* Me() {
    void* const p = coop::players::Registry::Get().Local();
    return (p && R::IsLive(p) && E::GetController(p)) ? p : nullptr;
}

bool ShowArm() { return Arm() == "show"; }
bool HeldArm() { return Arm() == "held"; }
bool StrikeArm() { return Arm() == "strike"; }
bool AloneArm() { return Arm() == "alone"; }

void StandForPicture(void* kerfur) {
    void* const me = Me();
    ue_wrap::FVector at{};
    if (!me || !kerfur || !E::TryGetActorLocation(kerfur, at)) return Invalid("no kerfur to look at for the picture");
    E::SetControlRotation(E::GetController(me), coop::director::LookAt(E::GetCameraLocation(), at));
    UE_LOGI("[KCOL] %s: the picture stands", IsHost() ? "host" : "guest");
    Stop();
}

bool PressTurnOn(void* box) {
    void* player = coop::players::Registry::Get().Local();
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(box), L"actionOptionIndex");
    if (!player || !fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    // The hit and the looked-at component stay zeroed: a box's graph reads the action alone.
    if (!f.Set<void*>(L"player", player) || !f.Set<uint8_t>(L"action", kActionTurnOn)) return false;
    return ue_wrap::Call(box, f);
}

bool PickColour(void* box, const ue_wrap::FLinearColor& colour) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(box), L"intComs_applyColor");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<ue_wrap::FLinearColor>(L"color", colour) && ue_wrap::Call(box, f);
}

namespace {
void KeepLive(void* out, void* obj, int32_t index) {
    if (!obj || (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable))) return;
    if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
    static_cast<std::vector<void*>*>(out)->push_back(obj);
}
}  // namespace

std::vector<void*> Live(const wchar_t* className) {
    std::vector<void*> out;
    void* const cls = OI::ClassByName(className);
    if (cls) OI::ForEachInstance(cls, &KeepLive, &out);  // not loaded: no instance
    return out;
}

std::vector<void*> LiveOfKind(const wchar_t* base) {
    std::vector<void*> out;
    void* const cls = OI::ClassByName(base);
    if (cls) OI::ForEachInstanceOfKind(cls, &KeepLive, &out);
    return out;
}

void* ObjectAt(uint32_t eid) {
    EL::Element* const el = EL::Registry::Get().Get(static_cast<EL::ElementId>(eid));
    if (!el || (!IsHost() && !el->IsMirror())) return nullptr;
    return el->LiveActor();
}

void* ObjectField(void* object, const wchar_t* name) {
    const int32_t off = object ? R::FindPropertyOffset(R::ClassOf(object), name) : -1;
    if (off < 0) return nullptr;
    void* const value = *reinterpret_cast<void**>(static_cast<uint8_t*>(object) + off);
    return value && R::IsLive(value) ? value : nullptr;
}

bool HoldNew(void* me, const wchar_t* className, bool marked) {
    namespace CR = ue_wrap::class_resolve;
    if (CR::ResolveClass(className, CR::AnyFamily(), CR::Load::Immediate).state != CR::ClassState::Found) return false;
    void* const cls = R::FindClass(className);
    ue_wrap::FVector at{};
    if (!cls || !E::TryGetActorLocation(me, at)) return false;
    void* const item = E::SpawnActor(cls, ue_wrap::FVector{at.X + kAsideCm, at.Y, at.Z});
    if (!item) return false;
    if (marked) {
        namespace FD = ue_wrap::floppy_disc;
        FD::DiscContent content;
        if (!FD::EnsureResolved() || !FD::ReadDiscContent(item, content)) return false;
        content.data = {kMark};
        if (!FD::WriteDiscContent(item, content)) return false;
    }
    bool collected = false;
    return E::CallMainPlayerHoldObject(me, item, collected) && collected;
}

}  // namespace detail

void Install(coop::net::Session* session) {
    if (!On()) return;
    g_session = session;
    DM::Enable();
    detail::InstallHost();
    if (g_watchAsked || !sg::IsInstalled()) return;
    g_watchAsked = true;
    g_awardWatched = sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
    UE_LOGI("[KCOL] watch: progressAchievement %s", g_awardWatched ? "on" : "REFUSED");
}

void Tick() {
    if (!On() || g_ended) return;
    auto* s = g_session;
    if (!s || !s->running()) return;
    const bool host = s->role() == coop::net::Role::Host;
    if (!g_saidArm) {
        g_saidArm = true;
        UE_LOGI("[KCOL] %s armed", host ? "host" : "guest");
    }
    if (host) detail::HostTick();
    else if (s->connected()) detail::GuestTick();
}

void OnDisconnect() {
    if (!On()) return;
    // The host's session lives on when its guest leaves to join again: the steps go on from there.
    if (g_session && g_session->running() && g_session->role() == coop::net::Role::Host) return;
    detail::ResetHost();
    detail::ResetGuest();
    g_saidArm = g_ended = false;
    g_markBase = DM::Count(DM::Tag::kKerfurColour);
    g_read = 0;
}

}  // namespace coop::dev::kerfur_colour_drill
