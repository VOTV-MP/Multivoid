// coop/dev/prop_tape_drill.cpp -- see coop/dev/prop_tape_drill.h.
//
// One host and one client. The host spawns a beer bottle beside the client's body, names it to the client by its element id (a word on
// the lane's own ordered stream, DevDrillMarker) and, in the arms that repair, damages it by the game's own impactDamage and waits
// for its health drain to send the row before it says judge. The client takes an office tape into its hand, sets the tape's `prop`
// to its copy of the bottle as the tape's own tick does for the prop the player looks at, and calls the tape's playerHandUse_LMB.
// The host's words that carry a health ride behind its own rows and its answer, so a client that heard the word has heard them.
// Every verdict is decided by an event; a bound only says INVALID.

#include "coop/dev/prop_tape_drill.h"

#include "prop_health_drill_kit.h"  // co-located private header: the prop the drills spawn, the game's impact on it

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_health.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_act_tape.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_syncer.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::prop_tape_drill {
namespace {

namespace RV  = coop::rig_verdict;
namespace DM  = coop::dev::drill_marker;
namespace KT  = coop::dev::prop_health_drill_kit;
namespace R   = ue_wrap::reflection;
namespace F   = ue_wrap::prop;
namespace PH  = coop::prop_act_health;
namespace PAS = coop::prop_act_state;
namespace PT  = coop::prop_act_tape;
namespace PS  = coop::prop_syncer;

enum class Arm : uint8_t { Off, Fix, FixAuth, Refuse, Last };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::prop_tape_drill);
        return v == "tape_fix" ? Arm::Fix : v == "tape_fix_authored" ? Arm::FixAuth : v == "tape_refuse_full" ? Arm::Refuse
             : v == "tape_last_use" ? Arm::Last : Arm::Off;
    }();
    return arm;
}

const char* TagOf(Arm a) {
    switch (a) {
    case Arm::Fix:    return "proptape-fix";
    case Arm::FixAuth: return "proptape-fixauth";
    case Arm::Refuse: return "proptape-refuse";
    case Arm::Last:   return "proptape-last";
    default:          return "proptape";
    }
}

constexpr const wchar_t* kTapeRow = L"office_tape";
constexpr const wchar_t* kTapeCls = L"prop_officetape_C";
constexpr uint64_t kBoundMs = 90000;   // every wait that ends on no event says INVALID after this
constexpr uint8_t kClientSlot = 1;
constexpr uint32_t kHostSeed = 1;      // the last-use arm: the host's count for the hold

// The words of the DevDrillMarker lane (tag kPropTape). A control word is below kEidTag; an eid word is kEidTag | eid; a health word is
// kHealthTag | the health in hundredths (24 bits).
constexpr uint32_t kEnded = 3;      // either peer: it said its verdict, the other stops
constexpr uint32_t kJudge = 4;      // host to client: the host's rows are behind this word, the client's copy may be pressed on
constexpr uint32_t kHandGone = 5;   // host to client (the last-use arm): the host's mirror of the client's hand is empty
constexpr uint32_t kEidTag = 0x10000000u, kHealthTag = 0x30000000u, kTagMask = 0xF0000000u;

coop::net::Session* g_s = nullptr;
bool g_started = false, g_ended = false;
bool g_said = false;
uint32_t g_markBase = 0, g_read = 0;

uint64_t Now() { return ::GetTickCount64(); }
bool IsHost() { return g_s && g_s->role() == coop::net::Role::Host; }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[PROPTAPE-DRILL] [%c] %s", IsHost() ? 'H' : 'C', buf);
}

void SendWord(uint32_t word) { if (g_s) DM::Send(*g_s, DM::Tag::kPropTape, word); }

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

