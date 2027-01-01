// coop/dev/content_proof.cpp -- see coop/dev/content_proof.h. The arm, the verdict, the markers, the observed events and the tick.
//
// Every verdict is decided by an event: a lane event or a claim-table change as an observer saw it, or a marker a peer sent behind
// them (one ordered stream). A bound says only INVALID, and a verdict is said where it is decided with nothing after it.

#include "coop/dev/content_proof.h"

#include "content_proof_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/session.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/kinds/whiteboard.h"
#include "coop/object_content/kinds/paper_drawable.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/player/slot_count.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::content_proof::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace DO = coop::device_occupancy;
namespace OCD = coop::object_content::dev;
namespace WBK = coop::object_content::whiteboard;
namespace PD = coop::object_content::paper_drawable;

namespace {

constexpr uint8_t kApplyRaw = 200;   // an internal event: a picture landed here (crc = its bytes); the readback follows
constexpr size_t kMaxItems = 2048;

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_isHost = false, g_overflowed = false;
uint32_t g_markBase = 0, g_markDone = 0;
std::vector<Ev> g_items;
size_t g_next = 0;

struct Pending {
    Ev why;
    int frames;
    int waited = 0;   // frames spent waiting for the board to stand here
};
std::vector<Pending> g_reads;

uint8_t Me() { return g_isHost ? 0 : coop::players::Registry::Get().LocalPeerId(); }

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

uint32_t Pack(uint8_t code, uint8_t who, int k, uint32_t aux, uint32_t rev) {
    return (static_cast<uint32_t>(code) << 24) | ((static_cast<uint32_t>(who) & 0xFu) << 20) | ((rev & 0xFFFu) << 8) |
           ((aux & 0xFu) << 4) | static_cast<uint32_t>(k < 0 ? 15 : (k & 0xF));
}

int RawWords(uint8_t code) {
    if (code == CmdBoard || code == PNewPaper) return 2;
    return code == PApplied || code == PBytes || code == PCaptured ? 1 : 0;
}

void Push(const Ev& e) {
    if (g_ended) return;
    if (g_items.size() >= kMaxItems) {
        g_overflowed = true;
        return;
    }
    g_items.push_back(e);
}

// The content lane's events, as this peer saw them: only a board the drill knows.
void ObserveContent(const OCD::Event& e) {
    Ev ev;
    ev.k = e.key != 0 ? BoardOfKey(e.key) : -1;
    ev.slot = e.slot;
    ev.rev = e.rev;
    switch (e.what) {
    case OCD::Seen::Applied:
        if (ev.k < 0) return;
        ev.code = kApplyRaw;
        ev.crc = CrcOf(e.bytes, e.len);
        break;
    case OCD::Seen::Captured:
        if (ev.k < 0) return;
        ev.code = PCaptured;
        ev.crc = CrcOf(e.bytes, e.len);
        break;
    case OCD::Seen::SendEnded: ev.code = PSendEnded; ev.aux = e.arg; break;
    case OCD::Seen::Refused: ev.code = HRefused; ev.aux = e.arg; break;
    case OCD::Seen::Struck: ev.code = HStruck; ev.aux = e.arg; break;
    case OCD::Seen::Kicked: ev.code = HKicked; break;
    case OCD::Seen::StreamOut:
        ev.code = HStream;
        ev.crc = CrcOf(e.bytes, e.len);
        break;
    case OCD::Seen::Owed: ev.code = HOwed; break;
    case OCD::Seen::Drained: ev.code = HDrained; break;
    case OCD::Seen::JoinCut: ev.code = HJoinCut; break;
    case OCD::Seen::CopyEnded: ev.code = PCopyEnded; break;
    case OCD::Seen::RowHeld: ev.code = PRowHeld; break;
    case OCD::Seen::CopyHeld: ev.code = PCopyHeld; break;
    case OCD::Seen::NoInk: ev.code = PNoInk; break;
    case OCD::Seen::Unsent: ev.code = PUnsent; break;
    case OCD::Seen::PenGranted: ev.code = PGranted; break;
    case OCD::Seen::PenCancelled: ev.code = PCancelled; ev.aux = e.arg; break;
    case OCD::Seen::PenRan: ev.code = PRan; ev.aux = e.arg2 == 0xFF ? 15u : e.arg2; break;
    case OCD::Seen::PenForced: ev.code = PForced; ev.aux = e.arg; ev.rev = e.arg2; break;
    }
    if (ev.k < 0 && ev.code != HStruck && ev.code != HKicked && ev.code != HDrained && ev.code != HJoinCut &&
        ev.code != HOwed && ev.code != HStream && ev.code != HRefused)
        return;
    Push(ev);
}

// The claim table's changes, for a whiteboard key only.
void ObserveClaim(const DO::dev::Event& e) {
    // The claim keys of the leg's own object: a board's `wb_`, or a paper's `draw_`.
    coop::object_content::Key key = 0;
    if (PaperLeg() ? !PD::drill::ParseClaimKey(e.key.c_str(), key) : (e.key.compare(0, 3, L"wb_") != 0 || !WBK::drill::ParseClaimKey(e.key.c_str(), key)))
        return;
    Ev ev;
    ev.k = BoardOfKey(key);
    ev.slot = e.slot;
    ev.aux = e.slot == 0xFF ? 15u : e.slot;
    using S = DO::dev::Seen;
    switch (e.what) {
    case S::Granted: ev.code = CGranted; break;
    case S::Freed: ev.code = CFreed; break;
    case S::Refused: ev.code = CRefused; ev.aux = e.reason; break;
    case S::EndAsked: ev.code = CEndAsked; break;
    case S::CapFired: ev.code = CCapFired; break;
    case S::EndedByBound: ev.code = CBound; break;
    case S::MirroredHere: ev.code = PMirrored; break;
    case S::FreedHere: ev.code = PFreed; break;
    case S::EndedHere: ev.code = PEndedHere; break;
    case S::RefusedHere: ev.code = PRefusedHere; ev.aux = e.reason; break;
    default: return;
    }
    Push(ev);
}

// The next marker, decoded; false when none is whole yet. A word that was overwritten in the ring says INVALID.
bool NextMarker(Ev& out) {
    const uint32_t count = DM::Count(DM::Tag::kContent) - g_markBase;
    if (g_markDone >= count) return false;
    const uint32_t tok = DM::TokenAt(DM::Tag::kContent, g_markBase + g_markDone);
    if (tok == 0) {
        Invalid("a marker was read after the ring had moved past it");
        return false;
    }
    const uint8_t code = static_cast<uint8_t>(tok >> 24);
    const int raw = RawWords(code);
    if (g_markDone + 1 + static_cast<uint32_t>(raw) > count) return false;
    out = Ev{};
    out.code = code;
    out.who = static_cast<uint8_t>((tok >> 20) & 0xF);
    out.k = (tok & 0xF) == 15 ? -1 : static_cast<int>(tok & 0xF);
    out.aux = (tok >> 4) & 0xF;
    out.rev = (tok >> 8) & 0xFFF;
    if (raw == 2) {
        const uint32_t hi = DM::TokenAt(DM::Tag::kContent, g_markBase + g_markDone + 1);
        const uint32_t lo = DM::TokenAt(DM::Tag::kContent, g_markBase + g_markDone + 2);
        out.key = (static_cast<uint64_t>(hi) << 32) | lo;
    } else if (raw == 1) {
        out.crc = DM::TokenAt(DM::Tag::kContent, g_markBase + g_markDone + 1);
    }
    g_markDone += 1 + static_cast<uint32_t>(raw);
    return true;
}

void SayVerdict(RV::Outcome outcome, const std::string& text) {
    RV::Say(kTag, outcome, "%s", text.c_str());
    if (g_isHost && g_session)
        for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
            if (g_session->IsSlotWorldReady(slot)) SendCmd(*g_session, slot, CmdEnd, -1);
    g_ended = true;
}

}  // namespace

