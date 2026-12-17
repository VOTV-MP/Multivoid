// coop/dev/prop_health_drill.cpp -- see coop/dev/prop_health_drill.h.
//
// One host and one client. The host spawns a prop, names it to the client by its element id (a marker word on the lane's own ordered
// stream, DevDrillMarker) and damages it by the game's own impactDamage on its physicsImpact component; the client, in the client
// arm, claims the prop as its syncer and damages its own copy. The words that carry a health ride behind the lane's own messages,
// so a peer that heard the word has heard the row before it. Every verdict is decided by an event; a bound only says INVALID.

#include "coop/dev/prop_health_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_health.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_syncer.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::prop_health_drill {
namespace {

namespace RV  = coop::rig_verdict;
namespace DM  = coop::dev::drill_marker;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace F   = ue_wrap::prop;
namespace SR  = ue_wrap::save_record;
namespace EL  = coop::element;
namespace PH  = coop::prop_act_health;
namespace PAS = coop::prop_act_state;
namespace PS  = coop::prop_syncer;

enum class Arm : uint8_t { Off, Host, Client, Join };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::prop_health_drill);
        return v == "health_host" ? Arm::Host : v == "health_client" ? Arm::Client : v == "health_join" ? Arm::Join : Arm::Off;
    }();
    return arm;
}

const char* TagOf(Arm a) {
    switch (a) {
    case Arm::Host:   return "prophealth-host";
    case Arm::Client: return "prophealth-client";
    case Arm::Join:   return "prophealth-join";
    default:          return "prophealth";
    }
}

// A prop whose list_breakableProps row ("beer_c", its CDO name) gives it health 25 and resistance 1: the component's impactDamage
// takes health only for damage over resistance above 1, so a class with no row (prop_box, "drivebox_s": health 0) cannot take a
// non-lethal hit and a class of health 2 or less cannot either.
constexpr const wchar_t* kPropPath = L"/Game/objects/prop_beerBottle.prop_beerBottle_C";
constexpr float kAheadCm = 150.f;
constexpr float kTraceUpCm = 50.f, kTraceDownCm = 400.f;   // the floor trace spans this far above and below the anchor
constexpr float kRestLiftCm = 2.f;                         // the prop is set this far above the floor it was found on
constexpr float kMinHealth = 2.f;                          // below this, half the health cannot clear the component's gate
constexpr float kToleranceHp = 0.06f;   // a health rides a word as hundredths
constexpr uint64_t kBoundMs = 90000;    // every wait that ends on no event says INVALID after this
constexpr uint8_t kClientSlot = 1;

// The words of the DevDrillMarker lane (tag kPropHealth). A control word is below kEidTag; an eid word is kEidTag | eid; a health word
// is kHealthTag | the health in hundredths (24 bits).
constexpr uint32_t kCopyUp = 1;   // client to host (host arm): its copy is bound
constexpr uint32_t kEnded = 3;    // either peer: it said its verdict, the other stops
constexpr uint32_t kJudge = 4;    // host to client: the host's row is behind this word, judge the copy
constexpr uint32_t kEidTag = 0x10000000u, kHealthTag = 0x30000000u, kTagMask = 0xF0000000u;

coop::net::Session* g_s = nullptr;
bool g_started = false, g_ended = false;
bool g_said = false;   // a verdict of this pair was said (here, or heard from the other peer): a later disconnect does not reopen it
uint32_t g_markBase = 0, g_read = 0;

uint64_t Now() { return ::GetTickCount64(); }
bool IsHost() { return g_s && g_s->role() == coop::net::Role::Host; }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[PROPHEALTH-DRILL] [%c] %s", IsHost() ? 'H' : 'C', buf);
}

void SendWord(uint32_t word) { if (g_s) DM::Send(*g_s, DM::Tag::kPropHealth, word); }

void Finish(RV::Outcome outcome, const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_ended) return;
    RV::Say(TagOf(CurrentArm()), outcome, "%s", buf);
    SendWord(kEnded);
    g_ended = g_said = true;
}