bool Late(uint64_t since, const char* why) {
    if (Now() - since <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

bool NextWord(uint32_t& word) {
    const uint32_t n = DM::Count(DM::Tag::kPropTape) - g_markBase;
    if (g_read >= n) return false;
    word = DM::TokenAt(DM::Tag::kPropTape, g_markBase + g_read++);
    if (word == kEnded) {
        Fact("the other peer said its verdict -- this one stops");
        if (IsHost() && g_s) DM::Send(*g_s, DM::Tag::kPropTape, kEnded);   // a client's verdict reaches the host alone
        g_ended = g_said = true;
    }
    return true;
}

uint32_t HealthWord(float health) { return kHealthTag | (static_cast<uint32_t>(std::lround(health * 100.f)) & 0xFFFFFFu); }
float HealthOfWord(uint32_t word) { return static_cast<float>(word & 0xFFFFFFu) / 100.f; }

// ======================================================================================================================
// the host
// ======================================================================================================================

enum class HSt : uint8_t { WaitPeers, Spawn, WaitNamed, Run };
HSt g_hst = HSt::WaitPeers;
uint64_t g_hAt = 0;
int g_phase = 0;
ue_wrap::CachedObjRef g_prop;
float g_damaged = 0.f;
uint32_t g_drainedBase = 0, g_repairedBase = 0, g_fineBase = 0, g_takenBase = 0, g_toldAuthBase = 0;

void HGo(HSt s) {
    g_hst = s;
    g_hAt = Now();
}

void HostSpawn() {
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(kClientSlot);
    void* const anchor = rp.valid() ? rp.GetActor() : nullptr;   // the prop stands beside the client's body: it is within its reach, no walk
    if (!anchor) return void(Late(g_hAt, "the client's body never appeared"));
    const char* why = "";
    void* const prop = KT::SpawnAt(anchor, KT::kAheadCm, why);
    if (!prop) return Finish(RV::Outcome::Invalid, "the prop could not be spawned: %s", why);
    g_prop.Set(prop);
    HGo(HSt::WaitNamed);
}

// The bottle is named when it has an element id and its full health (its component sets the health in its own init, which can run after
// the spawn's tick). The repairing arms damage it first; the client is told only after the host's drain has read the damaged prop, so
// its row is ahead of the words.
void HostNamed() {
    void* const prop = g_prop.Get();
    if (!prop) return Finish(RV::Outcome::Invalid, "the host's prop is gone before it was named");
    if (KT::EidOf(prop) == 0) return void(Late(g_hAt, "the spawned prop never took an element id"));
    float full = 0.f, now = 0.f;
    if (!F::ReadImpactMaxHealth(prop, full) || !F::ReadImpactHealth(prop, now) || !(full > 0.f) || now < full) {
        if (Now() - g_hAt > kBoundMs) Finish(RV::Outcome::Invalid, "the spawned prop's health stayed %.2f of %.2f", now, full);
        return;
    }
    if (CurrentArm() == Arm::FixAuth) {   // the client claims the bottle and damages its own copy: the host takes that report
        g_takenBase = PH::Read().reportsTaken;
        g_damaged = full;
        SendWord(kEidTag | KT::EidOf(prop));
    } else if (CurrentArm() != Arm::Refuse) {
        float before = 0.f;
        const char* why = "";
        g_drainedBase = PH::Read().drained;
        if (!KT::ImpactHalf(prop, before, g_damaged, why, &Fact)) return Finish(RV::Outcome::Invalid, "%s", why);
        Fact("the host's impactDamage took the prop's health from %.2f to %.2f", before, g_damaged);
    } else {
        g_damaged = full;
    }
    g_phase = 0;
    HGo(HSt::Run);
}

void HostRun() {
    void* const prop = g_prop.Get();
    if (!prop) return Finish(RV::Outcome::Invalid, "the host's prop is gone before the run ended");
    const PT::Counts c = PT::Read();
    switch (g_phase) {
    case 0:   // the damage is read by the drain (its row is sent), or nothing was damaged: the client is told
        if (CurrentArm() == Arm::FixAuth) {   // the damage is the client's own report, taken by the host's judge; the prop is named already
            if (PH::Read().reportsTaken <= g_takenBase) return void(Late(g_hAt, "the client's report of its own damage never reached the host's judge"));
            SendWord(kJudge);
            Fact("the client's report of the prop %u was taken: the client judges and presses", KT::EidOf(prop));
        } else {
            if (CurrentArm() != Arm::Refuse && PH::Read().drained <= g_drainedBase) return void(Late(g_hAt, "the host's drain never read the damaged prop (no watch marked it)"));
            SendWord(kEidTag | KT::EidOf(prop));
            SendWord(HealthWord(g_damaged));
            SendWord(kJudge);
            Fact("the prop %u is named with health %.2f: the client judges and presses", KT::EidOf(prop), g_damaged);
        }
        g_drainedBase = PH::Read().drained;   // the next read of this prop is the repair's
        g_toldAuthBase = PH::Read().toldAuthored;
        g_repairedBase = c.hostRepaired;
        g_fineBase = c.hostFine;
        g_phase = 1;
        g_hAt = Now();
        return;
    case 1: {   // the host's own apply of the client's ask
        const bool repair = CurrentArm() != Arm::Refuse;
        if (repair ? c.hostRepaired <= g_repairedBase : c.hostFine <= g_fineBase) return void(Late(g_hAt, "the client's ask never reached the host's apply"));
        // A repair's row goes out at the drain: the word that carries the host's figure waits for it, so the row is ahead of it.
        if (repair && PH::Read().drained <= g_drainedBase) return void(Late(g_hAt, "the host's drain never read the repaired prop"));
        if (CurrentArm() == Arm::FixAuth && PH::Read().toldAuthored <= g_toldAuthBase) {
            // The drain read the repaired prop and told its author nothing: the red (the drain sends nothing) or the defect (a client's
            // prop is skipped as not the host's). Without a client author at this point the claim had lapsed and the arm proves nothing.
            if (!coop::prop_drive_host::ClientSyncerOf(KT::EidOf(prop)))
                return Finish(RV::Outcome::Invalid, "the client's claim on the prop had lapsed before the host's repair was read");
            return Finish(RV::Outcome::Fail, "the host repaired a prop the client authors (slot %u) and its drain told the author nothing "
                          "(drained +%u, told %u, suppressed %u, not the author %u)", static_cast<unsigned>(kClientSlot),
                          PH::Read().drained - g_drainedBase, PH::Read().told, PH::Read().suppressed, PH::Read().notAuthor);
        }
        float h = 0.f;
        if (!F::ReadImpactHealth(prop, h)) return Finish(RV::Outcome::Invalid, "the host's copy of the prop does not read");
        Fact("the host's apply ran (%s): its copy of the prop reads %.2f", repair ? "repaired" : "fine", h);
        SendWord(HealthWord(h));
        g_phase = CurrentArm() == Arm::Last ? 2 : 3;
        g_hAt = Now();
        return;
    }
    case 2:   // the last use: the client's tape is destroyed and its hand announced empty, which the host's lane applies
        if (coop::hand_item::HoldsItem(kClientSlot) || coop::hand_item::MirrorActorForSlot(kClientSlot))
            return void(Late(g_hAt, "the host's mirror of the client's hand never emptied"));
        Fact("the host's mirror of the client's hand is empty");
        SendWord(kHandGone);
        g_phase = 3;
        g_hAt = Now();
        return;
    default:
        Late(g_hAt, "the client never said its verdict");
        return;
    }
}

void HostTick() {
    uint32_t w = 0;
    while (NextWord(w)) {}
    if (g_ended) return;
    switch (g_hst) {
    case HSt::WaitPeers:
        if (!g_s->IsSlotWorldReady(kClientSlot)) return;
        if (CurrentArm() == Arm::Last) PT::dev::SetUsesTotal(kHostSeed);
        HGo(HSt::Spawn);
        return;
    case HSt::Spawn:
        return HostSpawn();
    case HSt::WaitNamed:
        return HostNamed();
    case HSt::Run:
        return HostRun();
    }
}

// ======================================================================================================================
// the client
// ======================================================================================================================

uint32_t g_eid = 0;
uint64_t g_cAt = 0;
bool g_clockSet = false, g_judge = false, g_applied = false, g_haveDamaged = false, g_pressed = false, g_replied = false;
bool g_hostWord = false, g_handGone = false, g_hostJudged = false, g_ownDamaged = false, g_authorDone = false;
uint32_t g_ownDrainedBase = 0;
float g_damagedHp = 0.f, g_appliedHp = 0.f, g_hostHp = 0.f;
int32_t g_usesBefore = 0;
uint32_t g_askedBase = 0, g_repliesBase = 0, g_hintsBase = 0, g_destroyedBase = 0, g_soundsBase = 0;
ue_wrap::CachedObjRef g_tape;

struct Early {
    uint32_t eid;
    float health;
};
Early g_early[8];
size_t g_earlyN = 0;

// The state engine's write of the host's health onto a copy; one that comes before the eid word is kept.
void OnWrite(void* prop, uint8_t kind, const uint8_t* bytes, uint8_t len, bool join) {
    if (kind != PH::kHealthKind || len != PH::kHealthBytes) return;
    const uint32_t eid = KT::EidOf(prop);
    if (!eid) return;
    float h = 0.f;
    std::memcpy(&h, bytes, sizeof(h));
    if (!g_eid) {
        if (g_earlyN < 8) g_early[g_earlyN++] = {eid, h};
        return;
    }
    if (eid != g_eid) return;
    g_applied = true;
    g_appliedHp = h;
    Fact("the host's health written onto the copy: %.2f (%s)", h, join ? "a snapshot" : "live");
}

int32_t UsesOf(void* tape) {
    const int32_t off = tape ? R::FindPropertyOffset(R::ClassOf(tape), L"uses") : -1;
    return off >= 0 ? *reinterpret_cast<const int32_t*>(static_cast<const char*>(tape) + off) : -1;
}

// The tape's left click as the player's use runs it: the tape's `prop` is what the player looks at, which the tape's own tick keeps; the
// drill names it and calls the tape's playerHandUse_LMB on the hand actor in the same task, before another tick can change it.
bool PressTape(void* tape, void* copy) {
    void* const me = coop::players::Registry::Get().Local();
    const int32_t off = R::FindPropertyOffset(R::ClassOf(tape), L"prop");
    if (!me || off < 0) return false;
    std::memcpy(static_cast<char*>(tape) + off, &copy, sizeof(copy));
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(tape), L"playerHandUse_LMB"));
    return f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(tape, f);
}

