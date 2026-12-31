// coop/dev/ask_stuck_drill_again.cpp -- the ask-stuck drill's arms of many sessions: does a later hosted world in the
// same processes leave a guest's takes unanswered by itself? In the first session the guest takes one crowbar and the
// host leaves to the menu. `again`: that process hosts its save once more, and the guest, thrown to the menu, dials it
// and takes two. `swap`: the processes change places; the guest's one starts a New Game and hosts it, the other dials
// it, takes two and holds a filled box. `turns`: `swap`, then the second host leaves, the first hosts a New Game, the
// other takes two and leaves while the host counts its rows. The process that hosts the second session says every latch
// of the guest's slot at three points and names what differs. Both peers' steps live here, past a session's end.
// `again` also saves three signals before the first host leaves, and says what the signal lane sent as new after the
// load: a judge of nothing.

#include "ask_stuck_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/interactables/signal_sync.h"
#include "coop/net/session.h"
#include "coop/props/container_act_host.h"
#include "coop/props/container_act_state.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_hold.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/world_lineage.h"
#include "coop/session/host_start.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/session_manager.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/saved_signals.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/game_mode.h"

#include <cstdio>
#include <string>

namespace coop::dev::ask_stuck_drill::detail {

namespace {

namespace PAH = coop::prop_act_host;
namespace WI  = ue_wrap::world_identity;
namespace E   = ue_wrap::engine;

constexpr int kTakes = 2;                // the crowbars taken in a later session
constexpr uint64_t kLoadEveryMs = 1500;  // how often the load is asked while the game cannot yet take it
constexpr uint64_t kDialEveryMs = 5000;  // how often the guest dials a host that may not listen yet
constexpr uint64_t kScanEveryMs = 500;   // how often a copy with no id is looked for among the tracked keys

int g_session = 1;   // the session this process is in, or heading for

bool Places() { return ChangesPlaces(CurrentArm()); }
int LastSession() { return CurrentArm() == Arm::Turns ? 3 : 2; }
bool HostsSession(int n) { return Places() ? (n % 2 == 1) == FirstHost() : FirstHost(); }
bool HoldsBox(int n) { return Places() && n == 2; }   // one take past the crowbars holds the filled box
int TakesOf(int n) { return n == 1 ? 1 : kTakes + (HoldsBox(n) ? 1 : 0); }
int CrowbarsOf(int n) { return n == 1 ? 1 : CurrentArm() == Arm::Again ? kProps : kTakes; }
int SlotOfTake(int n, int index) { return HoldsBox(n) && index > kTakes ? kBoxIndex : index; }

// This process's role and every latch of the guest's slot that could hold an ask back in the next session.
struct Latches {
    bool host = false, worldReady = false, slot0Ready = false, reservation = false, gateClear = false, snapshot = false,
         containerHold = false;
    uint32_t reservedEid = 0;
    size_t asks = 0, containerAsks = 0;
};

Latches ReadLatches(coop::net::Session& session) {
    namespace CH = coop::props::container_act_host;
    Latches l;
    l.host = session.role() == coop::net::Role::Host;
    l.worldReady = session.IsSlotWorldReady(kGuestSlot);
    l.slot0Ready = session.IsSlotWorldReady(0);
    l.reservation = coop::prop_hold::HoldsReservation(kGuestSlot);
    l.reservedEid = coop::prop_hold::ReservedEid(kGuestSlot);
    l.gateClear = session.SlotBacklogClear(kGuestSlot);
    l.asks = PAH::QueuedOf(kGuestSlot);
    l.snapshot = coop::prop_snapshot::HasSnapshotFor(kGuestSlot);
    l.containerAsks = CH::dev::QueuedOf(static_cast<uint8_t>(kGuestSlot));
    l.containerHold = coop::props::container_act_state::Live().SlotHolds(static_cast<uint8_t>(kGuestSlot));
    return l;
}

void SayLatches(const char* when, const Latches& l) {
    Fact("latches %s: role=%s worldready=%d slot0worldready=%d reservation=%d eid=%u gateclear=%d askqueue=%zu "
         "snapshot=%d containerqueue=%zu containerhold=%d",
         when, l.host ? "host" : "guest", l.worldReady ? 1 : 0, l.slot0Ready ? 1 : 0, l.reservation ? 1 : 0,
         l.reservedEid, l.gateClear ? 1 : 0, l.asks, l.snapshot ? 1 : 0, l.containerAsks, l.containerHold ? 1 : 0);
}

// The role is not compared: an arm that changes places changes it by design.
void SayDiffer(const Latches& first, const Latches& now) {
    std::string names;
    const auto add = [&names](bool differs, const char* name) {
        if (!differs) return;
        if (!names.empty()) names += ",";
        names += name;
    };
    add(first.worldReady != now.worldReady, "worldready");
    add(first.slot0Ready != now.slot0Ready, "slot0worldready");
    add(first.reservation != now.reservation, "reservation");
    add(first.reservedEid != now.reservedEid, "eid");
    add(first.gateClear != now.gateClear, "gateclear");
    add(first.asks != now.asks, "askqueue");
    add(first.snapshot != now.snapshot, "snapshot");
    add(first.containerAsks != now.containerAsks, "containerqueue");
    add(first.containerHold != now.containerHold, "containerhold");
    Fact("latches differ: %s", names.empty() ? "none" : names.c_str());
}

// ---- the host's steps ----
enum class Host {
    Fresh, Setup, Publish, Baseline, BaselineGone, Menu, Loading, Loaded, Starting, Setup2, Publish2, Asking,
    Alone,   // `turns`, the last session: the guest is told to leave, and the rows are counted once it has
    Left,    // this process hosts no further session yet
};

Host g_host = Host::Fresh;
uint64_t g_since = 0;                       // the step's start, for its bound
ue_wrap::CachedObjRef g_prop[kProps + 1];   // [0] is the box
uint32_t g_eid[kProps + 1] = {};
bool g_filled = false;                      // the box has its disc
std::wstring g_slot;                        // the save `again` served in the first session
bool g_tornDown = false;                    // the session this process is to host after has ended
bool g_saidAfter = false;
uint64_t g_nextLoadMs = 0;
Latches g_first;
char g_letters[kTakes + 2] = {};            // the ends this session's guest reported
uint32_t g_theirRefusals = 0;               // the mirrors the guest's registry has refused
size_t g_rowsWithGuest = 0;
bool g_guestGone = false;
uint64_t g_appendsBeforeLoad = 0;           // the signal lane's appends before `again` loaded its save

// The host's library holds signals when its save is loaded again. A row or a save that fails is said, not judged.
void SaveWithSignals() {
    constexpr int kSignals = 3;
    int made = 0;
    for (int i = 1; i <= kSignals; ++i) {
        const char* const why = MakeSignal(i);
        if (why) Fact("host: E8 signal %d was not made: %s", i, why);
        else ++made;
    }
    const bool saved = SaveHostWorld();
    Fact("host: E8 %d signals made, the game's save %s", made, saved ? "called" : "not called");
}

void SayLibrary() {
    Fact("host: E8 saved signals here %d, sent as new since the load %llu", ue_wrap::saved_signals::Count(),
         static_cast<unsigned long long>(coop::signal_sync::AppendsSent() - g_appendsBeforeLoad));
}

void Go(Host next) {
    g_host = next;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

uint32_t Refusals() { return coop::element::Registry::Get().RefusedMirrors(); }

// The host leaves its session for the menu; what it does next waits for the session's end.
void LeaveAsHost(coop::net::Session& session, const char* why) {
    g_tornDown = false;
    Go(Host::Menu);
    coop::net_pump::LeaveToMainMenu(session, why);
}

// Puts crowbars 1..count in front of the guest. False when one could not be put.
bool PutCrowbars(const ue_wrap::FVector& me, const ue_wrap::FVector& guest, int count) {
    for (int i = 1; i <= count; ++i) {
        g_prop[i].Set(SpawnCrowbar(me, guest, i));
        if (!g_prop[i].Get()) return false;
    }
    return true;
}

// Sends the key and id of crowbars 1..count once each has an id, the box's when there is one, and the word that starts
// the guest. False while a crowbar has no id.
bool PublishCrowbars(int count, uint32_t box = 0) {
    for (int i = 1; i <= count; ++i) {
        g_eid[i] = EidOf(g_prop[i].Get());
        if (!g_eid[i]) return false;
    }
    if (box) {
        SendPair(Word::KeyLow, kBoxIndex, KeyHashOf(g_prop[kBoxIndex].Get()));
        SendPair(Word::PropLow, kBoxIndex, box);
    }
    for (int i = 1; i <= count; ++i) {
        SendPair(Word::KeyLow, i, KeyHashOf(g_prop[i].Get()));
        SendPair(Word::PropLow, i, g_eid[i]);
    }
    Send(Word::Prepare);
    return true;
}

// Every ask of this session has ended. `again` and `swap` are judged on the letters. `turns` says a FAIL at once, on a
// letter or a refused mirror, and else goes on: to its third session, or to the host alone.
void AllAsked(coop::net::Session& session) {
    bool granted = true;
    for (int i = 0; i < TakesOf(g_session); ++i)
        if (g_letters[i] != Letter(End::Granted)) granted = false;
    char text[200];
    std::snprintf(text, sizeof(text), "asks=%s waits notready=%u reservation=%u contents=%u nobody=%u heldkey=%u "
                  "feedback=%u", g_letters, PAH::WaitsOf(kGuestSlot, PAH::WaitCause::NotReady),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::Reservation),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::Contents),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::NoBody),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::HeldKey),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::Feedback));
    const uint32_t mine = Refusals();
    Fact("%s: session %d %s refused mirrors: host %u, guest %u", ArmName(CurrentArm()), g_session, text, mine,
         g_theirRefusals);
    if (CurrentArm() == Arm::Again) SayLibrary();
    if (CurrentArm() != Arm::Turns) return Verdict(granted, text);
    if (!granted || mine + g_theirRefusals) {
        std::snprintf(text, sizeof(text), "asks=%s in session %d, refused mirrors=%u", g_letters, g_session,
                      mine + g_theirRefusals);
        return Verdict(false, text);
    }
    if (g_session < LastSession()) {
        Fact("host: leaving to the menu, for the first host's process to host");
        return LeaveAsHost(session, "ask-stuck drill: the second session's host leaves");
    }
    g_rowsWithGuest = LocalRows();
    g_guestGone = false;
    Send(Word::Leave);
    Go(Host::Alone);
}