// A wait that ends on no event: INVALID, never a verdict on the lane.
bool Late(uint64_t since, const char* why) {
    if (Now() - since <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

bool NextWord(uint32_t& word) {
    const uint32_t n = DM::Count(DM::Tag::kPropHealth) - g_markBase;
    if (g_read >= n) return false;
    word = DM::TokenAt(DM::Tag::kPropHealth, g_markBase + g_read++);
    if (word == kEnded) {
        Fact("the other peer said its verdict -- this one stops");
        if (IsHost() && g_s) DM::Send(*g_s, DM::Tag::kPropHealth, kEnded);   // a client's verdict reaches the host alone
        g_ended = g_said = true;
    }
    return true;
}

uint32_t HealthWord(float health) { return kHealthTag | (static_cast<uint32_t>(std::lround(health * 100.f)) & 0xFFFFFFu); }
float HealthOfWord(uint32_t word) { return static_cast<float>(word & 0xFFFFFFu) / 100.f; }

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* Copy(uint32_t eid) { return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr; }

// The prop is set RESTING: the floor ahead of the anchor is traced and the prop stands on the hit, so it settles with no fall (a fall's
// impact would take health the drill's arithmetic does not count, or break the prop outright). Null, with `why`, when it cannot be had.
void* SpawnAt(void* anchor, float ahead, const char*& why) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kPropPath);
    ue_wrap::FVector at{};
    if (!cls || !anchor || !E::TryGetActorLocation(anchor, at)) {
        why = "the prop's class or the anchor's place did not read";
        return nullptr;
    }
    const ue_wrap::FVector fwd = E::GetActorForwardVector(anchor);
    const float x = at.X + fwd.X * ahead, y = at.Y + fwd.Y * ahead;
    ue_wrap::trace::Hit floor;
    if (!ue_wrap::trace::LineHitStatDyn(anchor, {x, y, at.Z + kTraceUpCm}, {x, y, at.Z - kTraceDownCm}, &floor)) {
        why = "the floor trace did not resolve";
        return nullptr;
    }
    if (!floor.blocked) {
        why = "no floor stands ahead of the anchor";
        return nullptr;
    }
    return E::SpawnActor(cls, {x, y, floor.point.Z + kRestLiftCm});
}

// ---- the game's own damage on a prop's component ----

void* ImpactComp(void* prop) {
    static R::InstanceOffset kImpact{L"physicsImpact"};
    const int32_t off = prop ? kImpact.Of(prop) : -1;
    void* comp = nullptr;
    if (off >= 0) std::memcpy(&comp, static_cast<const uint8_t*>(prop) + off, sizeof(comp));
    return comp && R::IsLive(comp) ? comp : nullptr;
}

bool ReadResistance(void* comp, float& out) {
    void* const cls = R::ClassOf(comp);
    const int32_t data = R::FindPropertyOffset(cls, L"damageData");
    void* const st = R::PropertyInnerStruct(cls, L"damageData");
    const int32_t res = st ? R::FindPropertyOffsetByPrefix(st, L"damageResistance_") : -1;
    if (data < 0 || res < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(comp) + data + res, sizeof(out));
    return true;
}

// A non-lethal impact on `prop`: half its health AS IT READS NOW, as the component's own arithmetic takes it (damage over the
// resistance, gated above 1 and below the health). The health it leaves is `after`. False, with `why`, when the prop's figures do not
// allow one: INVALID only when the health now is below kMinHealth.
bool ImpactHalf(void* prop, float& before, float& after, const char*& why) {
    void* const comp = ImpactComp(prop);
    float res = 0.f;
    if (!comp || !F::ReadImpactHealth(prop, before) || !ReadResistance(comp, res) || !(res > 0.f)) {
        why = "the prop's physicsImpact component, health or resistance did not read";
        return false;
    }
    float taken = before * 0.5f;
    if (taken <= 1.f) taken = 1.01f;   // at exactly kMinHealth the gate (over 1) needs a hair more than half
    float full = 0.f;
    F::ReadImpactMaxHealth(prop, full);
    Fact("the prop %ls: max health %.2f, health %.2f, resistance %.2f, impact damage %.2f (takes %.2f)", kPropPath, full, before, res,
         taken * res, taken);
    if (before < kMinHealth) {
        why = "the prop's health is too low for a non-lethal impact";
        return false;
    }
    void* const fn = R::FindDispatchFunction(R::ClassOf(comp), L"impactDamage", nullptr);
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<float>(L"damage", taken * res) || !ue_wrap::Call(comp, f)) {
        why = "impactDamage did not run on the prop's component";
        return false;
    }
    if (!F::ReadImpactHealth(prop, after)) {
        why = "the prop's health did not read after the impact";
        return false;
    }
    return true;
}

// ======================================================================================================================
// the host
// ======================================================================================================================

