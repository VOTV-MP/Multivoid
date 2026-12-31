// coop/dev/shots_drill_host.cpp -- see coop/dev/shots_drill.h. The host's half: it holds the gamemode's gun rule (a client's
// gun runs on the host's world rule), checks that the two clients stand within the cue's range of each other, takes its
// counters, says it is ready in the lobby chat, and then judges. A refusal or an excess (more shots judged, cued or blasted
// than the arm fires) is a FAIL at once. The verdict is said at the LAST shot: when the shooter's done line says its last
// report is sent, the host has every shot of the arm judged under the arm's row with no refusal and each cued (the rpg: and its
// blast accepted once and its SPENT sent, and no rocket of the host's own beside the client's), said in one DONE line.
// The cue is the one thing the host may be told not to do (shots_cue_off): its DONE line then says cue=off, which the
// watcher's half takes as its own FAIL. The host's own check of that knob is that it took effect, no cue sent.
// A forged arm (not_holder, impact_over) is decided at the refusal instead: refused for the arm's reason is PASS, judged is FAIL.
// A hit arm (forged_key, extra_hits) spawns a creature before its ready line and is decided at the judge's entry counters.
// The flare arm is no shot: the host decides at the flare birth it accepts of the shooter (a player's birth).
// The join arm runs the stage and the judge twice: the second round begins on a ready line of a new watcher.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "explosion_drill_source.h"  // Guard, Unguard (co-located private header)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_world_enum.h"  // DrainPendingExSpawns: the element, in the spawn's call
#include "coop/dev/drill_chat.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_copies.h"
#include "coop/player/player_damage.h"
#include "coop/world/explosion_request.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::shots_drill::detail {

namespace XD = coop::dev::explosion_drill::detail;
namespace SH = coop::shots;
namespace ER = coop::explosion_request;
namespace DC = coop::dev::drill_chat;

namespace {

enum class HP : uint8_t { Guard, Stage, Judge, Done };

struct Host {
    HP                       phase = HP::Guard;
    Clock::time_point        stageAt{}, judgeAt{}, doneAt{};
    SH::LaneCounters         sh0{};
    ER::Counters             er0{};
    uint32_t                 hitsRefused0 = 0, hitsDelivered0 = 0;  // a victim arm: the puppet's hits the host refused and delivered before
    uint32_t                 captured0 = 0;  // a blast-landing arm: the explosions the host's capture had sent before the shooter fired
    uint64_t                 flares0 = 0;    // the flare arm: the flare births accepted before the baseline
    int                      rockets0 = 0;   // a blast arm: the host's own live rockets before the shooter fired
    bool                     targetMade = false;  // a hit arm's creature is spawned
    bool                     boxMade = false;     // the arm's target (the sonic arm's box, an effect arm's box or food) is staged
    bool                     armed = false;  // the chat history is being recorded
    bool                     subscribed = false;  // the flare arm's birth subscriber is in
    int                      life = 1;       // the join arm's second life is the second watcher's
    std::vector<std::string> sawTails;       // the watcher ready lines' tails the stage has taken (the join arm)
    uint32_t                 cookedEid = 0;  // hosted_cook: the element id of the prop the cook made
    int                      poseSent = 0;   // hosted_zerog: the target's places said so far
    Clock::time_point        poseAt{};
    bool                     targetSaid = false;  // an effect arm: the staged target's element id is said
    Clock::time_point        targetAt{};
};
Host g_h;

// The flare births the host accepted of the shooter (prop_drop_intent's accepted-birth subscribers).
uint64_t g_flareBorn = 0;

constexpr const wchar_t* kFlareCls  = L"prop_flare_C";

unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

void Edge(Clock::time_point& t) {
    if (t == Clock::time_point{}) t = Clock::now();
}

// A client's puppet place on this host as its pose stream put it, once the puppet stands: the same read the cue's near list
// takes (coop/shots/shot_cue.cpp), so the stage measures what the cue will.
bool PuppetAt(uint8_t slot, ue_wrap::FVector& at) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() && rp->GetActor() && rp->TryGetStreamedLocation(at);
}