// The copy is ready to be pressed on: the host's figure reached it (the damaged one, or the full one of the refusing arm). The read
// alone decides: a client's copy of a prop the host authors takes no damage of its own (prop_damage_gate), so a copy at the damaged
// figure holds the host's row. The write hook's own sighting is not required: it keys the copy by EidOf, which can miss (t2 t-fix:
// the copy read 12.50 while the hook had seen no write).
bool CopyReady(void* copy) {
    float mine = 0.f;
    if (!F::ReadImpactHealth(copy, mine)) return false;
    return std::fabs(mine - g_damagedHp) <= KT::kToleranceHp;
}

// The authored arm: the client claims the bottle as its syncer (every tick, so the episode lasts to the verdict), then damages its own
// copy by the game's impactDamage; its drain reports that to the host. True once the report is sent and the copy is the damaged one.
bool ClientAuthor(void* copy) {
    PS::Claim(copy, coop::net::PropSyncReason::DevDrill);   // idempotent each tick the episode lasts
    if (g_authorDone) return true;
    if (!g_ownDamaged) {
        if (PS::dev::EntryOf(g_eid).state != PS::dev::EntryState::Syncing) {
            Late(g_cAt, "the host never granted the client's claim");
            return false;
        }
        float before = 0.f;
        const char* why = "";
        g_ownDrainedBase = PH::Read().drained;
        if (!KT::ImpactHalf(copy, before, g_damagedHp, why, &Fact)) {
            Finish(RV::Outcome::Invalid, "%s", why);
            return false;
        }
        Fact("the client's impactDamage on its own claimed copy took its health from %.2f to %.2f", before, g_damagedHp);
        g_haveDamaged = g_ownDamaged = true;
        g_cAt = Now();
        return false;
    }
    if (PH::Read().drained <= g_ownDrainedBase) {
        Late(g_cAt, "the client's drain never read its damaged copy (no watch marked it)");
        return false;
    }
    g_authorDone = true;
    g_cAt = Now();
    return true;
}

