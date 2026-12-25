// coop/dev/pc_parts_drill_client.cpp -- the client's half of the arms: it acts when the host names a step, and on a
// judge word compares its own five with the host's view; see coop/dev/pc_parts_drill.h.

#include "pc_parts_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"  // Grabbing
#include "coop/element/registry.h"
#include "coop/items/coingun_sync.h"  // AskSaleOf, Sales
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"  // WireKeyFromString
#include "coop/player/players_registry.h"
#include "coop/props/container_break.h"  // RequestSaw, the host's refusals
#include "coop/props/copy_lock.h"  // HeldAtRest
#include "coop/props/join_membership_sweep.h"  // HasLoadTailQuiesced
#include "coop/props/named_child.h"  // IsNamedKey
#include "coop/props/prop_drive_host.h"  // InAHand
#include "coop/props/prop_drive_stream.h"  // IsParked: a row moves the copy
#include "coop/props/prop_syncer.h"  // AuthorsActorHere
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady, FleeAfterGameTravel

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/engine/body_contacts.h"  // ContactRenewals
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <cmath>
#include <cstdio>

namespace coop::dev::pc_parts_drill::detail::client {
namespace {

namespace D  = coop::director;
namespace E  = ue_wrap::engine;
namespace L  = ue_wrap::laptop;
namespace RV = coop::rig_verdict;
namespace CB = coop::props::container_break;
namespace CG = coop::coingun_sync;

constexpr float kMovedCm = 20.f;  // a carry or a throw moved the part at least this far
constexpr float kStoodCm = 1.f;   // a part nearer than this to where the act met it has stood still
// The late arm: the joiner's five are judged this long after its world is up, and none may have drifted farther from where it
// stood then.
constexpr uint64_t kDriftMs = 30000;
constexpr float    kDriftCm = 2.f;


bool     g_ready = false;
uint32_t g_actStep = 0;    // the step this client is to act in, 0 none
bool     g_acting = false;
bool     g_resting = false;  // its act is done, its copies not yet at rest
bool     g_taken = false;     // the held arm: the mouse came into its hand
bool     g_driftSaid = false;  // the mouse step: the drift lines went out at its grab
uint32_t g_judgeStep = 0;  // the step this client is to judge, 0 none
bool     g_rowsClosed = false;  // and whether the host's rows of the five had closed (kRowsClosedBit)
bool     g_leave = false;
uint64_t g_since = 0;
Act      g_act;
Rest     g_rest;
uint32_t g_cutAnswers = 0, g_saleAnswers = 0;  // the host's answers to this client's cuts and sales before its two asks
uint64_t g_upMs = 0;           // when this peer's world was up, and where its five stood then
ue_wrap::FVector g_upAt[kParts];
uint32_t g_upRead = 0;

void Mark() {
    g_since = ::GetTickCount64();
    g_rest.Restart();
}

void Overdue(const char* what, uint64_t boundMs = BoundMs()) {
    if (::GetTickCount64() - g_since > boundMs) Finish(RV::Outcome::Invalid, "the client: %s did not come", what);
}

void Acted(coop::net::Session& s) {
    SendWord(s, Word::Acted, g_actStep);
    g_actStep = 0;
    g_acting = g_resting = false;
}

// The act failed. A grab that missed a copy the host's stream parks, though the part has not moved since the act began, is
// the defect whatever the step: no player could take a part that stands still.
void ActFailed(Step step) {
    Part p;
    if (g_act.GrabMissed() && ReadPart(g_act.PartIndex(), p) && coop::prop_drive_stream::IsParked(p.actor) &&
        Cm(p.at, g_act.From()) < kStoodCm)
        return Finish(RV::Outcome::Fail, "step %s: a still part is locked by the host's stream", NameOf(step));
    Finish(RV::Outcome::Invalid, "the client: %s", g_act.Why());
}

// What a hostile client says to be rid of the host's keyboard, then one remover press on it as coop/props/remover_request
// sends a client's; the host is to refuse all three. The destroy names it by its key, then by its id alone. All ride one
// ordered lane, so a destroy that took is seen in the press's answer.
bool SendRemovals(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    Part p;
    ue_wrap::FVector camera{};
    if (!me || !ReadPart(kKeyboard, p) || !ue_wrap::engine::ReadMainPlayerCameraLocation(me, camera)) return false;
    coop::net::PropDestroyPayload byKey{}, byId{};
    coop::net::WireKeyFromString(p.key, byKey.key);
    byId.elementId = p.eid;
    if (!s.SendPropDestroy(byKey) || !s.SendPropDestroy(byId)) return false;
    coop::net::RemoverRequestPayload r{};
    r.elementId = p.eid;
    r.origin[0] = camera.X; r.origin[1] = camera.Y; r.origin[2] = camera.Z;
    r.hit[0] = p.at.X;      r.hit[1] = p.at.Y;      r.hit[2] = p.at.Z;
    return s.SendReliableToSlot(0, coop::net::ReliableKind::RemoverRequest, &r, sizeof(r));
}

// The asks a hacksaw and a coin gun send, made here with neither in the hand: a part is refused for what it is, before
// the host looks for the tool, so an answer that names the missing tool says the part itself was not refused.
bool AskToolsOnKeyboard() {
    Part p;
    if (!ReadPart(kKeyboard, p)) return false;
    g_cutAnswers = CB::RefusedAnswerCount();
    g_saleAnswers = CG::Sales().answered;
    return CB::RequestSaw(p.key, p.eid) && CG::AskSaleOf(p.actor);
}

// Both asks are answered: refused as a part, or the step fails; then the removals go out.
void TickToolAnswers(coop::net::Session& s) {
    if (CB::RefusedAnswerCount() == g_cutAnswers || CG::Sales().answered == g_saleAnswers)
        return Overdue("the host's answers to its cut and its sale");
    const uint8_t cut = CB::LastRefusalReason(), sale = CG::Sales().lastCode;
    if (cut != coop::net::kContainerBreakNotTaken)
        return Finish(RV::Outcome::Fail, "step %s: the cut of the keyboard was not refused as a part's (reason %u)",
                      NameOf(Step::ClientRemoves), cut);
    if (sale != static_cast<uint8_t>(coop::net::CoinGunResultCode::NotSellable))
        return Finish(RV::Outcome::Fail, "step %s: the sale of the keyboard was not refused as a part's (code %u)",
                      NameOf(Step::ClientRemoves), sale);
    UE_LOGI("pc-parts-drill: the client's cut and sale of the keyboard were refused");
    if (!SendRemovals(s)) return Finish(RV::Outcome::Invalid, "the client's removals were not sent");
    UE_LOGI("pc-parts-drill: client sent two destroys of the keyboard and pressed the remover on it");
    Acted(s);
}

void TickActing(coop::net::Session& s) {
    const Step step = static_cast<Step>(g_actStep);
    if (!g_acting) {
        g_acting = true;
        g_taken = false;
        g_driftSaid = false;
        Mark();
        if (step == Step::ClientResets) {
            // The settings screen's call: refused here and asked of the host.
            if (!L::CallResetParts(L::Instance()))
                return Finish(RV::Outcome::Invalid, "the client's reset did not run");
            UE_LOGI("pc-parts-drill: client reset the computer");
            return Acted(s);
        }
        if (step == Step::ClientRemoves) {
            if (!AskToolsOnKeyboard()) return Finish(RV::Outcome::Invalid, "the client's cut and sale were not asked");
            return;
        }
        g_act.Begin(step == Step::ClientThrows ? Act::Kind::Throw
                    : step == Step::HostResets ? Act::Kind::HoldClear : Act::Kind::Carry, kMouse);
        return;
    }
    if (step == Step::ClientRemoves) return TickToolAnswers(s);
    if (!g_resting) {
        Part mouse;
        const bool open = ArmNow() == Arm::Held && !g_taken && ReadPart(kMouse, mouse) &&
                          coop::prop_drive_stream::IsParked(mouse.actor);
        const Act::State st = g_act.Tick();
        void* const me = coop::players::Registry::Get().Local();
        if (ArmNow() == Arm::Held && !g_taken && mouse.actor && me && D::Grabbing(me) == mouse.actor) {
            g_taken = true;
            UE_LOGI("pc-parts-drill: the mouse came into the client's hand, its row %s", open ? "open" : "closed");
            if (!open) return Finish(RV::Outcome::Invalid, "the client: the mouse's row was closed when it took it");
        }
        if (step == Step::HostResets && !g_driftSaid && g_act.AtGrab()) {
            g_driftSaid = true;
            SayDrift();   // against the host's places, sent ahead of this step's Act
        }
        if (st == Act::State::Failed) return ActFailed(step);
        if (st != Act::State::Done) return Overdue("its act");
        if (step == Step::HostResets || ArmNow() == Arm::Held) return Acted(s);  // the mouse step keeps it
        g_resting = true;
        Mark();
        return;
    }
    if (!g_rest.Tick()) return Overdue("the rest after its act", RestMs());
    Part p;
    // In the rest arm a throw that goes nowhere, as one aimed down at the desk, leaves a rest to compare all the same.
    if (!ReadPart(kMouse, p) || (ArmNow() != Arm::Rest && Cm(p.at, g_act.From()) < kMovedCm))
        return Finish(RV::Outcome::Invalid, "the client's act did not move the mouse");
    UE_LOGI("pc-parts-drill: client moved the mouse %.0f cm", Cm(p.at, g_act.From()));
    Acted(s);
}

// The late arm: none of the five has drifted from where it stood when this peer's world was up. The part of `skipMask` is
// left out.
bool NoDrift(uint32_t skipMask, char* why, size_t n) {
    float worst = 0.f;
    for (int i = 0; i < kParts; ++i) {
        if (skipMask & Bit(i)) continue;
        Part p;
        if (!ReadPart(i, p)) {
            std::snprintf(why, n, "%ls is not there", L::PartComponent(i));
            return false;
        }
        const float off = Cm(p.at, g_upAt[i]);
        worst = std::fmax(worst, off);
        if (off <= kDriftCm) continue;
        std::snprintf(why, n, "%ls drifted %.1f cm in the %llu s after this peer's world was up", L::PartComponent(i), off,
                      static_cast<unsigned long long>(kDriftMs / 1000));
        return false;
    }
    UE_LOGI("pc-parts-drill: client drift over %llu s: %.2f cm at most", static_cast<unsigned long long>(kDriftMs / 1000), worst);
    return true;
}

// Whether a part's copy is still moved by a row, or by this peer as its author.
bool StreamedHere() {
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (ReadPart(i, p) && (coop::prop_drive_stream::IsParked(p.actor) || coop::prop_syncer::AuthorsActorHere(p.actor)))
            return true;
    }
    return false;
}

// The rest arm after a reset: the five, and no other prop, are held at rest by the lock.
bool FiveHeld(char* why, size_t n) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    const bool placed = me && E::TryGetActorLocation(me, at);
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) {
            std::snprintf(why, n, "%ls is not there", L::PartComponent(i));
            return false;
        }
        if (coop::copy_lock::HeldAtRest(p.actor)) continue;
        std::snprintf(why, n, "%ls is not held at rest by the lock (this player %.0f cm from it)", L::PartComponent(i),
                      placed ? Cm(at, p.at) : -1.f);
        return false;
    }
    const size_t held = coop::copy_lock::HeldAtRestCount();
    if (held == static_cast<size_t>(kParts)) return true;
    std::snprintf(why, n, "%zu props are held at rest, not the five parts alone", held);
    return false;
}