// The host's live rockets (prop_rocket_C) that are not this
// lane's show copies: a client's projectile the host flew itself would be one.
int HostRockets() {
    namespace R  = ue_wrap::reflection;
    namespace OI = ue_wrap::object_index;
    int n = 0;
    OI::DrainAll();
    if (void* cls = OI::ClassByName(L"prop_rocket_C"))
        OI::ForEachInstance(
            cls,
            [](void* ctx, void* obj, int32_t) {
                if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") &&
                    !coop::shots::copies::IsCopy(obj))
                    ++*static_cast<int*>(ctx);
            },
            &n);
    return n;
}

// A flare the shooter's gun made crossed to this host as a player's birth.
void OnBirthAccepted(uint8_t slot, coop::prop_drop_intent::BirthSource, const std::wstring&, const std::wstring& cls, void*) {
    if (slot != kShooterSlot || ::_wcsicmp(cls.c_str(), kFlareCls) != 0) return;
    ++g_flareBorn;
    Info("host accepted a player's birth class=%ls slot=%u (flares %llu)", cls.c_str(), static_cast<unsigned>(slot),
         U(g_flareBorn));
}

void Finish() {
    XD::Unguard();
    g_h.phase = HP::Done;
}

void HostFail(const Spec& sp, const char* fmt, ...) {
    char    why[240];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    Fail("host", sp, "%s", why);
    Finish();
}

// The two clients' places: the watcher must be told of a shot of the shooter's, which is within kCueRangeCm of its origin.
// The default spawn puts both players at one spot, but this reads it. False until both puppets stand; Done with an INVALID
// when they do not stand within range.
bool Staged(const Spec& sp) {
    ue_wrap::FVector shooter{}, watcher{};
    if (!PuppetAt(kShooterSlot, shooter) || !PuppetAt(kWatcherSlot, watcher)) return false;
    const float dx = shooter.X - watcher.X, dy = shooter.Y - watcher.Y, dz = shooter.Z - watcher.Z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    Info("host stage arm=%s shooter=(%.0f,%.0f,%.0f) watcher=(%.0f,%.0f,%.0f) dist=%.0f cm (range %.0f)", sp.name, shooter.X,
         shooter.Y, shooter.Z, watcher.X, watcher.Y, watcher.Z, dist, kCueRangeCm);
    if (dist > kCueRangeCm) {
        Invalid("host", sp, "the watcher stands %.0f cm from the shooter, past the cue's %.0f", dist, kCueRangeCm);
        Finish();
        return false;
    }
    return true;
}

// How far ahead of the shooter's puppet a hit arm's creature is spawned: close enough that the line of sight to it is clear,
// as creature_hit_drill spawns its own ahead of the puppet.
constexpr float kTargetAheadCm = 500.f;
constexpr const wchar_t* kTargetPath = L"/Game/objects/npc/npc_zombie.npc_zombie_C";