enum class HSt : uint8_t { WaitPeers, Spawn, WaitEid, Run };
HSt g_hst = HSt::WaitPeers;
uint64_t g_hAt = 0;
int g_phase = 0;
bool g_slotReady = false;
bool g_lifePending = false;   // the client's world turned ready again after the prop was named: the host owes it the three words
ue_wrap::CachedObjRef g_prop;
float g_hostHealth = 0.f;
uint32_t g_drainedBase = 0, g_takenBase = 0;

void HGo(HSt s) {
    g_hst = s;
    g_hAt = Now();
}

void* HostAnchor() {
    if (CurrentArm() == Arm::Client) {   // the prop stands beside the client's body: it is within its syncer reach, no walk
        coop::RemotePlayer& rp = coop::puppet_drive::Puppet(kClientSlot);
        return rp.valid() ? rp.GetActor() : nullptr;
    }
    return coop::players::Registry::Get().Local();
}

void HostSpawn() {
    void* const anchor = HostAnchor();
    if (!anchor) return void(Late(g_hAt, "the anchor body never appeared"));
    const char* why = "";
    void* const prop = SpawnAt(anchor, kAheadCm, why);
    if (!prop) return Finish(RV::Outcome::Invalid, "the prop could not be spawned: %s", why);
    g_prop.Set(prop);
    HGo(HSt::WaitEid);
}

// The host's own damage: the health it leaves is told to the client in a word, behind nothing, and the drain's pass is counted.
bool HostDamage(void* prop) {
    float before = 0.f;
    const char* why = "";
    g_drainedBase = PH::Read().drained;
    if (!ImpactHalf(prop, before, g_hostHealth, why)) {
        Finish(RV::Outcome::Invalid, "%s", why);
        return false;
    }
    Fact("the host's impactDamage took the prop's health from %.2f to %.2f", before, g_hostHealth);
    return true;
}

void HostNamed() {
    void* const prop = g_prop.Get();
    if (!prop) return Finish(RV::Outcome::Invalid, "the host's prop is gone before it was named");
    if (EidOf(prop) == 0) return void(Late(g_hAt, "the spawned prop never took an element id"));
    // A prop's component sets its health in its own init, which can run after the spawn's tick: the damage waits for the full figure
    // (measured: a spawn read 0.00 of 25.00 one tick after it).
    float full = 0.f, now = 0.f;
    if (!F::ReadImpactMaxHealth(prop, full) || !F::ReadImpactHealth(prop, now) || !(full > 0.f) || now < full) {
        if (Now() - g_hAt > kBoundMs) Finish(RV::Outcome::Invalid, "the spawned prop's health stayed %.2f of %.2f", now, full);
        return;
    }
    g_takenBase = PH::Read().reportsTaken;
    if (CurrentArm() == Arm::Join) {
        if (!HostDamage(prop)) return;   // the joiner's second life is named the damaged prop
    } else {
        SendWord(kEidTag | EidOf(prop));
    }
    Fact("the eid %u is named; arm %d", EidOf(prop), static_cast<int>(CurrentArm()));
    g_phase = 0;
    HGo(HSt::Run);
}

void HostOnWord(uint32_t w) {
    void* const prop = g_prop.Get();
    if (!prop) return;
    if (CurrentArm() == Arm::Host && w == kCopyUp && g_phase == 0) {
        if (!HostDamage(prop)) return;
        SendWord(HealthWord(g_hostHealth));   // ahead of the row the drain sends: the client's write finds it
        g_phase = 1;
        g_hAt = Now();
    } else if (CurrentArm() == Arm::Client && (w & kTagMask) == kHealthTag && g_phase == 0) {
        // The client's word is behind its report: the host's copy reads what the client's does, or the report was not taken.
        const float asked = HealthOfWord(w);
        float mine = 0.f;
        const PH::Counts c = PH::Read();
        if (!F::ReadImpactHealth(prop, mine)) return Finish(RV::Outcome::Invalid, "the host's copy of the prop does not read");
        Fact("the client's word: its prop reads %.2f; the host's copy reads %.2f (reports taken %u, refused: author %u, raise %u)", asked, mine,
             c.reportsTaken - g_takenBase, c.refusedAuthor, c.refusedRaise);
        if (c.reportsTaken <= g_takenBase)
            return Finish(RV::Outcome::Fail, "the client's health report never reached the host's copy (taken %u, refused: author %u, raise %u)",
                          c.reportsTaken - g_takenBase, c.refusedAuthor, c.refusedRaise);
        if (std::fabs(mine - asked) > kToleranceHp)
            return Finish(RV::Outcome::Fail, "the host's copy reads %.2f after the client's report of %.2f", mine, asked);
        Finish(RV::Outcome::Pass, "the host judged the client's report of its authored prop and its copy reads the client's %.2f", asked);
    }
}