// The late and rest arms: each of the five is under an open row, in a hand or held at rest by the lock, and no other
// prop is held at rest. The part of `skipMask` is left out.
bool FiveCovered(uint32_t skipMask, char* why, size_t n) {
    size_t held = 0;
    for (int i = 0; i < kParts; ++i) {
        if (skipMask & Bit(i)) continue;
        Part p;
        if (!ReadPart(i, p)) {
            std::snprintf(why, n, "%ls is not there", L::PartComponent(i));
            return false;
        }
        if (coop::copy_lock::HeldAtRest(p.actor)) {
            ++held;
            continue;
        }
        if (coop::prop_drive_stream::IsParked(p.actor) || coop::prop_syncer::AuthorsActorHere(p.actor) ||
            coop::prop_drive_host::InAHand(p.actor))
            continue;
        std::snprintf(why, n, "%ls is under no row, in no hand and not held at rest by the lock", L::PartComponent(i));
        return false;
    }
    const size_t all = coop::copy_lock::HeldAtRestCount();
    if (all == held) return true;
    std::snprintf(why, n, "%zu props are held at rest, %zu of them parts of the computer", all, held);
    return false;
}

// The woken arm: the keyboard's copy is held at rest with no row.
bool KeyboardHeld() {
    Part p;
    return ReadPart(kKeyboard, p) && !coop::prop_drive_stream::IsParked(p.actor) && coop::copy_lock::HeldAtRest(p.actor);
}

