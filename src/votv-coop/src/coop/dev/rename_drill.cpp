// coop/dev/rename_drill.cpp -- see coop/dev/rename_drill.h. The peers talk in chat lines, which travel on the ordered lane
// the ask and the roster rows use, so a line said after a change is read after it. A step's bound only says INVALID.

#include "coop/dev/rename_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/moderation/mute.h"
#include "coop/moderation/mute_list.h"
#include "coop/net/session.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/net_pump.h"
#include "coop/session/player_handshake.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/log.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

namespace coop::dev::rename_drill {
namespace {

namespace CF = coop::config;
namespace DC = coop::dev::drill_chat;
namespace MU = coop::moderation::mute;
namespace RV = coop::rig_verdict;
using Clock = std::chrono::steady_clock;

constexpr const char* kTag = "rename";
constexpr const char* kNameOne = "Drill One";
constexpr const char* kNameHost = "Drill Host";
constexpr const char* kNameClash = "Drill Host2";  // what the arbiter gives the second to ask for kNameHost
constexpr const char* kNameQuiet = "Drill Quiet";  // slot 1's, asked while it is muted
constexpr auto kStepBound = std::chrono::seconds(300);

enum class Arm : uint8_t { Off, Trio, Late };

// The host's steps. A Told step waits for slot 1's word that it asked, a Read step for what the clients read.
enum class Step : uint8_t { Ready, ToldOne, OwnRow, ReadHost, ToldClash, ReadClash, ToldMuted, ReadLate, Lifting, ReadLifted, Over };

std::atomic<coop::net::Session*> g_session{nullptr};

Step              g_step = Step::Ready;
Clock::time_point g_stepAt{};
bool              g_saved = false;      // this peer's own name is held in g_savedName
std::string       g_savedName;
std::atomic<int>  g_rowChanges{0};      // the row's changes, heard behind the product's own subscriber
int               g_waitChange = 0;     // the change a peer waits to hear before it says its word
int               g_guestDone = 0;      // the last host word this client answered
int               g_guestPending = 0;   // the word whose change this client waits for
int               g_lateReads = 0;      // slot 2's reads in the late arm
std::string       g_mutedId;            // the player id the drill has muted, else empty
std::string       g_nameBefore;         // slot 1's name when the mute began
bool              g_ownTaken = true;    // the host's own new name took
uint32_t          g_seen = 0;           // the reds that showed

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = CF::ResolveEnum(coop::config_registry::rows::rename_drill);
        return v == "trio" ? Arm::Trio : v == "late" ? Arm::Late : Arm::Off;
    }();
    return a;
}

void OnRow() { g_rowChanges.fetch_add(1, std::memory_order_relaxed); }

std::string NameOf(int slot) { return coop::text::ToUtf8(coop::roster_ledger::Get(slot).nick); }

// [dev] The late arm's reds, both on the host alone.
enum : uint32_t { kRedLive = 1u << 0, kRedGate = 1u << 1 };

uint32_t ArmedReds() {
    if (ArmOf() != Arm::Late) return 0;
    uint32_t reds = 0;
    if (CF::ResolveFlag(coop::config_registry::rows::nick_live_off)) reds |= kRedLive;
    if (CF::ResolveEnum(coop::config_registry::rows::mute_drill_red) == "gate") reds |= kRedGate;
    return reds;
}

std::string RedNames(uint32_t reds) {
    std::string names = (reds & kRedLive) ? "nick_live_off" : "";
    if (reds & kRedGate) names += std::string(names.empty() ? "" : ", ") + "mute_drill_red=gate";
    return names;
}

// Lifts the mute the drill laid. The store is a file, so this runs at every ending, one with no session left too.
void Lift() {
    if (g_mutedId.empty()) return;
    if (MU::Unmute(g_mutedId.c_str(), "") == coop::moderation::ModResult::NoSession)
        coop::mute_list::Remove(g_mutedId.c_str(), coop::permissions::host::NowSeconds(), "");
    g_mutedId.clear();
}