// A hit arm's target: a zombie spawned ahead of the shooter's puppet through the host's own NPC lane, so the shooter finds
// its mirror and names its element. False, with the arm said INVALID, when it was not made.
bool SpawnTarget(const Spec& sp) {
    namespace P = ue_wrap::profile;
    coop::RemotePlayer* rp     = coop::players::Registry::Get().Puppet(kShooterSlot);
    void*               puppet = rp ? rp->GetActor() : nullptr;
    ue_wrap::FVector    at{};
    ue_wrap::FRotator   facing{};
    void* cls = ue_wrap::object_index::ClassByName(P::name::NpcClass_Zombie);
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kTargetPath);
    if (!cls || !puppet || !ue_wrap::engine::TryGetActorLocation(puppet, at) ||
        !ue_wrap::engine::TryGetActorRotation(puppet, facing)) {
        Invalid("host", sp, "the target's class or the shooter's puppet pose could not be read (class=%d puppet=%d)", cls ? 1 : 0,
                puppet ? 1 : 0);
        return false;
    }
    const float yaw = facing.Yaw * 0.01745329252f;
    at.X += std::cos(yaw) * kTargetAheadCm;
    at.Y += std::sin(yaw) * kTargetAheadCm;
    void* creature = coop::dev::spawn_npc::SpawnAt(P::name::NpcClass_Zombie, at);
    coop::npc_world_enum::DrainPendingExSpawns();
    const coop::element::ElementId eid =
        creature ? coop::element::Registry::Get().EidForActor(creature) : coop::element::kInvalidId;
    if (eid == coop::element::kInvalidId) {
        Invalid("host", sp, "the target was not made or not enrolled as an Npc element (spawned=%d)", creature ? 1 : 0);
        return false;
    }
    Info("host spawned the hit target eid=%u", static_cast<unsigned>(eid));
    return true;
}

// Whether the watcher said it is ready. The join arm's second life is a new process whose line has a tail the first one's did
// not: a ready line the stage has not taken yet.
bool WatcherSaid(const Spec& sp) {
    if (!sp.join) return DC::SeenHas(WatcherReadyLine(sp));
    for (const std::string& tail : WatcherReadyTails(sp))
        if (std::find(g_h.sawTails.begin(), g_h.sawTails.end(), tail) == g_h.sawTails.end()) return true;
    return false;
}

void Stage(coop::net::Session& s, const Spec& sp) {
    Host& h = g_h;
    Edge(h.stageAt);
    // The watcher joins once the shooter's join window has closed, after its own boot and load: either life's stage waits
    // on a joiner, so both take the rejoin's bound.
    const auto bound = kRejoinBound;
    if (!s.IsSlotWorldReady(kShooterSlot) || !s.IsSlotWorldReady(kWatcherSlot) || !WatcherSaid(sp)) {
        if (Past(h.stageAt, bound)) {
            Invalid("host", sp, "the two clients and the watcher's ready line never came (shooter ready %d, watcher ready %d)",
                    s.IsSlotWorldReady(kShooterSlot) ? 1 : 0, s.IsSlotWorldReady(kWatcherSlot) ? 1 : 0);
            Finish();
        }
        return;
    }
    if (!Staged(sp)) {
        if (g_h.phase != HP::Done && Past(h.stageAt, bound)) {
            Invalid("host", sp, "a client's puppet never stood");
            Finish();
        }
        return;
    }
    // A hit arm's creature exists before the line that sends the shooter to find it.
    if (HitsTarget(sp) && !h.targetMade) {
        if (!SpawnTarget(sp)) return Finish();
        h.targetMade = true;
    }
    if (StagesTarget(sp) && !h.boxMade) {
        if (!StageTarget(sp)) return Finish();
        h.boxMade = true;
    }
    // An effect arm's shooter aims at this host's own staged target by its element id, never by class: the world holds other props of
    // the same class. The line is said once the prop lane has given the target an id; the ready line follows it.
    if (sp.targetClass && !h.targetSaid) {
        Edge(h.targetAt);
        const uint32_t eid = StagedTargetEid();
        if (!eid) {
            if (Past(h.targetAt, kBound)) {
                Invalid("host", sp, "the staged target never got an element id");
                Finish();
            }
            return;
        }
        DC::Say(HostTargetPrefix(sp) + std::to_string(eid));
        h.targetSaid = true;
        Info("host named the staged target eid=%u", static_cast<unsigned>(eid));
    }
    // The shooter fires on this line, so every baseline is taken before it is said.
    h.sh0 = SH::GetCounters();
    h.er0 = ER::GetCounters();
    h.captured0 = coop::explosion_sync::GetCounters().captured;
    h.hitsRefused0 = coop::player_damage::RefusedDamage();
    h.hitsDelivered0 = coop::player_damage::DeliveredCount();
    h.flares0 = g_flareBorn;
    if (sp.blast) h.rockets0 = HostRockets();
    if (sp.join) h.sawTails = WatcherReadyTails(sp);
    DC::Say(HostReadyLine(sp, h.life));
    h.phase = HP::Judge;
    Info("host ready arm=%s life=%d (gamemode guard held, baseline taken)", sp.name, h.life);
}