void HostWords(coop::net::Session& session) {
    Word w{};
    uint32_t a = 0;
    while (!Over() && NextWord(w, a)) {
        if (w == Word::Missed) {
            Invalid(static_cast<Miss>(a));
        } else if (w == Word::Baseline && g_host == Host::Baseline) {
            if (static_cast<End>(a) != End::Granted) Invalid(Miss::Baseline);
            else Go(Host::BaselineGone);
        } else if (w == Word::StandsAsk && g_host == Host::Asking && a <= kProps) {
            Send(Word::Stands, (a << 8) | (g_prop[a].Get() ? 1u : 0u));
        } else if (w == Word::Refusals) {
            g_theirRefusals = a;
        } else if (w == Word::AskEnd && g_host == Host::Asking) {
            const int index = static_cast<int>(a >> 20);
            if (index < 1 || index > TakesOf(g_session)) continue;
            const char letter = Letter(static_cast<End>((a >> 16) & 0xFu));
            g_letters[index - 1] = letter;
            g_since = Now();
            Fact("host: session %d ask %d -> %c after %u ms, queued %zu, answers sent %u", g_session, index, letter,
                 a & 0xFFFFu, PAH::QueuedOf(kGuestSlot), PAH::AnsweredTotal(kGuestSlot));
            bool all = true;
            for (int i = 0; i < TakesOf(g_session); ++i) all = all && g_letters[i] != 0;
            if (all) AllAsked(session);
        }
    }
}