void HostRunPolls() {
    // The prop going (it broke, or was taken) ends every arm at that event: nothing after it can be judged.
    if (!g_prop.Get()) return Finish(RV::Outcome::Invalid, "the host's prop is gone before the run ended");
    switch (CurrentArm()) {
    case Arm::Host:
        if (g_phase == 0) Late(g_hAt, "the client never said its copy of the prop is bound");
        else if (g_phase == 1) {
            if (PH::Read().drained > g_drainedBase) {   // the drain read the prop: its row, when it sends one, is ahead of this word
                SendWord(kJudge);
                g_phase = 2;
                g_hAt = Now();
                Fact("the host's drain read the prop: the client judges its copy");
            } else {
                Late(g_hAt, "the host's drain never read the damaged prop (no watch marked it)");
            }
        } else {
            Late(g_hAt, "the client never judged its copy");
        }
        break;
    case Arm::Client:
        Late(g_hAt, "the client never sent its health word");
        break;
    case Arm::Join:
        if (g_phase == 0 && PH::Read().drained > g_drainedBase) {
            g_phase = 1;
            Fact("the host's drain read the damaged prop: it waits for the joiner's life");
        } else if (g_phase == 0) {
            Late(g_hAt, "the host's drain never read the damaged prop (no watch marked it)");
        } else if (g_phase == 2) {
            Late(g_hAt, "the client never judged its copy after the host named the prop");
        }
        break;
    default:
        break;
    }
}

// The join arm: each time the client's world is made ready again after the prop was damaged, the host names its prop, its health and
// says judge. A ready edge before the damage is the first life (the prop is made after it); one that comes while the host's drain has
// not read the damaged prop yet is owed and told the moment the drain has.
void JoinLife() {
    const bool ready = g_s->IsSlotWorldReady(kClientSlot);
    if (ready && !g_slotReady && g_hst == HSt::Run) g_lifePending = true;
    g_slotReady = ready;
    if (!g_lifePending || g_hst != HSt::Run || g_phase < 1) return;
    void* const prop = g_prop.Get();
    if (!prop) return Finish(RV::Outcome::Invalid, "the host's prop is gone before the client's next life could be told of it");
    DM::SendToSlot(*g_s, kClientSlot, DM::Tag::kPropHealth, kEidTag | EidOf(prop));
    DM::SendToSlot(*g_s, kClientSlot, DM::Tag::kPropHealth, HealthWord(g_hostHealth));
    DM::SendToSlot(*g_s, kClientSlot, DM::Tag::kPropHealth, kJudge);
    g_lifePending = false;
    g_phase = 2;
    g_hAt = Now();
    Fact("a new life of the client: its snapshot is behind it, the host's prop and health %.2f are named", g_hostHealth);
}

void HostTick() {
    if (CurrentArm() == Arm::Join) JoinLife();
    uint32_t w = 0;
    while (NextWord(w)) HostOnWord(w);
    if (g_ended) return;
    switch (g_hst) {
    case HSt::WaitPeers:
        if (!g_s->IsSlotWorldReady(kClientSlot)) return;
        HGo(HSt::Spawn);
        return;
    case HSt::Spawn:
        return HostSpawn();
    case HSt::WaitEid:
        return HostNamed();
    case HSt::Run:
        return HostRunPolls();
    }
}

// ======================================================================================================================
// the client
// ======================================================================================================================

uint32_t g_eid = 0;
uint64_t g_cAt = 0;
bool g_clockSet = false, g_up = false, g_judge = false, g_ready1 = false, g_damaged = false, g_wordSent = false;
bool g_applied = false, g_haveExpected = false;
float g_appliedHp = 0.f, g_expected = 0.f;
uint32_t g_drainedBaseC = 0;

// The state engine's write of the host's health onto a copy. A write that comes before the eid word (a joiner's snapshot is sent at its
// ready edge, the word with it) is kept and applied when the word names the prop.
struct Early {
    uint32_t eid;
    float health;
    bool join;
};
std::vector<Early> g_early;

