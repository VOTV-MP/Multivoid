// coop/dev/ask_stuck_drill_again.cpp -- the ask-stuck drill's two-session arms: does a second hosted world in the same
// processes leave a guest's takes unanswered by itself? The guest takes one crowbar and the host leaves to the menu.
// `again`: that process loads its save and hosts it once more, and the guest, thrown to the menu, dials it and takes
// two. `swap`: the processes change places; the guest's one starts a New Game and hosts it, the other dials it, takes
// two and holds a filled box. The reloading process says every latch of the guest's slot at three points and names what
// differs after the first session. Both peers' steps live here; each survives the session's end.

#include "ask_stuck_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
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

constexpr int kTakes = 2;               // the crowbars taken in the second session
constexpr int kHoldTake = kTakes + 1;   // `swap`: the take that holds the filled box, after the crowbars
constexpr uint64_t kLoadEveryMs = 1500; // how often the load is asked while the game cannot yet take it
constexpr uint64_t kDialEveryMs = 5000; // how often the guest dials a host that may not listen yet

bool Swap() { return CurrentArm() == Arm::Swap; }
int TakeCount() { return Swap() ? kHoldTake : kTakes; }
int CrowbarCount() { return Swap() ? kTakes : kProps; }   // put for the second session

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

// The role is not compared: `swap` changes it by design.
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
    Left,   // `swap`: the first session's host, a guest from its end on
};

Host g_host = Host::Fresh;
uint64_t g_since = 0;                       // the step's start, for its bound
ue_wrap::CachedObjRef g_prop[kProps + 1];   // [0] is `swap`'s box
uint32_t g_eid[kProps + 1] = {};
bool g_filled = false;                      // the box has its disc
std::wstring g_slot;                        // the save this process served in the first session, empty if it did not
bool g_tornDown = false;                    // the first session's teardown has run
bool g_saidAfter = false;
uint64_t g_nextLoadMs = 0;
Latches g_first;
char g_letters[kHoldTake + 1] = {};

void Go(Host next) {
    g_host = next;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

// Puts crowbars 1..count in front of the guest. False when one could not be put.
bool PutCrowbars(const ue_wrap::FVector& me, const ue_wrap::FVector& guest, int count) {
    for (int i = 1; i <= count; ++i) {
        g_prop[i].Set(SpawnCrowbar(me, guest, i));
        if (!g_prop[i].Get()) return false;
    }
    return true;
}

// Sends the ids of crowbars 1..count once each has one, the box's when there is one, and the word that starts the guest.
// False while a crowbar has no id.
bool PublishCrowbars(int count, uint32_t box = 0) {
    for (int i = 1; i <= count; ++i) {
        g_eid[i] = EidOf(g_prop[i].Get());
        if (!g_eid[i]) return false;
    }
    if (box) SendEid(kBoxIndex, box);
    for (int i = 1; i <= count; ++i) SendEid(i, g_eid[i]);
    Send(Word::Prepare);
    return true;
}

void JudgeAgain() {
    bool granted = true;
    for (int i = 0; i < TakeCount(); ++i)
        if (g_letters[i] != Letter(End::Granted)) granted = false;
    char text[200];
    std::snprintf(text, sizeof(text), "asks=%s waits notready=%u reservation=%u contents=%u nobody=%u heldkey=%u "
                  "feedback=%u", g_letters, PAH::WaitsOf(kGuestSlot, PAH::WaitCause::NotReady),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::Reservation),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::Contents),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::NoBody),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::HeldKey),
                  PAH::WaitsOf(kGuestSlot, PAH::WaitCause::Feedback));
    Fact("%s: %s", ArmName(CurrentArm()), text);
    Verdict(granted, text);
}

