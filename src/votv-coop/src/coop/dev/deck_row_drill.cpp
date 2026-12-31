// coop/dev/deck_row_drill.cpp -- see coop/dev/deck_row_drill.h.

#include "coop/dev/deck_row_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/deck_play_sync.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/desk_press.h"
#include "ue_wrap/desk/saved_signals.h"
#include "ue_wrap/desk/signal_dynamic.h"

#include <windows.h>

#include <cstdint>

namespace coop::dev::deck_row_drill {
namespace {

namespace CD = ue_wrap::console_desk;
namespace DM = coop::dev::drill_marker;
namespace DP = coop::deck_play_sync;
namespace RV = coop::rig_verdict;
namespace SD = ue_wrap::signal_dynamic;
namespace SS = ue_wrap::saved_signals;

constexpr uint64_t kBoundMs = 60000;   // a step that ends on no event is INVALID after this
constexpr float kRowX = 921000.f;      // no sky signal lies here: the drill's row is known by its place
constexpr float kRowY = 923000.f;
enum Word : uint32_t { kReady = 1, kSounded, kSilent, kRowFirst };   // the client's; the host's marker is the play's generation

enum class St { Start, Playing, Answer, Done };
St g_st = St::Start;
uint64_t g_at = 0;
uint32_t g_markBase = 0;
uint32_t g_gen = 0;       // HOST: the last play sent before the drill's. CLIENT: the drill's play
bool g_enabled = false;

uint64_t Now() { return ::GetTickCount64(); }
uint32_t Markers() { return DM::Count(DM::Tag::kDeckRow) - g_markBase; }

void Go(St s) {
    g_st = s;
    g_at = Now();
}

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::deck_row_drill);
    return on;
}

// The drill's row in this peer's list, -1 for none.
int32_t RowIndex() {
    for (int32_t i = SS::Count() - 1; i >= 0; --i) {
        SD::Row r;
        if (SS::ReadRow(i, r) && r.locX == kRowX && r.locY == kRowY) return i;
    }
    return -1;
}

bool DeckOn() {
    CD::Scalars sc;
    return CD::EnsureResolved() && CD::Instance() && CD::ReadScalars(sc) && sc.activePlay;
}

void Verdict(RV::Outcome o, const char* why) {
    if (coop::roster::LocalIsHost())
        if (const int32_t at = RowIndex(); at >= 0) {   // the list goes back to what it was, on every peer
            CD::CallDeckStopSound();
            SS::DeleteSignal(at);
        }
    RV::Say("deck_row", o, "%s", why);
    Go(St::Done);
}

void Late(const char* why) {
    if (Now() - g_at > kBoundMs) Verdict(RV::Outcome::Invalid, why);
}

// A row the game's own append takes: any ordinary signal, wholly decoded.
bool SaveRow() {
    SD::Row row;
    if (!SS::FirstOrdinarySignalName(row.signal)) return false;
    row.name = row.id = L"deck row drill";
    row.level = 2;
    row.size = row.decoded = 10.f;
    row.locX = kRowX;
    row.locY = kRowY;
    row.date = 1;   // a row on the wire must not stand at the epoch
    row.hasData = true;
    return SS::ApplySaveSignal(row).result == ue_wrap::RowApplyResult::Applied;
}

void HostTick(coop::net::Session& s) {
    switch (g_st) {
    case St::Start: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) {
            g_at = Now();
            return;
        }
        if (Markers() < 1 || DM::Last(DM::Tag::kDeckRow) != kReady || !DeckOn()) return Late("a deck is off or the client is not ready");
        if (RowIndex() >= 0) return Verdict(RV::Outcome::Invalid, "the save holds the row of an earlier run");
        g_gen = DP::dev::Read().sentGen;
        if (!SaveRow()) return Verdict(RV::Outcome::Invalid, "the game did not take the drill's row");
        if (!ue_wrap::desk_press::SelectRow(CD::Instance(), RowIndex()) || !CD::CallDeckPlaySignal()) return Verdict(RV::Outcome::Invalid, "the deck's play did not run");
        Go(St::Playing);
        return;
    }
    case St::Playing: {
        const uint32_t sent = DP::dev::Read().sentGen;
        if (sent == g_gen) return Late("the host's own deck did not sound");
        DM::Send(s, DM::Tag::kDeckRow, sent);
        UE_LOGI("[DECK-ROW] the host saved a row and played it, gen %u", sent);
        Go(St::Answer);
        return;
    }
    case St::Answer:
        if (Markers() < 2) return Late("the client did not answer");
        switch (DM::Last(DM::Tag::kDeckRow)) {
        case kSounded: return Verdict(RV::Outcome::Pass, "the client's deck sounded once the row was there");
        case kSilent: return Verdict(RV::Outcome::Fail, "the row is there and the client's deck stayed silent");
        default: return Verdict(RV::Outcome::Invalid, "the client had the row before the play: run it again");
        }
    default:
        return;
    }
}

void ClientTick(coop::net::Session& s) {
    switch (g_st) {
    case St::Start:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            !DeckOn() || SS::Count() < 0)
            return;
        DM::Send(s, DM::Tag::kDeckRow, kReady);
        Go(St::Playing);
        return;
    case St::Playing:
        if (Markers() < 1) return;   // the host's bound covers a play that never comes
        g_gen = DM::Last(DM::Tag::kDeckRow);
        if (DP::dev::Read().earlyGen != g_gen) {
            DM::Send(s, DM::Tag::kDeckRow, kRowFirst);
            return Go(St::Done);
        }
        UE_LOGI("[DECK-ROW] the client got play gen %u ahead of its row", g_gen);
        Go(St::Answer);
        return;
    case St::Answer: {
        if (RowIndex() < 0) return Late("the row never reached the client");
        // The append that brought the row applied the held play in the same call (deck_play_sync::OnSignalAppended).
        const bool sounded = DP::dev::Read().soundedGen == g_gen;
        UE_LOGI("[DECK-ROW] the row is here; the client's deck %s", sounded ? "sounded" : "stayed silent");
        DM::Send(s, DM::Tag::kDeckRow, sounded ? kSounded : kSilent);
        Go(St::Done);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kDeckRow);
        g_at = Now();
    }
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!On()) return;
    g_enabled = false;
    g_st = St::Start;
    g_gen = 0;
}

}  // namespace coop::dev::deck_row_drill