// ---- the guest's steps ----
enum class Guest { Words, Bind, Asking, Standing, Done };

Guest g_guest = Guest::Words;
uint64_t g_guestSince = 0;
uint32_t g_guestEid[kProps + 1] = {};
uint32_t g_keyHash[kProps + 1] = {};
ue_wrap::CachedObjRef g_unbound[kProps + 1];   // a copy that stands by its key with no element id
int g_index = 0;                               // the take under way
char g_own[kTakes + 2] = {};                   // this process's ends as the second session's guest
uint64_t g_nextScanMs = 0, g_nextDialMs = 0, g_dialingSinceMs = 0;
int g_dials = 0;

void GuestGo(Guest next) {
    g_guest = next;
    g_guestSince = Now();
}

bool GuestLate(uint64_t bound = kBoundMs) { return g_guestSince && Now() - g_guestSince > bound; }

void Missing(Miss what) {
    GuestGo(Guest::Done);
    Invalid(what);
}

void ResetGuest() {
    g_guest = Guest::Words;
    g_guestSince = 0;
    for (auto& e : g_guestEid) e = 0;
    for (auto& h : g_keyHash) h = 0;
    for (auto& u : g_unbound) u.Set(nullptr);
    g_index = 0;
}

void Press(int index);

void Finish(const Ended& e) {
    char how[64];
    DescribeEnd(e, how, sizeof(how));
    Fact("guest: session %d ask %d eid %u -> %s after %llu ms", g_session, g_index,
         g_guestEid[SlotOfTake(g_session, g_index)], how, static_cast<unsigned long long>(e.ms));
    if (g_session == 1) {
        Send(Word::Baseline, static_cast<uint32_t>(e.end));
        return GuestGo(Guest::Done);
    }
    const int takes = TakesOf(g_session);
    if (g_session == 2) g_own[g_index - 1] = Letter(e.end);
    // The refusals go ahead of the last end, which closes the host's judging of the session.
    if (g_index == takes) Send(Word::Refusals, Refusals());
    Send(Word::AskEnd, AskEndArg(g_index, e.end, e.ms));
    if (g_index < takes) return Press(g_index + 1);
    GuestGo(Guest::Done);
}