std::string HostWord(int n) { return "[RENAME-DRILL] host " + std::to_string(n); }
std::string GuestWord(int slot, const std::string& what) {
    return "[RENAME-DRILL] slot " + std::to_string(slot) + " " + what;
}

// The name set as the Settings field sets it: the row. The word that tells of it waits until the change was heard, which is
// after the product's subscriber ran.
void Take(const char* name) {
    if (!g_saved) {
        g_savedName = CF::ResolveString(coop::config_registry::rows::net_nick);
        g_saved = true;
    }
    g_waitChange = g_rowChanges.load(std::memory_order_relaxed) + 1;
    const bool set = CF::SetValue(coop::config_registry::rows::net_nick, name) != CF::SetResult::Refused;
    UE_LOGI("[RENAME-DRILL] the net.nick row set to '%s'%s", name, set ? "" : " -- REFUSED");
}

bool ChangeHeard() { return g_rowChanges.load(std::memory_order_relaxed) >= g_waitChange; }

void PutBack() {
    if (!g_saved) return;
    g_saved = false;
    CF::SetValue(coop::config_registry::rows::net_nick, g_savedName.c_str());
}

// What a client reads: both rows, its own name, and the plate over the other player's body ("-" while it has none).
std::string Reads(int self) {
    const int other = self == 1 ? 0 : 1;
    const coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(other));
    return NameOf(0) + "/" + NameOf(1) + "/" + coop::text::ToUtf8(coop::player_handshake::LocalNickname()) + "/" +
           (p ? coop::text::ToUtf8(p->GetNickname()) : std::string("-"));
}

void End(RV::Outcome how, const std::string& why) {
    RV::Say(kTag, how, "%s", why.c_str());
    Lift();   // before the word that has slot 1 put its own name back
    DC::Say(HostWord(9));
    PutBack();
    g_step = Step::Over;
}

void Enter(Step step) {
    g_step = step;
    g_stepAt = Clock::now();
}

// HOST: a check a red can show; false once the run has ended. A FAIL no armed red can show ends it at once, so without a
// red the first FAIL does. An armed red's FAIL is noted and the run goes on, ending when every armed red was seen, or at a
// red's only check when it did not show.
bool Judge(uint32_t shows, bool ok, const std::string& why) {
    const uint32_t armed = ArmedReds();
    if (!ok && !(armed & shows)) {   // no red at all, or a fault no armed red accounts for
        End(RV::Outcome::Fail, why);
        return false;
    }
    if (!armed) return true;
    if (!ok) {
        g_seen |= armed & shows;
        UE_LOGI("[RENAME-DRILL] a red run notes a FAIL: %s", why.c_str());
        if (!(armed & ~g_seen)) {
            End(RV::Outcome::Fail, "every red was seen (" + RedNames(armed) + "); the last: " + why);
            return false;
        }
    }
    if (const uint32_t missed = armed & shows & ~g_seen) {
        End(RV::Outcome::Invalid, "the red '" + RedNames(missed) + "' was not seen");
        return false;
    }
    return true;
}

// HOST, late arm: slot 1 is muted and then told to take a new name.
void MuteOne(coop::net::Session& s) {
    const std::string id = s.ProvedGuidForSlot(1);
    const long long until = coop::permissions::host::NowSeconds() + 900;   // a run killed mid-way leaves it no longer
    if (id.empty() || MU::MuteOffline(id.c_str(), nullptr, until, "rename drill", "") != coop::moderation::ModResult::Done) {
        End(RV::Outcome::Invalid, "slot 1 could not be muted");
        return;
    }
    g_mutedId = id;
    g_nameBefore = NameOf(1);
    DC::Say(HostWord(5));
    Enter(Step::ToldMuted);
}