Leg CurrentLeg() {
    static const Leg leg = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::content_drill);
        return v == "board" ? Leg::Board : v == "claim" ? Leg::Claim : v == "cross" ? Leg::Cross
             : v == "claimjoin" ? Leg::ClaimJoin : v == "handoff" ? Leg::Handoff : v == "cap" ? Leg::Cap
             : v == "share" ? Leg::Share : v == "hostile_wb" ? Leg::Hostile : v == "paper_draw" ? Leg::PaperDraw
             : v == "paper_host" ? Leg::PaperHost : v == "paper_join" ? Leg::PaperJoin : v == "paper_join_open" ? Leg::PaperJoinOpen
             : v == "paper_forced" ? Leg::PaperForced : v == "paper_stale" ? Leg::PaperStale : v == "paper_new" ? Leg::PaperNew : Leg::Off;
    }();
    return leg;
}

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::content_hostile);
        return v == "nonholder" ? Arm::NonHolder : v == "ihdr" ? Arm::Ihdr : v == "interlace" ? Arm::Interlace
             : v == "trailing" ? Arm::Trailing : v == "ancillary" ? Arm::Ancillary : v == "grammar" ? Arm::Grammar
             : v == "secondboard" ? Arm::SecondBoard : v == "decode" ? Arm::Decode : v == "revoked" ? Arm::Revoked
             : v == "reach" ? Arm::Reach : Arm::Off;
    }();
    return arm;
}

