// coop/dev/self_end_drill.cpp -- see coop/dev/self_end_drill.h: the row, the tables, the words, the verdict, the
// achievement watch, the guard and the health put back. The steps are in this file's siblings.

#include "coop/dev/self_end_drill.h"

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hold.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/profile.h"

#include <cmath>
#include <string>

namespace coop::dev::self_end_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;
namespace V  = ue_wrap::vitals;

UE_FACT_FN(kRowAward, "self_end_drill", L"save_main_C", L"progressAchievement", Declared);

constexpr int kTagAward = 21;
constexpr const wchar_t* kNoSuchAchievement = L"self_end_drill_none";  // the game has no row of this name
constexpr const char* kTag = "self-end";
constexpr int   kAskAfter = 3;       // looks for the host's destroy to have left before the guest is asked
constexpr float kOffMineCm = 250.f;  // the guest's puppet this far from the mine is off it

coop::net::Session* g_session = nullptr;
bool     g_saidArm = false, g_ended = false, g_watchAsked = false, g_awardWatched = false;
uint32_t g_seenAwards = 0;
uint32_t g_markBase = 0, g_read = 0;
int      g_invinc = -1;
float    g_health = -1.f;

detail::Mode ResolveMode() {
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::self_end_drill);
    if (v == "run") return detail::Mode::Run;
    if (v == "reds") return detail::Mode::Reds;
    if (v == "alone") return detail::Mode::Alone;
    return v == "join_armed" ? detail::Mode::JoinArmed : detail::Mode::Off;
}

// Every achievement, not one: the legs' explosions and deaths may progress rows this file does not name.
sg::Verdict OnAward(const sg::Call&) {
    ++g_seenAwards;
    UE_LOGI("[SELF-END] an achievement's progress cancelled");
    return sg::Verdict::Cancel;
}

}  // namespace

namespace detail {

Mode ModeNow() {
    static const Mode mode = ResolveMode();
    return mode;
}

const KindDef& Def(Kind kind) {
    static constexpr KindDef kKinds[] = {
        {"flare", L"prop_flareGren_C", L"/Game/objects/prop_flareGren.prop_flareGren_C", L"flaregun_g"},
        {"mine", L"prop_landmine_C", L"/Game/objects/prop_landmine.prop_landmine_C", nullptr},
        {"lithium", L"prop_lithium_C", L"/Game/objects/prop_lithium.prop_lithium_C", L"lithium"},
        {"impostor", L"prop_impostor_C", L"/Game/objects/prop_impostor.prop_impostor_C", nullptr},
        {"comet", L"prop_comet_C", L"/Game/objects/prop_comet.prop_comet_C", L"sig_comet_0"},
    };
    return kKinds[static_cast<int>(kind)];
}

const char* Name(Leg leg) {
    static constexpr const char* kNames[] = {"flare",        "wall",  "lithium",        "mine",       "impostor near",
                                             "impostor far", "comet", "forged contact", "armed mine", "close"};
    return kNames[static_cast<int>(leg)];
}

Kind KindOf(Leg leg) {
    switch (leg) {
    case Leg::Lithium:
    case Leg::Forged: return Kind::Lithium;
    case Leg::Mine:
    case Leg::Armed:  return Kind::Mine;
    case Leg::Near:
    case Leg::Far:    return Kind::Impostor;
    case Leg::Comet:  return Kind::Comet;
    default:          return Kind::Flare;
    }
}

coop::net::Session* Sess() { return g_session; }

const char* Peer() { return g_session && g_session->role() == coop::net::Role::Host ? "host" : "client"; }

uint32_t LocalSlot() { return coop::players::Registry::Get().LocalPeerId(); }

const char* Text(Why why) {
    switch (why) {
    case Why::NoClass: return "the thing's class did not load";
    case Why::NoRoom:  return "no clear direction from the player";
    case Why::NoHand:  return "the hand never held the thing";
    case Why::NoThrow: return "the throw did not run";
    case Why::Frozen:  return "no checked stand beside open water while some water stayed frozen";
    case Why::NoStand: return "no checked stand beside water";
    case Why::NoWalk:  return "the walk did not arrive";
    case Why::NoFar:   return "no walk took the players 60 m apart";
    case Why::NoThing: return "the thing did not appear on this peer";
    case Why::NoView:  return "no stand past 52 m sees the impostor";
    case Why::NoAim:   return "the camera never reached the aim";
    case Why::NoSend:  return "the send was refused";
    case Why::NoWatch: return "a watch was refused";
    case Why::AtRest:  return "the thing came to rest and touched nothing";
    case Why::NoRender: return "the stand never rendered the impostor";
    default:           return "an unknown reason";
    }
}

namespace {
uint32_t Token(Word w, uint32_t value) {
    return static_cast<uint32_t>(w) | (LocalSlot() << 8) | (value << 10);
}
}  // namespace

void Send(Word w, uint32_t value) {
    if (g_session && !DM::Send(*g_session, DM::Tag::kSelfEnd, Token(w, value)))
        UE_LOGW("[SELF-END] word %u refused by the send", static_cast<unsigned>(w));
}

void SendTo(int slot, Word w, uint32_t value) {
    if (g_session && !DM::SendToSlot(*g_session, slot, DM::Tag::kSelfEnd, Token(w, value)))
        UE_LOGW("[SELF-END] word %u to slot %d refused by the send", static_cast<unsigned>(w), slot);
}

bool NextWord(Word& w, int& slot, uint32_t& value) {
    if (DM::Count(DM::Tag::kSelfEnd) - g_markBase <= g_read) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kSelfEnd, g_markBase + g_read);
    ++g_read;
    w = static_cast<Word>(token & 0xFFu);
    slot = static_cast<int>((token >> 8) & 0x3u);
    value = token >> 10;
    return true;
}