void Press(int index) {
    g_index = index;
    const int slot = SlotOfTake(g_session, index);
    const bool hold = slot == kBoxIndex;
    if (void* const copy = g_unbound[slot].Get()) {
        bool taken = false;
        const Miss miss = TakeUnbound(copy, hold, taken);
        if (miss != Miss::None) return Missing(miss);
        if (!taken) return Finish(Ended{End::NotReady});
        Send(Word::StandsAsk, static_cast<uint32_t>(slot));   // taken with no ask: does the host's own still stand
        return GuestGo(Guest::Standing);
    }
    const Miss miss = TakePress(g_guestEid[slot], hold);
    if (miss != Miss::None) return Missing(miss);
    GuestGo(Guest::Asking);
}

// The copy is there to be taken: bound and takeable; or, past the first session, standing by its key with no element id,
// which no wait would change.
bool ReadyToTake(int slot, bool hold, bool scan) {
    if (CopyTakeable(g_guestEid[slot], hold)) {
        g_unbound[slot].Set(nullptr);
        return true;
    }
    if (g_session > 1 && scan) {
        void* const copy = CopyByKey(g_keyHash[slot]);
        g_unbound[slot].Set(copy && !EidOf(copy) ? copy : nullptr);
    }
    return g_unbound[slot].Get() != nullptr;
}

// The next session starts from clean steps: this process hosts it once its menu has loaded a world, or dials it.
void NextSession() {
    ++g_session;
    if (HostsSession(g_session)) {
        g_tornDown = true;
        if (Places()) g_slot.clear();   // a New Game has no slot to name
        return Go(Host::Menu);
    }
    g_host = Host::Left;
    ResetGuest();
    g_dialingSinceMs = Now();   // one bound over every dial: a failed one ends a session too
}

void OnGuestDeparted(int slot, const std::string&) {
    if (slot == kGuestSlot) g_guestGone = true;
}

}  // namespace

void DialTheHost(uint64_t& nextMs, int& dials) {
    if (WI::CurrentWorldKind() != WI::WorldKind::Other || coop::join_progress::Active() || Now() < nextMs) return;
    nextMs = Now() + kDialEveryMs;
    const std::string addr =
        coop::config::ResolveString(::coop::config_registry::rows::net_peer) + ":" +
        std::to_string(coop::config::ResolveInt(::coop::config_registry::rows::net_port));
    const bool accepted = coop::session_manager::ConnectDirect(addr);
    Fact("guest: dialling %s (dial %d, accepted=%d)", ue_wrap::log::Addr(addr).c_str(), ++dials, accepted ? 1 : 0);
}

void AgainInstall() {
    if (CurrentArm() == Arm::Turns) coop::net_pump::SubscribeSlotDeparted(&OnGuestDeparted);
}