bool On() { return CurrentLeg() != Leg::Off; }
bool IsHost() { return g_isHost; }

int ClientsNeeded() {
    switch (CurrentLeg()) {
    case Leg::Board: case Leg::Cross: case Leg::Handoff: case Leg::Share: case Leg::PaperDraw: case Leg::PaperStale: case Leg::PaperNew: return 2;
    case Leg::ClaimJoin: case Leg::PaperJoin: case Leg::PaperJoinOpen: return 0;
    default: return 1;
    }
}

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[CONTENT-DRILL] [%c] %s", g_isHost ? 'H' : 'C', text.c_str());
}

void Pass(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    SayVerdict(RV::Outcome::Pass, text);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    SayVerdict(RV::Outcome::Fail, text);
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    if (g_isHost) return SayVerdict(RV::Outcome::Invalid, text);
    // A client only says it cannot go on; the host ends the run on that word.
    RV::Say(kTag, RV::Outcome::Invalid, "%s", text.c_str());
    if (g_session) {
        Ev e;
        e.code = PInvalid;
        Report(*g_session, e);
    }
    g_ended = true;
}

bool Ended() { return g_ended; }
void StopNow() { g_ended = true; }
uint64_t Now() { return ::GetTickCount64(); }

void Emit(const Ev& e) { Push(e); }

bool SendCmd(coop::net::Session& s, int toSlot, Code c, int k, uint32_t aux) {
    return DM::SendToSlot(s, toSlot, DM::Tag::kContent, Pack(c, 0, k, aux, 0));
}

bool SendKey(coop::net::Session& s, int toSlot, int k, Key key) {
    return DM::SendToSlot(s, toSlot, DM::Tag::kContent, Pack(CmdBoard, 0, k, 0, 0)) &&
           DM::SendToSlot(s, toSlot, DM::Tag::kContent, static_cast<uint32_t>(key >> 32)) &&
           DM::SendToSlot(s, toSlot, DM::Tag::kContent, static_cast<uint32_t>(key & 0xFFFFFFFFu));
}

bool Report(coop::net::Session& s, const Ev& e) {
    bool ok = DM::Send(s, DM::Tag::kContent, Pack(e.code, Me(), e.k, e.aux, e.rev));
    if (RawWords(e.code) == 2)
        ok = DM::Send(s, DM::Tag::kContent, static_cast<uint32_t>(e.key >> 32)) &&
             DM::Send(s, DM::Tag::kContent, static_cast<uint32_t>(e.key & 0xFFFFFFFFu)) && ok;
    if (RawWords(e.code) == 1) ok = DM::Send(s, DM::Tag::kContent, e.crc) && ok;
    return ok;
}

void ScheduleRead(const Ev& why) { g_reads.push_back(Pending{why, kSettleFrames}); }