// The answer is in: the verdict of the arms at the client's own events.
void JudgeAnswer() {
    const PT::Counts c = PT::Read();
    const uint32_t eid = g_eid;
    Fact("the answer for eid %u: outcome %u, %u uses left (hints told +%u, sounds +%u, destroyed +%u)", c.lastEid, static_cast<unsigned>(c.lastDetail),
         static_cast<unsigned>(c.lastCount), c.hintsTold - g_hintsBase, c.sounds - g_soundsBase, c.destroyed - g_destroyedBase);
    if (c.lastEid != eid) return Finish(RV::Outcome::Invalid, "the answer is for eid %u, not the pressed prop %u", c.lastEid, eid);
    void* const tape = g_tape.Get();
    switch (CurrentArm()) {
    case Arm::Fix:
    case Arm::FixAuth:
        if (c.lastDetail != PT::kRepaired || c.lastCount != g_usesBefore - 1)
            return Finish(RV::Outcome::Fail, "the host's answer is outcome %u with %u uses left, and a repair of a tape of %d uses owes outcome 0 with %d",
                          static_cast<unsigned>(c.lastDetail), static_cast<unsigned>(c.lastCount), g_usesBefore, g_usesBefore - 1);
        if (!tape || UsesOf(tape) != g_usesBefore - 1)
            return Finish(RV::Outcome::Fail, "the client's tape reads %d uses after the answer and the host's count is %d", tape ? UsesOf(tape) : -1,
                          g_usesBefore - 1);
        if (c.sounds <= g_soundsBase) return Finish(RV::Outcome::Fail, "the repair played no sound of the tape's own on its repairer");
        return;
    case Arm::Refuse:
        if (c.lastDetail != PT::kFine)
            return Finish(RV::Outcome::Fail, "the host's answer for a prop at full health is outcome %u, not 1 (the object is fine)", static_cast<unsigned>(c.lastDetail));
        if (c.hintsTold <= g_hintsBase) return Finish(RV::Outcome::Fail, "the answer said the object is fine and the game's hint was not told to the hint feed");
        if (!tape || UsesOf(tape) != g_usesBefore)
            return Finish(RV::Outcome::Fail, "the client's tape reads %d uses after a refusal and held %d", tape ? UsesOf(tape) : -1, g_usesBefore);
        return;
    case Arm::Last:
        if (c.lastDetail != PT::kRepaired || c.lastCount != 0)
            return Finish(RV::Outcome::Fail, "the host's answer is outcome %u with %u uses left, and the last use owes outcome 0 with 0",
                          static_cast<unsigned>(c.lastDetail), static_cast<unsigned>(c.lastCount));
        if (c.destroyed <= g_destroyedBase || g_tape.Get())
            return Finish(RV::Outcome::Fail, "the answer left no uses and the client's tape was not destroyed (destroyed +%u, tape %s)", c.destroyed - g_destroyedBase,
                          g_tape.Get() ? "alive" : "gone");
        return;
    default:
        return;
    }
}