// An arm whose shooter asks nothing of the host: no report reaches it, so it judges and makes nothing, and its verdict is the
// shooter's done line (said once its outbox is empty with nothing sent) read against the host's own counters.
void JudgeLocal(const Spec& sp) {
    Host& h = g_h;
    Edge(h.judgeAt);
    const SH::LaneCounters sh = SH::GetCounters();
    if (sh.judged > h.sh0.judged || sh.hostedMade > h.sh0.hostedMade)
        return HostFail(sp, "judged %llu and made %llu shot(s) of a shooter that was not ready", U(sh.judged - h.sh0.judged),
                        U(sh.hostedMade - h.sh0.hostedMade));
    if (sh.refused > h.sh0.refused) return HostFail(sp, "a message of a shooter that was not ready was refused (%s)", RisenReason(sh, h.sh0));
    if (!DC::SeenHas(ShooterDonePrefix(sp, h.life))) {
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "the shooter never said its shot played here");
            Finish();
        }
        return;
    }
    Info("host DONE PASS arm=%s judged=0 made=0 (the shot played on the shooter)", sp.name);
    DC::Say(HostDonePrefix(sp) + HostDoneHead(sp, h.life) + "cue=off judged=0");
    Finish();
}

// A forged report's verdict, decided at the first counter that moves: refused for the arm's reason is PASS, judged or refused
// for another reason is FAIL. No cue is expected, and the DONE line says so.
void JudgeForged(const Spec& sp) {
    Host& h = g_h;
    Edge(h.judgeAt);
    char text[240] = "";
    switch (ForgedOutcome(sp, SH::GetCounters(), h.sh0, text, sizeof(text))) {
    case Forged::Waiting:
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "the forged report was neither refused nor judged within the bound");
            Finish();
        }
        return;
    case Forged::Judged:
    case Forged::WrongReason: return HostFail(sp, "%s", text);
    case Forged::Refused: break;
    }
    Info("host DONE PASS arm=%s refused='%s' judged=0", sp.name, sp.refuses);
    DC::Say(HostDonePrefix(sp) + "refused judged=0");
    Finish();
}

// The verdict of a hit arm's forged entries, decided at the host's counted outcome for them: every entry has its verdict, and
// the arm's refusal holds (PASS), or an entry was applied that must not be, or another reason refused one (FAIL). Null while
// the count is short; else the failure's text, or "" for the pass.
const char* EntriesVerdict(const Spec& sp, const SH::LaneCounters& now, char* text, size_t n) {
    switch (EntriesOutcome(sp, now, g_h.sh0, text, n)) {
    case Entries::Waiting: return nullptr;
    case Entries::Held: return "";
    case Entries::Applied:
    case Entries::WrongReason: return text;
    }
    return nullptr;
}

// forged_key: the report is refused for its own reason first (the shot is a refused one), then the ShotHit's entry decides.
void JudgeKey(const Spec& sp) {
    Host& h = g_h;
    Edge(h.judgeAt);
    const SH::LaneCounters now = SH::GetCounters();
    char text[240] = "";
    switch (ForgedOutcome(sp, now, h.sh0, text, sizeof(text))) {
    case Forged::Waiting:
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "the forged report was neither refused nor judged within the bound");
            Finish();
        }
        return;
    case Forged::Judged:
    case Forged::WrongReason: return HostFail(sp, "%s", text);
    case Forged::Refused: break;
    }
    // A message the receive boundary refused is no entry the judge will count: the verdict is known.
    for (size_t i = 0; i < now.nReasons; ++i)
        if (now.reasons[i].why && std::strcmp(now.reasons[i].why, sp.refuses) != 0 &&
            now.reasons[i].n > SH::RefusedFor(h.sh0, now.reasons[i].why))
            return HostFail(sp, "a message of the forged shot was refused (%s)", now.reasons[i].why);
    const char* verdict = EntriesVerdict(sp, now, text, sizeof(text));
    if (!verdict) {
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "the forged entry was neither applied nor refused within the bound");
            Finish();
        }
        return;
    }
    if (*verdict) return HostFail(sp, "%s", verdict);
    Info("host DONE PASS arm=%s refused='%s' entry_refused='%s' entries_applied=0", sp.name, sp.refuses, sp.entryReason);
    DC::Say(HostDonePrefix(sp) + "refused judged=0");
    Finish();
}