void JudgeHostArm(bool atJudgeWord) {
    void* const copy = Copy(g_eid);
    float mine = 0.f;
    if (!copy || !F::ReadImpactHealth(copy, mine)) return void(atJudgeWord ? Finish(RV::Outcome::Invalid, "the client's copy of the prop does not read") : void());
    if (!atJudgeWord && !(g_applied && g_haveExpected)) return;
    if (std::fabs(mine - g_expected) > kToleranceHp)
        return Finish(RV::Outcome::Fail, "the client's copy of the prop reads %.2f and the host's health is %.2f (%s)", mine, g_expected,
                      g_applied ? "the row was written and the copy reads another" : "no row reached the copy");
    Finish(RV::Outcome::Pass, "the host's health %.2f reached the client's copy at the state engine's write", g_expected);
}

void ApplyWrite(float health, bool join) {
    Fact("the host's health written onto the copy: %.2f (%s)", health, join ? "a snapshot" : "live");
    g_applied = true;
    g_appliedHp = health;
    if (CurrentArm() == Arm::Host) JudgeHostArm(false);
}

void OnWrite(void* prop, uint8_t kind, const uint8_t* bytes, uint8_t len, bool join) {
    if (kind != PH::kHealthKind || len != sizeof(float)) return;
    const uint32_t eid = EidOf(prop);
    if (!eid) return;
    float h = 0.f;
    std::memcpy(&h, bytes, sizeof(h));
    if (!g_eid) {
        if (g_early.size() < 16) g_early.push_back({eid, h, join});
        return;
    }
    if (eid == g_eid) ApplyWrite(h, join);
}

void ClientHost() {
    if (!Copy(g_eid)) return void(Late(g_cAt, "the host's prop never had a copy here"));
    if (!g_up) {
        g_up = true;
        g_cAt = Now();
        SendWord(kCopyUp);
        return;
    }
    if (!g_judge) Late(g_cAt, "the host's judge word never came");
}

// The client's own damage on a prop it claimed as its syncer: its copy is then the truth and the gate lets the call run.
void ClientAuthor() {
    void* const copy = Copy(g_eid);
    if (!copy) return void(Late(g_cAt, "the host's prop never had a copy here"));
    PS::Claim(copy, coop::net::PropSyncReason::DevDrill);   // idempotent each tick the episode lasts
    if (!g_damaged) {
        if (PS::dev::EntryOf(g_eid).state != PS::dev::EntryState::Syncing) return void(Late(g_cAt, "the host never granted the client's claim"));
        float before = 0.f, after = 0.f;
        const char* why = "";
        g_drainedBaseC = PH::Read().drained;
        if (!ImpactHalf(copy, before, after, why)) return Finish(RV::Outcome::Invalid, "%s", why);
        Fact("the client's impactDamage on its own claimed copy took its health from %.2f to %.2f", before, after);
        g_damaged = true;
        g_expected = after;
        g_cAt = Now();
        return;
    }
    if (g_wordSent) return void(Late(g_cAt, "the host never judged the client's report"));
    if (PH::Read().drained <= g_drainedBaseC) return void(Late(g_cAt, "the client's drain never read its damaged copy (no watch marked it)"));
    float now = 0.f;
    if (!F::ReadImpactHealth(copy, now)) return Finish(RV::Outcome::Invalid, "the client's own copy does not read");
    SendWord(HealthWord(now));   // behind the report the drain sent
    g_wordSent = true;
    g_cAt = Now();
}