// The host's word is behind its rows: the figure it carries is the host's copy as the other peers hold it.
void JudgeHostWord(void* copy) {
    float mine = 0.f;
    if (!F::ReadImpactHealth(copy, mine)) return Finish(RV::Outcome::Invalid, "the client's copy of the prop does not read");
    float full = 0.f;
    F::ReadImpactMaxHealth(copy, full);
    if (std::fabs(g_hostHp - full) > KT::kToleranceHp)
        return Finish(RV::Outcome::Fail, "the host's copy of the prop reads %.2f and its full health is %.2f", g_hostHp, full);
    if (std::fabs(mine - full) > KT::kToleranceHp)
        return Finish(RV::Outcome::Fail, "the client's copy reads %.2f, the host's %.2f and the full health %.2f (the host's row did not reach it)", mine,
                      g_hostHp, full);
    if (CurrentArm() == Arm::Last) return;   // its verdict waits for the host's hand
    Finish(RV::Outcome::Pass, "every peer reads full health %.2f; the answer carried outcome %u and %u uses left", full,
           static_cast<unsigned>(PT::Read().lastDetail), static_cast<unsigned>(PT::Read().lastCount));
}

// Each wait of the client is said as it begins, once, so a run that ends INVALID names the condition it stood at.
void Waiting(const char* step, const char* what) {
    static const char* s_last = nullptr;
    if (s_last == step) return;
    s_last = step;
    Fact("waiting on: %s", what);
}