void HostWords() {
    Word w{};
    uint32_t a = 0;
    while (!Over() && NextWord(w, a)) {
        if (w == Word::Missed) {
            Invalid(static_cast<Miss>(a));
        } else if (w == Word::Baseline && g_host == Host::Baseline) {
            if (static_cast<End>(a) != End::Granted) Invalid(Miss::Baseline);
            else Go(Host::BaselineGone);
        } else if (w == Word::AskEnd && g_host == Host::Asking) {
            const int index = static_cast<int>(a >> 20);
            if (index < 1 || index > TakeCount()) continue;
            const char letter = Letter(static_cast<End>((a >> 16) & 0xFu));
            g_letters[index - 1] = letter;
            g_since = Now();
            Fact("host: session 2 ask %d -> %c after %u ms, queued %zu, answers sent %u", index, letter, a & 0xFFFFu,
                 PAH::QueuedOf(kGuestSlot), PAH::AnsweredTotal(kGuestSlot));
            bool all = true;
            for (int i = 0; i < TakeCount(); ++i) all = all && g_letters[i] != 0;
            if (all) JudgeAgain();
        }
    }
}

// ---- the guest's steps ----
enum class Guest { Words, Bind, Asking, Done };

Guest g_guest = Guest::Words;
uint64_t g_guestSince = 0;
uint32_t g_guestEid[kProps + 1] = {};
int g_life = 1;                             // which session this process is in as the guest
bool g_baselineTaken = false;
int g_index = 0;                            // the take under way
uint64_t g_nextDialMs = 0, g_dialingSinceMs = 0;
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

// The id of a take: `swap`'s last one holds the box, every other pockets the crowbar of its number.
int SlotOfTake(int index) { return Swap() && g_life == 2 && index == kHoldTake ? kBoxIndex : index; }

void Press(int index) {
    g_index = index;
    const int slot = SlotOfTake(index);
    const Miss miss = TakePress(g_guestEid[slot], slot == kBoxIndex);
    if (miss != Miss::None) return Missing(miss);
    GuestGo(Guest::Asking);
}

void Finish(const Ended& e) {
    char how[64];
    DescribeEnd(e, how, sizeof(how));
    Fact("guest: session %d ask %d eid %u -> %s after %llu ms", g_life, g_index, g_guestEid[SlotOfTake(g_index)], how,
         static_cast<unsigned long long>(e.ms));
    if (g_life == 1) {
        g_baselineTaken = true;
        Send(Word::Baseline, static_cast<uint32_t>(e.end));
        return GuestGo(Guest::Done);
    }
    Send(Word::AskEnd, AskEndArg(g_index, e.end, e.ms));
    if (g_index < TakeCount()) return Press(g_index + 1);
    GuestGo(Guest::Done);
}

// `swap`: the processes change places. The one that hosted dials from here on, as the second session's guest; the one
// that was the guest goes back to its menu and starts a world to host.
void ChangePlaces() {
    if (FirstHost()) {
        if (g_host != Host::Menu) return;   // once, at the first session's end
        g_host = Host::Left;
        g_life = 2;
        g_dialingSinceMs = Now();
    } else if (g_baselineTaken && g_host == Host::Fresh) {
        g_tornDown = true;
        Go(Host::Menu);
    }
}

}  // namespace