// The joiner: the copy took the host's health in the snapshot, and keeps it through the game's own loadData.
void ClientJoin() {
    void* const copy = Copy(g_eid);
    if (!g_judge || !g_haveExpected) return void(Late(g_cAt, "the host's health and judge words never reached the joiner"));
    if (!copy) return void(Late(g_cAt, "the joiner never had a copy of the host's prop"));
    float pre = 0.f;
    if (!F::ReadImpactHealth(copy, pre)) return Finish(RV::Outcome::Invalid, "the joiner's copy of the prop does not read");
    if (!g_applied && PAS::HeldOf(PH::kHealthKind) > 0) return void(Late(g_cAt, "the joiner's health row stayed held for its copy"));
    if (std::fabs(pre - g_expected) > kToleranceHp)
        return Finish(RV::Outcome::Fail, "the joiner's copy reads %.2f after the snapshot and the host's health is %.2f (%s)", pre, g_expected,
                      g_applied ? "the row was written and the copy reads another" : "the snapshot carried no row for it");
    // The beer bottle declares no getData of its own, so the prop codec's CaptureRecord refuses it by design (a base-only record
    // has no leaf state to carry). The game's own loadData still takes the copy's own record, as its addObject files one, and
    // ends in the component's init: the reset the rewrite answers.
    const PH::Counts before = PH::Read();
    Fact("the joiner's copy reads %.2f before the game's loadData (host's %.2f; the state engine wrote it: %s; applied %u, held %u)", pre,
         g_expected, g_applied ? "yes" : "no", before.applied, PAS::HeldOf(PH::kHealthKind));
    SR::SaveRecord rec;
    void* const loadFn = R::FindDispatchFunction(R::ClassOf(copy), L"loadData", nullptr);
    if (!loadFn) return Finish(RV::Outcome::Invalid, "loadData does not resolve on the joiner's copy of the prop");
    if (!SR::CaptureOwnRecord(copy, rec)) return Finish(RV::Outcome::Invalid, "the joiner's copy of the prop gave no record of its own");
    if (!SR::ApplyRecordVia(copy, loadFn, rec, SR::ClassLoad::Immediate))
        return Finish(RV::Outcome::Invalid, "the call of the game's own loadData did not run on the joiner's copy");
    float post = 0.f;
    if (!F::ReadImpactHealth(copy, post)) return Finish(RV::Outcome::Invalid, "the joiner's copy does not read after loadData");
    const PH::Counts c = PH::Read();
    Fact("the joiner's copy reads %.2f after the game's loadData (rewrites %u, left reset %u)", post, c.rewrites, c.rewritesSkipped);
    if (std::fabs(post - g_expected) > kToleranceHp)
        return Finish(RV::Outcome::Fail, "the game's own loadData reset the joiner's copy to %.2f and nothing wrote the host's %.2f back "
                      "(rewrites %u, left reset %u)", post, g_expected, c.rewrites, c.rewritesSkipped);
    Finish(RV::Outcome::Pass, "the joiner's copy took the host's health %.2f in the snapshot and kept it through the game's own loadData", g_expected);
}

void ClientOnWord(uint32_t w) {
    if ((w & kTagMask) == kEidTag) {
        g_eid = w & 0x0FFFFFFFu;
        g_cAt = Now();
        for (const Early& e : g_early)
            if (e.eid == g_eid) ApplyWrite(e.health, e.join);
        g_early.clear();
    } else if ((w & kTagMask) == kHealthTag) {
        g_expected = HealthOfWord(w);
        g_haveExpected = true;
        if (CurrentArm() == Arm::Host && g_applied) JudgeHostArm(false);
    } else if (w == kJudge) {
        g_judge = true;
        if (CurrentArm() == Arm::Host) JudgeHostArm(true);
    }
}

void ClientTick() {
    if (!g_clockSet) {
        g_clockSet = true;
        g_cAt = Now();
        PAS::dev::SetOnWrite(&OnWrite);
    }
    uint32_t w = 0;
    while (NextWord(w)) ClientOnWord(w);
    if (g_ended) return;
    if (CurrentArm() == Arm::Join && !g_ready1 && coop::net_pump::HasAnnouncedWorldReady()) {
        g_ready1 = true;
        g_cAt = Now();
        Fact("the client's life is ready: the host names its prop at the next one");   // the rig's --rejoin-marker
    }
    // The joiner's first life has no word and the rig ends it at the marker; in the next life the host names its prop at the ready
    // edge, and a life it never named it in says INVALID.
    if (!g_eid) {
        if (CurrentArm() != Arm::Join) Late(g_cAt, "the host never named its prop");
        else if (g_ready1) Late(g_cAt, "the host never named its prop to the joiner's life");
        return;
    }
    switch (CurrentArm()) {
    case Arm::Host:   return ClientHost();
    case Arm::Client: return ClientAuthor();
    case Arm::Join:   return ClientJoin();
    default:          return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off) return;
    g_s = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kPropHealth);
        g_read = 0;
    }
    if (g_ended) return;
    if (IsHost()) HostTick();
    else ClientTick();
}

void OnDisconnect() {
    if (CurrentArm() == Arm::Off) return;
    if (!g_said) g_ended = false;
    g_markBase = DM::Count(DM::Tag::kPropHealth);
    g_read = 0;
    g_eid = 0;
    g_clockSet = g_up = g_judge = g_ready1 = g_damaged = g_wordSent = g_applied = g_haveExpected = false;
    g_early.clear();
    if (g_hst != HSt::Run) {   // a host that damaged its prop for a joiner keeps it, and the phase that says so
        g_hst = HSt::WaitPeers;
        g_phase = 0;
        g_lifePending = false;
    } else if (CurrentArm() == Arm::Join && g_phase == 2) {
        g_phase = 1;   // the life that was told is gone: the next one is told again
    }
    g_slotReady = false;
}

}  // namespace coop::dev::prop_health_drill