// Says what was found, answers the host, and ends this peer's run at a no.
void Judged(coop::net::Session& s, Step step, bool same, const char* why) {
    UE_LOGI("pc-parts-drill: client judges %s: %s (%llu contact renewals so far)", NameOf(step), why,
            static_cast<unsigned long long>(ue_wrap::engine::ContactRenewals()));
    ForgetView();
    SendWord(s, Word::Judged, (g_judgeStep << 1) | (same ? 1u : 0u));
    g_judgeStep = 0;
    if (!same)
        Finish(RV::Outcome::Fail, "step %s: %s", NameOf(step), why);
}

// The gone arm, after the join: the speaker the host ended is not here and the other four are the host's elements.
bool GoneBeforeHere(char* why, size_t n) {
    if (!PartEnded(kSpeaker)) {
        std::snprintf(why, n, "the speaker the host ended is still here");
        return false;
    }
    for (int i = 0; i < kParts; ++i) {
        if (i == kSpeaker) continue;
        Part p;
        if (!ReadPart(i, p)) {
            std::snprintf(why, n, "%ls is not there", L::PartComponent(i));
            return false;
        }
        if (p.eid != coop::element::kInvalidId && p.eid == ViewEid(i)) continue;
        std::snprintf(why, n, "%ls: eid %u (host %u)", L::PartComponent(i), p.eid, ViewEid(i));
        return false;
    }
    std::snprintf(why, n, "the speaker is gone and the other four are the host's");
    return true;
}