// What the copy's health lacks, for the wait's line and for the bound's: whether it reads, what it reads against the damaged figure, and
// whether the state engine wrote the host's row onto it or still holds one for it.
const char* CopyWhy(void* copy) {
    static char s_why[260];
    float mine = 0.f;
    const bool reads = F::ReadImpactHealth(copy, mine);
    std::snprintf(s_why, sizeof(s_why), "the copy's health %s; it reads %.2f against the damaged %.2f; the host's row is %s (rows held for copies not "
                  "bound or not ready: %u)", reads ? "reads" : "does not read (no physicsImpact on it yet)", reads ? mine : 0.f, g_damagedHp,
                  g_applied ? "written" : "not written", PAS::HeldOf(PH::kHealthKind));
    return s_why;
}

void ClientRun() {
    void* const copy = KT::Copy(g_eid);
    if (!copy) {
        Waiting("copy", g_eid ? "a bound copy of the host's prop" : "the host's eid word");
        return void(Late(g_cAt, g_eid ? "the host's prop never had a copy here" : "the host's eid word never came"));
    }
    if (CurrentArm() == Arm::FixAuth && !ClientAuthor(copy)) return;
    if (!g_judge) {
        Waiting("judge", "the host's judge word");
        return void(Late(g_cAt, "the host's judge word never came"));
    }
    if (!g_pressed) {
        if (!CopyReady(copy)) {
            Waiting("ready", CopyWhy(copy));
            return void(Late(g_cAt, CopyWhy(copy)));
        }
        // The hand takes the tape and shows its class; a copy ready before that waits.
        void* hand = coop::hand_item::LocalHandActor();
        const bool holds = hand && coop::hand_item::ClassNameIsA(R::ClassNameOf(hand), kTapeCls);
        if (!holds) {
            static bool taken = false;
            if (!taken) {
                taken = true;
                if (!coop::dev::drill_hand::TakeIntoHandNow(kTapeRow, kTapeCls)) return Finish(RV::Outcome::Invalid, "the hand did not take an office tape");
                g_cAt = Now();
                return;
            }
            Waiting("hand", "the hand to show the office tape");
            return void(Late(g_cAt, "the hand never showed the office tape"));
        }
        g_tape.Set(hand);
        g_usesBefore = UsesOf(hand);
        const PT::Counts c = PT::Read();
        g_askedBase = c.asked;
        g_repliesBase = c.replies;
        g_hintsBase = c.hintsTold;
        g_destroyedBase = c.destroyed;
        g_soundsBase = c.sounds;
        if (!PressTape(hand, copy)) return Finish(RV::Outcome::Invalid, "the tape's left click could not be run on its copy");
        g_pressed = true;
        g_cAt = Now();
        Fact("the tape (%d uses) was pressed on the copy %u of health %.2f", g_usesBefore, g_eid, g_damagedHp);
        // The press is asked of the host at its PRE, in the same call: a press that sent no ask ran the game's body on the copy alone.
        if (PT::Read().asked <= g_askedBase)
            return Finish(RV::Outcome::Fail, "the tape's left click was never asked of the host (the game's body ran on the client's copy alone: its tape reads %d "
                          "uses, its prop %.2f)", UsesOf(hand), [&] { float h = 0.f; F::ReadImpactHealth(copy, h); return h; }());
        return;
    }
    if (!g_replied) {
        if (PT::Read().replies <= g_repliesBase) {
            Waiting("reply", "the host's answer to the tape's ask");
            return void(Late(g_cAt, "the host never answered the tape's ask"));
        }
        g_replied = true;
        JudgeAnswer();
        g_cAt = Now();
        return;
    }
    if (!g_hostWord) {
        Waiting("word", "the host's word behind its rows");
        return void(Late(g_cAt, "the host's word behind its rows never came"));
    }
    if (!g_hostJudged) {
        g_hostJudged = true;
        JudgeHostWord(copy);
        if (g_ended) return;
    }
    if (CurrentArm() == Arm::Last && !g_handGone) {
        Waiting("handgone", "the host's mirror of the client's hand to empty");
        return void(Late(g_cAt, "the host's mirror of the hand never emptied"));
    }
    if (CurrentArm() == Arm::Last) {
        void* const hand = coop::hand_item::LocalHandActor();
        if (hand && coop::hand_item::ClassNameIsA(R::ClassNameOf(hand), kTapeCls))
            return Finish(RV::Outcome::Fail, "the client's hand still shows an office tape after its last use");
        Finish(RV::Outcome::Pass, "the last use was taken: the client's tape is destroyed and the host's mirror of its hand is empty, and every peer reads full health");
    }
}