// The flare is no shot: the host's event is the birth it accepts of the shooter's flare as a player's. More flares than the
// arm fires is a FAIL at once.
void JudgeFlare(const Spec& sp) {
    Host& h = g_h;
    Edge(h.judgeAt);
    const uint64_t born = g_flareBorn - h.flares0;
    if (born > static_cast<uint64_t>(sp.shots))
        return HostFail(sp, "the host accepted %llu flares of the shooter for %d shot(s)", U(born), sp.shots);
    if (born < static_cast<uint64_t>(sp.shots)) {
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "the shooter's flare never crossed as a player's birth within the bound (%llu of %d)", U(born),
                    sp.shots);
            Finish();
        }
        return;
    }
    Info("host DONE PASS arm=%s flares=%llu (a fun gun's fired prop crossed as a player's birth)", sp.name, U(born));
    DC::Say(HostDonePrefix(sp) + "flares=" + std::to_string(born));
    Finish();
}

// A blast arm: no live rocket of the host's own may stand beside the client's shot (a client's rocket the host flew itself
// would blast a second time), judged at the report and again after the blast. Null when none, else the FAIL's text.
const char* HostRocketFault(char* text, size_t n, int& now) {
    now = HostRockets();
    if (now == g_h.rockets0) return nullptr;
    std::snprintf(text, n, "the host holds %d live %ls of its own where it held %d before the client's shot", now, L"prop_rocket_C",
                  g_h.rockets0);
    return text;
}