void AgainHostTick(coop::net::Session& session) {
    HostWords(session);
    if (Over()) return;
    ue_wrap::FVector me{}, guest{};
    switch (g_host) {
    case Host::Fresh:
        if (!Places()) {   // an arm that changes places reads its first latches in the other process, as the guest
            g_first = ReadLatches(session);
            SayLatches("at the first hosting", g_first);
        }
        return Go(Host::Setup);
    case Host::Setup:
        if (!GuestStands(session, me, guest)) {
            if (Late(kJoinBoundMs)) Invalid(Miss::GuestNeverReady);
            return;
        }
        g_slot = coop::world_lineage::Observe().slot;
        if (!Places() && g_slot.empty()) return Invalid(Miss::NoSaveSlot);
        if (!PutCrowbars(me, guest, 1)) return Invalid(Miss::Spawn);
        return Go(Host::Publish);
    case Host::Publish:
        if (PublishCrowbars(1)) return Go(Host::Baseline);
        if (Late()) Invalid(Miss::NoEid);
        return;
    case Host::Baseline:
        if (Late()) Invalid(Miss::GuestSilent);
        return;
    case Host::BaselineGone:
        if (CopyOf(g_eid[1])) {
            if (Late()) Invalid(Miss::BaselineLeft);
            return;
        }
        if (CurrentArm() == Arm::Again) SaveWithSignals();
        Fact("host: the baseline crowbar is gone; leaving to the menu, %s",
             Places() ? "for the guest's process to host" : "to host the save again");
        return LeaveAsHost(session, "ask-stuck drill: the first session's host leaves");
    case Host::Starting:
        for (auto& p : g_prop) p.Set(nullptr);
        for (auto& e : g_eid) e = 0;
        for (auto& c : g_letters) c = 0;
        g_filled = false;
        g_theirRefusals = 0;
        if (CurrentArm() == Arm::Again) SayLibrary();   // the second session's world stands
        return Go(Host::Setup2);
    case Host::Setup2:
        if (!GuestStands(session, me, guest)) {
            if (Late(kJoinBoundMs)) Invalid(Miss::NeverJoinedAgain);
            return;
        }
        SayLatches("with this session's guest world-ready", ReadLatches(session));
        if (!PutCrowbars(me, guest, CrowbarsOf(g_session))) return Invalid(Miss::Spawn);
        if (HoldsBox(g_session)) {
            g_prop[kBoxIndex].Set(SpawnBox(me, guest));
            if (!g_prop[kBoxIndex].Get()) return Invalid(Miss::Spawn);
        }
        return Go(Host::Publish2);
    case Host::Publish2: {
        uint32_t box = 0;
        if (HoldsBox(g_session)) {
            bool failed = false;
            const Miss lacks = StepBox(g_prop[kBoxIndex].Get(), g_filled, box, failed);
            if (lacks != Miss::None) {
                if (failed || Late()) Invalid(lacks);
                return;
            }
        }
        if (PublishCrowbars(CrowbarsOf(g_session), box)) return Go(Host::Asking);
        if (Late()) Invalid(Miss::NoEid);
        return;
    }
    case Host::Asking:
        if (Late()) Invalid(Miss::GuestSilent);
        return;
    case Host::Alone: {
        if (!g_guestGone) {
            if (Late(kJoinBoundMs)) Invalid(Miss::GuestSilent);
            return;
        }
        // FAIL only when more than half are gone: the world itself ends some while the guest leaves.
        const size_t alone = LocalRows();
        const uint32_t refused = Refusals() + g_theirRefusals;
        char text[200];
        std::snprintf(text, sizeof(text), "asks=%s,%s refused mirrors=%u local rows %zu with the guest, %zu alone",
                      g_own, g_letters, refused, g_rowsWithGuest, alone);
        Verdict(!refused && alone * 2 >= g_rowsWithGuest, text);
        return;
    }
    case Host::Menu:       // the session's own last ticks, before the menu
    case Host::Loading:
    case Host::Loaded:
    case Host::Left:
        return;
    }
}