void ClientOnWord(uint32_t w) {
    if ((w & kTagMask) == kEidTag) {
        g_eid = w & 0x0FFFFFFFu;
        g_cAt = Now();
        for (size_t i = 0; i < g_earlyN; ++i)
            if (g_early[i].eid == g_eid) {
                g_applied = true;
                g_appliedHp = g_early[i].health;
            }
        g_earlyN = 0;
    } else if ((w & kTagMask) == kHealthTag) {
        if (!g_haveDamaged) {
            g_damagedHp = HealthOfWord(w);
            g_haveDamaged = true;
        } else {
            g_hostHp = HealthOfWord(w);
            g_hostWord = true;
        }
    } else if (w == kJudge) {
        g_judge = true;
    } else if (w == kHandGone) {
        g_handGone = true;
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
    if (!g_eid) return void(Late(g_cAt, "the host never named its prop"));
    ClientRun();
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off) return;
    g_s = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kPropTape);
        g_read = 0;
    }
    if (g_ended) return;
    if (IsHost()) HostTick();
    else ClientTick();
}

void OnDisconnect() {
    if (CurrentArm() == Arm::Off) return;
    if (!g_said) g_ended = false;
    g_markBase = DM::Count(DM::Tag::kPropTape);
    g_read = 0;
    g_eid = 0;
    g_clockSet = g_judge = g_applied = g_haveDamaged = g_pressed = g_replied = g_hostWord = g_handGone = g_hostJudged = false;
    g_ownDamaged = g_authorDone = false;
    g_earlyN = 0;
    g_hst = HSt::WaitPeers;
    g_phase = 0;
}

}  // namespace coop::dev::prop_tape_drill