void HostJudge(coop::net::Session& s, const Ev& e) {
    if (e.code == PInvalid) return Invalid("client %u said INVALID: see its [CONTENT-DRILL] line", static_cast<unsigned>(e.who));
    if (PrepEvent(e) || !Running()) return;
    if (CurrentLeg() == Leg::Hostile) HostileJudge(s, e);
    else HostLegJudge(s, e);
}

void NewLife() {
    g_ended = false;
    g_overflowed = false;
    g_items.clear();
    g_next = 0;
    g_reads.clear();
    g_markBase = DM::Count(DM::Tag::kContent);
    g_markDone = 0;
    ClearSteps();
}

namespace {

// The reads whose settle is over: each answers as the judge's event (the host) or a report (a client).
void ReadsTick(coop::net::Session& s) {
    for (size_t i = 0; i < g_reads.size();) {
        if (--g_reads[i].frames > 0) {
            ++i;
            continue;
        }
        Ev ev = g_reads[i].why;
        if (!SurfaceOfBoard(ev.k)) {   // its picture came before its board: the read waits for the birth
            if (g_reads[i].waited < kBirthWaitFrames) {
                g_reads[i].frames = kSettleFrames;
                g_reads[i].waited += kSettleFrames;
                ++i;
                continue;
            }
            return Invalid("board %d did not stand here %d frames after its picture landed", ev.k, kBirthWaitFrames);
        }
        g_reads.erase(g_reads.begin() + static_cast<std::ptrdiff_t>(i));
        std::vector<uint8_t> png;
        if (!Readback(ev.k, png)) return Invalid("board %d did not read back", ev.k);
        ev.crc = CrcOf(png.data(), png.size());
        ev.who = Me();
        if (g_isHost) HostJudge(s, ev);
        else Report(s, ev);
        if (g_ended) return;
    }
}

void DrainItems(coop::net::Session& s) {
    while (g_next < g_items.size() && !g_ended) {
        Ev ev = g_items[g_next++];
        ev.who = Me();
        if (ev.code == kApplyRaw) {
            // A picture landed: its bytes now, its board's CRC after the settle.
            Ev bytes = ev;
            bytes.code = PBytes;
            if (!g_isHost) Report(s, bytes);
            if (g_isHost) {
                Ev landed = ev;
                landed.code = HLanded;
                HostJudge(s, landed);
                if (g_ended) return;
            }
            ev.code = g_isHost ? HApplied : PApplied;
            ev.crc = 0;
            ScheduleRead(ev);
            continue;
        }
        if (g_isHost) HostJudge(s, ev);
        else ClientOwnEvent(s, ev);
    }
    if (g_next >= g_items.size()) {
        g_items.clear();
        g_next = 0;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    g_isHost = coop::roster::LocalIsHost();
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kContent);
        OCD::SetObserver(&ObserveContent);
        DO::dev::SetObserver(&ObserveClaim);
    }
    // Armed on every tick, not once at the first: the first tick can run before the session makes this peer the host
    // (the world loads before `rig: READY hosting`), so a one-shot arm missed the share leg's Save observer. A pointer store.
    if (g_isHost) ShareArm();
    if (g_ended) return;
    if (g_overflowed) return Invalid("the lane's events outran the drill's queue");
    RunSteps();
    DrainItems(*session);
    if (!g_ended) ReadsTick(*session);
    if (g_ended) return;
    if (g_isHost) {
        Ev m;
        while (!g_ended && NextMarker(m)) HostJudge(*session, m);
        if (!g_ended) HostTick(*session);
    } else {
        Ev m;
        while (!g_ended && NextMarker(m)) ClientCommand(*session, m);
        if (!g_ended) ClientTick(*session);
    }
}

}  // namespace coop::dev::content_proof::detail

namespace coop::dev::content_proof {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    if (!detail::On()) return;
    if (detail::IsHost()) detail::HostOnDisconnect();
    else detail::ClientOnDisconnect();
    detail::NewLife();
}

}  // namespace coop::dev::content_proof