void AgainGuestTick(coop::net::Session& session) {
    Word w{};
    uint32_t a = 0;
    switch (g_guest) {
    case Guest::Words:
        if (!g_guestSince) g_guestSince = Now();
        while (NextWord(w, a)) {
            if (ReadPair(Word::PropLow, w, a, g_guestEid) || ReadPair(Word::KeyLow, w, a, g_keyHash)) continue;
            if (w == Word::Prepare) return GuestGo(Guest::Bind);
        }
        if (GuestLate(kJoinBoundMs)) Missing(Miss::GuestSilent);
        return;
    case Guest::Bind: {
        const int count = CrowbarsOf(g_session);
        bool stands = GuestWorldStands();
        const bool scan = stands && Now() >= g_nextScanMs;
        if (scan) g_nextScanMs = Now() + kScanEveryMs;
        for (int i = 1; stands && i <= count; ++i) stands = ReadyToTake(i, false, scan);
        if (stands && HoldsBox(g_session)) stands = ReadyToTake(kBoxIndex, true, scan);
        if (!stands) {
            if (GuestLate()) Missing(Miss::NoCopy);
            return;
        }
        if (Places() && g_session == 1) {
            g_first = ReadLatches(session);
            SayLatches("as a guest of the first session", g_first);
        }
        return Press(1);
    }
    case Guest::Asking: {
        Ended e;
        Miss miss{};
        if (!TakePoll(e, miss)) {
            if (GuestLate()) Missing(Miss::AskNeverClosed);
            return;
        }
        if (miss != Miss::None) return Missing(miss);
        return Finish(e);
    }
    case Guest::Standing:
        while (NextWord(w, a)) {
            if (w != Word::Stands || static_cast<int>(a >> 8) != SlotOfTake(g_session, g_index)) continue;
            return Finish(Ended{(a & 0xFFu) ? End::Doubled : End::KeyTaken});
        }
        if (GuestLate()) Missing(Miss::GuestSilent);
        return;
    case Guest::Done:
        while (NextWord(w, a)) {
            if (w != Word::Leave) continue;
            Fact("guest: leaving the session, for the host to be alone");
            coop::net_pump::LeaveToMainMenu(session, "ask-stuck drill: the guest leaves the host alone");
            return;
        }
        return;
    }
}

void AgainNoSession(coop::net::Session& session) {
    // The guest of a later session, at the menu: it dials until the host listens.
    if (g_session > 1 && !HostsSession(g_session)) {
        if (g_guest == Guest::Done) return;   // its part is over
        if (Now() - g_dialingSinceMs > kJoinBoundMs) return InvalidHere(Miss::NeverJoinedAgain);
        return DialTheHost(g_nextDialMs, g_dials);
    }
    switch (g_host) {
    case Host::Menu:
        if (!g_tornDown) {
            if (Late()) InvalidHere(Miss::ReloadFailed);
            return;
        }
        if (g_session == 2 && !g_saidAfter) {
            g_saidAfter = true;
            const Latches after = ReadLatches(session);
            SayLatches("after the first session's teardown", after);
            SayDiffer(g_first, after);
        }
        if (WI::CurrentWorldKind() != WI::WorldKind::Other || coop::join_progress::Active()) {
            if (Late()) InvalidHere(Miss::ReloadFailed);
            return;
        }
        E::ResetCachedSave();
        g_appendsBeforeLoad = coop::signal_sync::AppendsSent();
        return Go(Host::Loading);
    case Host::Loading:
        if (Now() < g_nextLoadMs) return;
        g_nextLoadMs = Now() + kLoadEveryMs;
        // An arm that changes places: this process has no save of its own for the other's world, so a New Game.
        if (Places() ? E::StartFreshGame(ue_wrap::game_mode::kStory) : E::LoadStorySave(g_slot.c_str()))
            return Go(Host::Loaded);
        if (E::LoadRefused() || Late(kJoinBoundMs)) InvalidHere(Miss::ReloadFailed);
        return;
    case Host::Loaded:
        // As the native Play does: the session starts once the loaded world is up.
        if (WI::CurrentWorldKind() != WI::WorldKind::Gameplay || !Me()) {
            if (Late(kJoinBoundMs)) InvalidHere(Miss::ReloadFailed);
            return;
        }
        if (!coop::host_start::StartHostingWorld(g_slot, coop::host_start::DerivedName(), false, "", true))
            return InvalidHere(Miss::HostRefused);
        if (Places()) Fact("host: hosting a New Game");
        else Fact("host: hosting %ls again", g_slot.c_str());
        return Go(Host::Starting);
    case Host::Starting:
        if (Late()) InvalidHere(Miss::NeverHostedAgain);
        return;
    default:
        return;
    }
}

void AgainSessionEnded(coop::net::Session* session) {
    if (session && session->running()) return;   // a guest left a session that goes on
    // This process's part in a session is over once it has left it as the host, or taken everything as the guest.
    const bool done = HostsSession(g_session) ? g_host == Host::Menu && !g_tornDown : g_guest == Guest::Done;
    if (done && g_session < LastSession()) return NextSession();
    // Any other end of a later session is a failed dial: the guest's steps start over.
    if (g_session > 1 && g_guest != Guest::Done) ResetGuest();
}

}  // namespace coop::dev::ask_stuck_drill::detail