// The mouse the host ended with this peer there, and the speaker still.
bool GoneNowHere(char* why, size_t n) {
    const bool speaker = PartEnded(kSpeaker), mouse = PartEnded(kMouse);
    std::snprintf(why, n, "the speaker is %s and the mouse is %s", speaker ? "gone" : "still here",
                  mouse ? "gone" : "still here");
    return speaker && mouse;
}

// The keyboard out of the bin: the host's element, a loose prop under the key the host gave it.
bool OutOfBinHere(char* why, size_t n) {
    void* const actor = coop::element::LivePropActor(ViewEid(kKeyboard));
    if (!actor) {
        std::snprintf(why, n, "the prop out of the bin (eid %u) is not here", ViewEid(kKeyboard));
        return false;
    }
    if (E::IsChildActor(actor)) {
        std::snprintf(why, n, "the prop out of the bin (eid %u) is a child actor here", ViewEid(kKeyboard));
        return false;
    }
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    if (coop::named_child::IsNamedKey(key) || AnyKeyTag(key) != ViewKey(kKeyboard)) {
        std::snprintf(why, n, "the prop out of the bin holds key '%ls' (hash %06x, host %06x)", key.c_str(), AnyKeyTag(key),
                      ViewKey(kKeyboard));
        return false;
    }
    if (!PartEnded(kKeyboard)) {
        std::snprintf(why, n, "the computer's keyboard is still here beside the prop out of the bin");
        return false;
    }
    std::snprintf(why, n, "the prop out of the bin is the host's, under key '%ls', and the computer's keyboard is gone",
                  key.c_str());
    return true;
}

// The host's destroy and its spawn row go ahead of the judge word on one ordered lane, so each is judged at the word. The
// first waits for the join's sweep, which is what ends a part no row named.
void TickJudgingGone(coop::net::Session& s) {
    const Step step = static_cast<Step>(g_judgeStep);
    if (step == Step::GoneBefore && !coop::join_membership_sweep::HasLoadTailQuiesced()) return Overdue("the join's sweep");
    char why[240];
    const bool same = step == Step::GoneBefore ? GoneBeforeHere(why, sizeof(why))
                      : step == Step::GoneNow  ? GoneNowHere(why, sizeof(why))
                                               : OutOfBinHere(why, sizeof(why));
    Judged(s, step, same, why);
}