// Every shot of the arm is judged, cued, and (a blast arm) spent: the host's verdict at the shooter's done line. A refusal or
// an excess fails at once, before that line.
void Judge(const Spec& sp) {
    Host& h = g_h;
    if (sp.localOnly) return JudgeLocal(sp);
    if (sp.refuses) return sp.entryReason ? JudgeKey(sp) : JudgeForged(sp);
    if (sp.show == Show::Prop) return JudgeFlare(sp);
    Edge(h.judgeAt);
    const SH::LaneCounters sh = SH::GetCounters();
    const ER::Counters     er = ER::GetCounters();
    if (sh.refused > h.sh0.refused)
        return HostFail(sp, "a shot message was refused (%s), %llu in all", RisenReason(sh, h.sh0),
                        U(sh.refused - h.sh0.refused));
    for (int r = 0; r < static_cast<int>(ER::Refusal::Count); ++r)
        if (er.refused[r] > h.er0.refused[r])
            return HostFail(sp, "the explosion lane refused a request (%s)", ER::RefusalName(static_cast<ER::Refusal>(r)));
    const uint64_t judged = sh.judged - h.sh0.judged;
    const uint64_t shots  = static_cast<uint64_t>(sp.shots);
    if (judged > shots) return HostFail(sp, "judged %llu shots for %llu fire bodies", U(judged), U(shots));
    static const bool knob = coop::config::ResolveFlag(::coop::config_registry::rows::shots_cue_off);
    const uint64_t cues = sh.cuesSent - h.sh0.cuesSent;
    if (knob && cues != 0) return HostFail(sp, "shots_cue_off is on and %llu cue(s) were sent", U(cues));
    if (cues > judged) return HostFail(sp, "%llu cues were sent for %llu judged shots", U(cues), U(judged));
    const uint64_t accepted = er.requestsAccepted[0] - h.er0.requestsAccepted[0];
    if (sp.blast && accepted > shots) return HostFail(sp, "%llu blasts were accepted for %llu shots", U(accepted), U(shots));
    if (judged != 0 && sh.judgedBy[sp.rowId] - h.sh0.judgedBy[sp.rowId] != judged)
        return HostFail(sp, "a shot was judged under another row than %s's", sp.name);
    // The row reports the shooter's gun fired for real: its last report is sent when the shooter says so, and the verdict
    // is then the judge's count, so a decision at the first shot of three is never made. A one-shot forged arm has no such line.
    if (FiresRows(sp) && !DC::SeenHas(ShooterDonePrefix(sp, h.life))) {
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "the shooter never said its last shot was sent (judged %llu of %d)", U(judged), sp.shots);
            Finish();
        }
        return;
    }
    if (judged < shots) {
        // Said sent, or the one forged report: the judge serves its queue a few heads a tick, so its count catches up.
        Edge(h.doneAt);
        if (Past(h.doneAt, FiresRows(sp) ? kStepBound : kBound)) {
            Invalid("host", sp, "%llu of %d shot(s) were judged within the bound", U(judged), sp.shots);
            Finish();
        }
        return;
    }
    int  rockets = 0;
    char fault[240] = "";
    if (sp.blast && HostRocketFault(fault, sizeof(fault), rockets)) return HostFail(sp, "%s", fault);
    // Decided at the last shot: each judged shot was cued (judged and cued are one call of the judge).
    if (!knob && cues < judged)
        return HostFail(sp, "%llu shots were judged and %llu cued (no client within range took the rest)", U(judged), U(cues));
    // extra_hits: the shot is judged and its entries counted in the one call, so they are read now; a surplus applied is a FAIL.
    if (sp.entryReason) {
        char        text[240] = "";
        const char* verdict   = EntriesVerdict(sp, sh, text, sizeof(text));
        if (!verdict) {
            if (Past(h.judgeAt, kBound)) {
                Invalid("host", sp, "the forged entries were not all counted within the bound");
                Finish();
            }
            return;
        }
        if (*verdict) return HostFail(sp, "%s", verdict);
    }
    uint64_t spent = 0;
    if (sp.blast && !knob) {
        // A SPENT ends a show copy: a shot with none (the fireball) is spent with no message.
        spent = sh.spentMsgs - h.sh0.spentMsgs;
        if (accepted == 0 || (sp.copyClass && spent == 0)) {
            if (Past(h.judgeAt, kBound)) {
                Invalid("host", sp, "the shot's blast was not accepted and spent within the bound (accepted %llu, spent %llu)",
                        U(accepted), U(spent));
                Finish();
            }
            return;
        }
    }
    // A hosted arm: the host made each shot it judged (the sonic arm: and its blast pushed the box).
    if (sp.hosted) {
        char text[200];
        if (const char* hostedFault = HostedHostFault(sp, sh, h.sh0, judged, text, sizeof(text)))
            return HostFail(sp, "%s", hostedFault);
        // An effect arm: what the effect did to the staged target (its component stands, or the raw food is cooked).
        if (const char* worldFault = EffectWorldFault(sp, text, sizeof(text))) return HostFail(sp, "%s", worldFault);
        // The cook's product: the raw food is gone (above) and a prop was born where it stood. Its element id is what the watcher
        // looks for; it is told with the DONE line. Its enrolment follows the cook by a tick or more: the bound only says INVALID.
        if (sp.arm == Arm::HostedCook && !h.cookedEid && !CookedProp(h.cookedEid)) {
            if (Past(h.judgeAt, kBound)) {
                Invalid("host", sp, "no prop was born where the raw food stood within the bound");
                Finish();
            }
            return;
        }
        // The zero-g target's place, said twice (at the effect, and kPoseGap on): the watcher's mirror must follow it. The gap is the
        // interval the motion is measured over, not a wait for a verdict.
        if (sp.arm == Arm::HostedZerog && h.poseSent < kPoseSamples) {
            if (h.poseSent > 0 && !Past(h.poseAt, kPoseGap)) return;
            ue_wrap::FVector at{};
            if (!TargetPose(at)) return HostFail(sp, "the zero-g target is gone before its place was sampled (%d of %d)", h.poseSent, kPoseSamples);
            char line[96];
            std::snprintf(line, sizeof(line), "%.0f %.0f %.0f", at.X, at.Y, at.Z);
            DC::Say(HostPosePrefix(sp, h.poseSent) + line);
            h.poseAt = Clock::now();
            ++h.poseSent;
            return;
        }
    }
    // A shot actor that blasts by itself (the fireball): its native explosion is the event, captured here before the verdict.
    if (sp.landsBlast && coop::explosion_sync::GetCounters().captured <= h.captured0) {
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "the shot's own blast was not captured within the bound");
            Finish();
        }
        return;
    }
    // After the blast too: the host's own rocket count is what it was before the client's shot.
    if (sp.blast && HostRocketFault(fault, sizeof(fault), rockets)) return HostFail(sp, "%s", fault);
    // A victim arm: the host's shot actor struck the client's puppet, and the host's own counters say whether the hit was
    // delivered to its owner or refused, the event the victim decides on (not a clock: the hit may still be in flight).
    std::string hit;
    if (sp.victim) {
        const bool seen = coop::player_damage::RefusedDamage() > h.hitsRefused0 || coop::player_damage::DeliveredCount() > h.hitsDelivered0;
        if (!seen) {
            if (Past(h.judgeAt, kBound)) {
                Invalid("host", sp, "the shot actor's hit on the victim's puppet was neither delivered nor refused within the bound");
                Finish();
            }
            return;
        }
        hit = coop::player_damage::DeliveredCount() > h.hitsDelivered0 ? " hit=delivered" : " hit=refused";
    }
    if (sp.arm == Arm::HostedCook) hit += " cooked=" + std::to_string(h.cookedEid);
    Info("host DONE PASS arm=%s judged=%llu cue=%s cues=%llu accepted=%llu spent=%llu host_rockets=%d life=%d", sp.name,
         U(judged), knob ? "off" : "on", U(cues), U(sp.blast ? accepted : 0), U(spent), rockets, h.life);
    DC::Say(HostDonePrefix(sp) + HostDoneHead(sp, h.life) + (knob ? "cue=off" : "cue=on") + " judged=" + std::to_string(judged) + hit);
    if (sp.join && h.life == 1) {
        // The first shot is done: the next watcher's ready line starts the second life's stage.
        h.life = 2;
        h.phase = HP::Stage;
        h.stageAt = {};
        h.judgeAt = {};
        h.doneAt  = {};
        return;
    }
    Finish();
}

}  // namespace

void HostTick(coop::net::Session& s, const Spec& sp) {
    Host& h = g_h;
    if (!h.armed) {
        h.armed = true;
        DC::SeenHas(WatcherReadyLine(sp));  // arms the chat history before the watcher speaks
    }
    if (sp.show == Show::Prop && !h.subscribed) {
        coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirthAccepted);
        h.subscribed = true;
    }
    switch (h.phase) {
    case HP::Guard: {
        // Every tick until the gamemode resolves: a member that does not is said once.
        if (XD::Guard(true) == nullptr) h.phase = HP::Stage;
        return;
    }
    case HP::Stage: return Stage(s, sp);
    case HP::Judge: return Judge(sp);
    case HP::Done: return;
    }
}

void HostReset() {
    if (g_h.phase != HP::Done) XD::Unguard();
    g_h = Host{};
    g_flareBorn = 0;
}

}  // namespace coop::dev::shots_drill::detail