// One client's answer against the host's roster. True: it answered and agrees; a disagreement ends the drill.
bool Agrees(int slot, const std::string& word) {
    std::string got;
    if (!DC::SeenRestOf(GuestWord(slot, word) + " ", &got)) return false;
    const std::string body = NameOf(0) + "/" + NameOf(1) + "/" + NameOf(slot) + "/";
    if (got == body + NameOf(slot == 1 ? 0 : 1) || got == body + "-") return true;
    End(RV::Outcome::Fail, "slot " + std::to_string(slot) + " reads " + got + ", the host's roster has " + body);
    return false;
}

bool AllAgree(const std::string& word) {
    if (!Agrees(1, word)) return false;
    return g_step == Step::Over || ArmOf() != Arm::Trio || Agrees(2, word);
}

// Slot 1's row on the host, once it says it asked.
bool SlotOneIs(int n, const char* want) {
    if (!DC::SeenHas(GuestWord(1, "asked " + std::to_string(n)))) return false;
    if (NameOf(1) == want) return true;
    End(RV::Outcome::Fail, "slot 1 asked for a new name and its row reads '" + NameOf(1) + "', not '" + want + "'");
    return false;
}

void HostTick(coop::net::Session& s) {
    if (g_stepAt == Clock::time_point{}) {   // the first bound starts with slot 1's world; before it the rig's own holds
        if (!s.IsSlotWorldReady(1)) return;
        g_stepAt = Clock::now();
    }
    if (Clock::now() - g_stepAt > kStepBound) {
        End(RV::Outcome::Invalid, "no end in 300 s of step " + std::to_string(static_cast<int>(g_step)));
        return;
    }
    if (g_step == Step::Ready) {
        if (!s.IsSlotWorldReady(1) || (ArmOf() == Arm::Trio && !s.IsSlotWorldReady(2))) return;
        if (ArmOf() == Arm::Late) {   // an earlier run that died left its mute in the store
            const std::string id = s.ProvedGuidForSlot(1);
            if (!id.empty()) MU::Unmute(id.c_str(), "");
        }
        DC::Say(HostWord(1));
        Enter(Step::ToldOne);
        return;
    }
    switch (g_step) {
    case Step::ToldOne:
        if (!SlotOneIs(1, kNameOne)) return;
        Take(kNameHost);
        Enter(Step::OwnRow);
        return;
    case Step::OwnRow:
        if (!ChangeHeard()) return;
        g_ownTaken = NameOf(0) == kNameHost;
        if (!Judge(kRedLive, g_ownTaken, "the host took a new name and its row reads '" + NameOf(0) + "'")) return;
        DC::Say(HostWord(2));
        Enter(Step::ReadHost);
        return;
    case Step::ReadHost:
        if (!AllAgree("read 2") || g_step == Step::Over) return;
        if (!g_ownTaken) { MuteOne(s); return; }   // a red run: the clash needs the host's new name
        DC::Say(HostWord(3));
        Enter(Step::ToldClash);
        return;
    case Step::ToldClash:
        if (!SlotOneIs(3, kNameClash)) return;
        DC::Say(HostWord(4));
        Enter(Step::ReadClash);
        return;
    case Step::ReadClash:
        if (!AllAgree("read 4") || g_step == Step::Over) return;
        if (ArmOf() == Arm::Late) { MuteOne(s); return; }
        End(RV::Outcome::Pass, "three changes read alike by the host and slots 1 and 2; the clash became " + NameOf(1));
        return;
    case Step::ToldMuted: {   // slot 1's chat is refused now, so the host reads its own side
        const bool waits = coop::player_handshake::NameWaitsFor(1) == coop::player_handshake::NameWait::Mute;
        const bool came = NameOf(1) != g_nameBefore;
        if (!waits && !came) return;
        if (!Judge(kRedGate, !came, "slot 1 is muted and its new name is in its row, '" + NameOf(1) + "'")) return;
        if (s.IsSlotReady(2)) { End(RV::Outcome::Invalid, "slot 2 joined before the name waited"); return; }
        Enter(Step::ReadLate);
        return;
    }
    case Step::ReadLate:
        if (NameOf(1) != g_nameBefore) {
            End(RV::Outcome::Fail, "slot 1's name came out during its mute: '" + NameOf(1) + "'");
            return;
        }
        if (!Agrees(2, "read late") || g_step == Step::Over) return;
        Lift();
        Enter(Step::Lifting);
        return;
    case Step::Lifting: {   // the held name goes out at its pace, its roster row ahead of the line that follows
        namespace PH = coop::player_handshake;
        const PH::NameWait wait = PH::NameWaitsFor(1);
        if (wait == PH::NameWait::Mute) {
            End(RV::Outcome::Fail, "slot 1's new name is still held after its mute was lifted");
            return;
        }
        if (wait == PH::NameWait::Nothing && NameOf(1) == g_nameBefore) {
            End(RV::Outcome::Fail, "slot 1's held name was dropped at the lift: its row reads '" + NameOf(1) + "'");
            return;
        }
        if (NameOf(1) != kNameQuiet) return;
        DC::Say(HostWord(6));
        Enter(Step::ReadLifted);
        return;
    }
    case Step::ReadLifted:
        if (!Agrees(2, "read lifted") || g_step == Step::Over) return;
        End(RV::Outcome::Pass,
            "slot 2 joined during slot 1's mute and read " + g_nameBefore + ", and after it " + NameOf(1));
        return;
    default:
        return;
    }
}