void TickJudging(coop::net::Session& s) {
    if (ArmNow() == Arm::Gone) return TickJudgingGone(s);
    const Step step = static_cast<Step>(g_judgeStep);
    if (step == Step::Late && g_upRead != Bit(kParts) - 1)
        return Finish(RV::Outcome::Invalid, "the client: the five did not all read when its world was up");
    if (step == Step::Late && ::GetTickCount64() - g_upMs < kDriftMs) return Mark();  // the span the drift is measured over
    // The host sends its view with all five there, so a part missing here once the join's sweep has run was taken wrongly.
    for (int i = 0; coop::join_membership_sweep::HasLoadTailQuiesced() && i < kParts; ++i) {
        if (!PartEnded(i)) continue;
        char gone[120];
        std::snprintf(gone, sizeof(gone), "%ls is gone here and the host has it", L::PartComponent(i));
        return Judged(s, step, false, gone);
    }
    if (!g_rest.Tick()) return Overdue("the rest of its copies", RestMs());
    // A part can stand still and awake for minutes, home after a reset too, and its row stays open as long: the lock is
    // asked for at rest where the host's rows had closed, whose Ends may still be on their way here.
    const bool home = ArmNow() == Arm::Rest && step == Step::ClientResets && g_rowsClosed;
    if (home && StreamedHere()) return Overdue("the close of the rows of its five");
    if (ArmNow() == Arm::Woken && step == Step::Measure && !KeyboardHeld())
        return Overdue("its keyboard held at rest with no row");
    if (step == Step::Measure || step == Step::Late) SayMeasure("client");
    const bool miss = step == Step::Late && MissRed();
    char why[240];
    bool same = SameAsView(miss ? Bit(kSpeaker) : 0u, why, sizeof(why));
    if (same && SpeakerCount() != ViewSpeakers()) {
        std::snprintf(why, sizeof(why), "%u speakers here, %u on the host", SpeakerCount(), ViewSpeakers());
        same = false;
    }
    if (same && miss) {   // the speaker this joiner never named: its row was refused
        Part p;
        const bool refused = ReadPart(kSpeaker, p) && KeyTag(p.key) == 0 &&
                             !coop::element::Registry::Get().Get(ViewEid(kSpeaker));
        if (!refused) {
            std::snprintf(why, sizeof(why), "the host's row for the speaker was not refused");
            same = false;
        }
    }
    if (same && step == Step::Late) same = NoDrift(miss ? Bit(kSpeaker) : 0u, why, sizeof(why));
    if (same && (step == Step::Late || ArmNow() == Arm::Rest)) same = FiveCovered(miss ? Bit(kSpeaker) : 0u, why, sizeof(why));
    if (same && home) same = FiveHeld(why, sizeof(why));
    if (same && step == Step::HostResets) {
        void* const me = coop::players::Registry::Get().Local();
        Part p;
        if (!me || !ReadPart(kMouse, p) || D::Grabbing(me) != p.actor) {
            std::snprintf(why, sizeof(why), "the mouse left the client's hand");
            same = false;
        }
    }
    Judged(s, step, same, why);
}

}  // namespace

void Tick(coop::net::Session& s) {
    if (!g_ready) {
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            !coop::players::Registry::Get().Local())
            return;
        g_ready = true;
        g_upMs = ::GetTickCount64();
        g_upRead = 0;
        for (int i = 0; i < kParts; ++i) {
            Part p;
            if (!ReadPart(i, p)) continue;
            g_upAt[i] = p.at;
            g_upRead |= Bit(i);
        }
        SendWord(s, Word::Ready, 0);
        return;
    }
    if (ArmNow() == Arm::Resets) WatchStack();
    if (ArmNow() == Arm::Rest) WatchWakes();
    if (g_actStep) return TickActing(s);
    if (g_judgeStep) return TickJudging(s);
    if (g_leave) {
        g_leave = false;
        UE_LOGI("pc-parts-drill: client leaves its session with the mouse in its hand");
        // The menu's own leave, posted as coop/player/run_end_travel posts it: never inside this tick.
        ue_wrap::game_thread::Post([session = &s] {
            if (session->running())
                coop::net_pump::FleeAfterGameTravel(*session, "pc parts drill: the client leaves");
        });
    }
}

void OnWord(uint32_t word, uint32_t arg) {
    if (word == static_cast<uint32_t>(Word::Act)) {
        g_actStep = arg;
    } else if (word == static_cast<uint32_t>(Word::Judge)) {
        g_judgeStep = arg & (kRowsClosedBit - 1);
        g_rowsClosed = (arg & kRowsClosedBit) != 0;
        Mark();
    } else if (word == static_cast<uint32_t>(Word::Leave)) {
        g_leave = true;
    } else {
        TakeView(word, arg);
    }
}

void Reset() {
    g_act.Reset();
    ForgetView();
    g_ready = g_acting = g_resting = g_leave = false;
    g_actStep = g_judgeStep = 0;
    g_upMs = 0;
    g_upRead = 0;
}

}  // namespace coop::dev::pc_parts_drill::detail::client