void Finish(RV::Outcome outcome, const std::string& why) {
    if (g_ended) return;
    g_ended = true;
    RV::Say(kTag, outcome, "%s", why.c_str());
    if (g_session && g_session->role() == coop::net::Role::Host && g_session->connected()) Send(Word::kDone);
}

bool Ended() { return g_ended; }

// The award watch is proven on the call route the mod uses: a name the game has no row for does nothing in the game.
bool WatchesLive() {
    if (!EndingWatchesOn() || !g_awardWatched || !sg::IsInstalled() || !sg::IsEnabled() ||
        !sg::NameWatchLive(kRowAward, kTagAward))
        return false;
    const uint32_t before = g_seenAwards;
    if (!ue_wrap::profile::ProgressAchievement(kNoSuchAchievement, false)) return false;
    return g_seenAwards > before;
}

bool WatchRefused() { return g_watchAsked && (!g_awardWatched || !EndingWatchesOn()); }

// The guest's copy is asked for on the same lane as the host's destroy, so its answer is behind that destroy.
void HostLooks(LegRead& read, const Said& said, Looks& looks) {
    if (read.view.ended && looks.ended < kAskAfter && ++looks.ended == kAskAfter) Send(Word::kAskCopy);
    bool off = false;
    if (said.walkedOff && read.view.actor) {
        void* const puppet = PuppetOf(1);  // the guest's
        Vec at{}, mine{};
        off = puppet && E::TryGetActorLocation(puppet, at) && E::TryGetActorLocation(read.view.actor, mine) &&
              std::hypot(at.X - mine.X, at.Y - mine.Y) > kOffMineCm;
    }
    looks.off = off ? looks.off + 1 : 0;
    read.offMine = looks.off >= 2;
}

void* Me() {
    void* const p = coop::players::Registry::Get().Local();
    return (p && R::IsLive(p) && E::GetController(p)) ? p : nullptr;
}

void GuardHold() {
    coop::dev::drill_hold::Hold(coop::players::Registry::Get().Local(), L"startInvinc", g_invinc, 0, "[SELF-END]");
}

void GuardPut() {
    coop::dev::drill_hold::Put(coop::players::Registry::Get().Local(), L"startInvinc", g_invinc, "[SELF-END]");
}

void HealthSave() {
    if (!V::Read(V::Field::Health, &g_health)) g_health = -1.f;
}

void HealthRestore() {
    float now = 0.f;
    if (g_health < 0.f || !V::Read(V::Field::Health, &now) || now >= g_health) return;
    const bool wrote = V::Write(V::Field::Health, g_health);
    UE_LOGI("[SELF-END] %s health was %.0f after the leg, %s %.0f", Peer(), now,
            wrote ? "written back to" : "could not be written back to", g_health);
}

}  // namespace detail

void Install(coop::net::Session* session) {
    if (detail::ModeNow() == detail::Mode::Off) return;
    g_session = session;
    DM::Enable();
    if (g_watchAsked || !sg::IsInstalled()) return;
    g_watchAsked = true;
    g_awardWatched = sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
    detail::InstallWatches();
    UE_LOGI("[SELF-END] watches: progressAchievement %s", g_awardWatched ? "on" : "REFUSED");
}

void Tick() {
    const detail::Mode mode = detail::ModeNow();
    if (mode == detail::Mode::Off) return;
    auto* s = g_session;
    if (!s || !s->running()) return;
    const bool host = s->role() == coop::net::Role::Host;
    if (!g_saidArm) {
        g_saidArm = true;
        UE_LOGI("[SELF-END] %s armed", host ? "host" : "client");
    }
    if (mode == detail::Mode::Alone) {  // a host with no guest: nothing to connect to
        if (host && !g_ended) detail::AloneTick();
        return;
    }
    if (!s->connected()) return;
    if (!host) detail::GuestTick();
    else if (g_ended) return;
    else if (mode == detail::Mode::JoinArmed) detail::ArmedHostTick();
    else detail::HostTick();
}

void OnDisconnect() {
    if (detail::ModeNow() == detail::Mode::Off) return;
    detail::CancelAct();
    detail::GuardPut();
    detail::CalendarRestore();
    detail::CloseView();
    detail::ResetWatch();
    detail::ResetHost();
    detail::ResetGuest();
    detail::ResetAlone();
    detail::ResetArmed();
    g_saidArm = g_ended = false;
    g_markBase = DM::Count(DM::Tag::kSelfEnd);
    g_read = 0;
    g_session = nullptr;
}

}  // namespace coop::dev::self_end_drill