void GuestTick(int self) {
    if (g_step == Step::Over) return;
    if (DC::SeenHas(HostWord(9))) {
        PutBack();
        g_step = Step::Over;
        return;
    }
    if (!coop::net_pump::HasAnnouncedWorldReady()) return;
    if (ArmOf() == Arm::Late && self == 2) {
        if (g_lateReads == 0) {
            if (NameOf(0).empty() || NameOf(1).empty()) return;
            DC::Say(GuestWord(2, "read late ") + Reads(2));
        } else if (g_lateReads == 1 && DC::SeenHas(HostWord(6))) {
            DC::Say(GuestWord(2, "read lifted ") + Reads(2));
        } else {
            return;
        }
        ++g_lateReads;
        return;
    }
    if (self > 2) return;
    if (g_guestPending != 0) {
        if (!ChangeHeard()) return;
        DC::Say(GuestWord(self, "asked " + std::to_string(g_guestPending)));
        g_guestDone = g_guestPending;
        g_guestPending = 0;
        return;
    }
    const int last = ArmOf() == Arm::Late ? 5 : 4;
    int next = g_guestDone + 1;
    while (next <= last && !DC::SeenHas(HostWord(next))) ++next;   // a red run's host skips the clash
    if (next > last) return;
    if (next == 2 || next == 4) {
        DC::Say(GuestWord(self, "read " + std::to_string(next) + " ") + Reads(self));
        g_guestDone = next;
    } else if (self == 1) {
        Take(next == 1 ? kNameOne : next == 3 ? kNameHost : kNameQuiet);
        if (next == 5) g_guestDone = next;   // muted now: a line of its own would be refused
        else g_guestPending = next;
    } else {
        g_guestDone = next;  // slot 1's turn alone
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    if (ArmOf() == Arm::Off) return;
    g_session.store(session, std::memory_order_release);
    CF::Subscribe(coop::config_registry::rows::net_nick, &OnRow);  // behind player_handshake::InstallNickRow's
}

void Tick() {
    if (ArmOf() == Arm::Off) return;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || g_step == Step::Over) return;
    if (s->role() == coop::net::Role::Host) { HostTick(*s); return; }
    const uint8_t self = coop::players::Registry::Get().LocalPeerId();
    if (self != 0 && self < coop::players::kMaxPeers) GuestTick(self);
}

void OnDisconnect() {
    Lift();
    PutBack();
    g_session.store(nullptr, std::memory_order_release);
    g_step = Step::Ready;
    g_stepAt = {};
    g_waitChange = 0;
    g_guestDone = g_guestPending = 0;
    g_lateReads = 0;
    g_ownTaken = true;
    g_seen = 0;
}

}  // namespace coop::dev::rename_drill