void AgainHostTick(coop::net::Session& session) {
    HostWords();
    if (Over()) return;
    ue_wrap::FVector me{}, guest{};
    switch (g_host) {
    case Host::Fresh:
        if (!Swap()) {   // `swap` reads its first latches in the other process, the guest of this session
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
        if (!Swap() && g_slot.empty()) return Invalid(Miss::NoSaveSlot);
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
        Fact("host: the baseline crowbar is gone; leaving to the menu, %s",
             Swap() ? "for the guest's process to host" : "to host the save again");
        Go(Host::Menu);
        coop::net_pump::LeaveToMainMenu(session, "ask-stuck drill: the first session's host leaves");
        return;
    case Host::Starting:
        for (auto& p : g_prop) p.Set(nullptr);
        for (auto& e : g_eid) e = 0;
        return Go(Host::Setup2);
    case Host::Setup2:
        if (!GuestStands(session, me, guest)) {
            if (Late(kJoinBoundMs)) Invalid(Miss::NeverJoinedAgain);
            return;
        }
        SayLatches("with the second session's guest world-ready", ReadLatches(session));
        if (!PutCrowbars(me, guest, CrowbarCount())) return Invalid(Miss::Spawn);
        if (Swap()) {
            g_prop[kBoxIndex].Set(SpawnBox(me, guest));
            if (!g_prop[kBoxIndex].Get()) return Invalid(Miss::Spawn);
        }
        return Go(Host::Publish2);
    case Host::Publish2: {
        uint32_t box = 0;
        if (Swap()) {
            bool failed = false;
            const Miss lacks = StepBox(g_prop[kBoxIndex].Get(), g_filled, box, failed);
            if (lacks != Miss::None) {
                if (failed || Late()) Invalid(lacks);
                return;
            }
        }
        if (PublishCrowbars(CrowbarCount(), box)) return Go(Host::Asking);
        if (Late()) Invalid(Miss::NoEid);
        return;
    }
    case Host::Asking:
        if (Late()) Invalid(Miss::GuestSilent);
        return;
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
            if (ReadEid(w, a, g_guestEid)) continue;
            if (w == Word::Prepare) return GuestGo(Guest::Bind);
        }
        if (GuestLate(kJoinBoundMs)) Missing(Miss::GuestSilent);
        return;
    case Guest::Bind: {
        const int count = g_life == 1 ? 1 : CrowbarCount();
        bool stands = GuestWorldStands();
        for (int i = 1; stands && i <= count; ++i) stands = CopyTakeable(g_guestEid[i], false);
        if (stands && Swap() && g_life == 2) stands = CopyTakeable(g_guestEid[kBoxIndex], true);
        if (!stands) {
            if (GuestLate()) Missing(Miss::NoCopy);
            return;
        }
        if (Swap() && g_life == 1) {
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
    case Guest::Done:
        return;
    }
}

void AgainNoSession(coop::net::Session& session) {
    // The second session's guest, at the menu: it dials until the host listens.
    if (g_life == 2) {
        if (Now() - g_dialingSinceMs > kJoinBoundMs) return InvalidHere(Miss::NeverJoinedAgain);
        if (WI::CurrentWorldKind() != WI::WorldKind::Other || coop::join_progress::Active() || Now() < g_nextDialMs)
            return;
        g_nextDialMs = Now() + kDialEveryMs;
        const std::string addr =
            coop::config::ResolveString(::coop::config_registry::rows::net_peer) + ":" +
            std::to_string(coop::config::ResolveInt(::coop::config_registry::rows::net_port));
        const bool accepted = coop::session_manager::ConnectDirect(addr);
        Fact("guest: dialling %s (dial %d, accepted=%d)", ue_wrap::log::Addr(addr).c_str(), ++g_dials,
             accepted ? 1 : 0);
        return;
    }
    switch (g_host) {
    case Host::Menu:
        if (!g_tornDown) {
            if (Late()) InvalidHere(Miss::ReloadFailed);
            return;
        }
        if (!g_saidAfter) {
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
        return Go(Host::Loading);
    case Host::Loading:
        if (Now() < g_nextLoadMs) return;
        g_nextLoadMs = Now() + kLoadEveryMs;
        // `swap`: this process joined with the host's world and has no save of its own, so a New Game.
        if (Swap() ? E::StartFreshGame(ue_wrap::game_mode::kStory) : E::LoadStorySave(g_slot.c_str()))
            return Go(Host::Loaded);
        if (E::LoadRefused() || Late(kJoinBoundMs)) InvalidHere(Miss::ReloadFailed);
        return;
    case Host::Loaded:
        // As the native Play does: the session starts once the loaded world is up. A New Game has no slot to name.
        if (WI::CurrentWorldKind() != WI::WorldKind::Gameplay || !Me()) {
            if (Late(kJoinBoundMs)) InvalidHere(Miss::ReloadFailed);
            return;
        }
        if (!coop::host_start::StartHostingWorld(g_slot, coop::host_start::DerivedName(), false, "", true))
            return InvalidHere(Miss::HostRefused);
        if (Swap()) Fact("host: hosting a New Game");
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
    if (Swap()) {
        ChangePlaces();
    } else {
        if (g_host == Host::Menu) g_tornDown = true;
        if (g_life == 1 && g_baselineTaken) {
            g_life = 2;
            g_dialingSinceMs = Now();   // one bound over every dial: a failed one ends a session too
        }
    }
    if (g_life == 1) return;
    // The guest's steps start over in the second session, whether its first one ended or a dial of it failed.
    g_guest = Guest::Words;
    g_guestSince = 0;
    for (auto& e : g_guestEid) e = 0;
    g_index = 0;
}

}  // namespace coop::dev::ask_stuck_drill::detail
