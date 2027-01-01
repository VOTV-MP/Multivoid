// coop/dev/locker_contents_drill.cpp -- see coop/dev/locker_contents_drill.h.

#include "coop/dev/locker_contents_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/locker_contents_sync.h"
#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/door_box.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <tuple>
#include <vector>

namespace coop::dev::locker_contents_drill {
namespace {

namespace DB = ue_wrap::door_box;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace LC = coop::locker_contents_sync;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace WI = ue_wrap::world_instances;
namespace WS = ue_wrap::world_singleton;
using ue_wrap::FVector;

constexpr const char* kTag = "locker-contents";
constexpr const char* kHostWords = "locker_host";     // "<round>|<Describe>" of the round's mark
constexpr DM::Tag kWords = DM::Tag::kLocker;
constexpr uint32_t kSpent = 40;             // the client: its opening is behind this on the lane
constexpr ULONGLONG kLookMs = 1000;         // one look past a mark or an act, so that what came ahead of it is applied
constexpr ULONGLONG kMarkMs = 60000;        // the client waits this long for the host's mark: INVALID
constexpr ULONGLONG kSettleMs = 5000;       // the host's own world after its act, before it marks
constexpr ULONGLONG kBornMs = 10000;        // the object index holds a corpse a tick or more after its birth
constexpr ULONGLONG kBoundMs = 330000;
constexpr int kDicePerTick = 4, kDiceMost = 4000, kOwnDice = 300;

struct Lockers {
    std::vector<void*> all;   // by place, so an index names the same locker on both
    std::vector<int> heads, corpses;
};

int g_dice = 0, g_wantHeads = 1, g_corpsesBefore = -1;
int g_mark = 0;                  // HOST: the round whose mark is due
uint32_t g_taken = 0;            // HOST: the client's words taken
bool g_joinSeen = false;         // HOST: the client's join has closed
ULONGLONG g_began = 0, g_markAt = 0, g_since = 0;
bool g_done = false;

void* Gamemode() { return WS::Gamemode(); }
bool Run(const wchar_t* verb) { return Gamemode() && ue_wrap::component_calls::CallParamlessNamed(Gamemode(), verb); }

void End(RV::Outcome how, const std::string& why) {
    RV::Say(kTag, how, "%s", why.c_str());
    g_done = true;
}

FVector At(void* actor) {
    FVector p{};
    E::TryGetActorLocation(actor, p);
    return p;
}

Lockers Read() {
    Lockers out;
    LC::ForEachLocker([](void* ctx, void* l) { static_cast<std::vector<void*>*>(ctx)->push_back(l); }, &out.all);
    std::sort(out.all.begin(), out.all.end(), [](void* a, void* b) {
        const FVector p = At(a), q = At(b);
        return std::tie(p.X, p.Y, p.Z) < std::tie(q.X, q.Y, q.Z);
    });
    std::vector<void*> corpses;
    WI::ForEach(L"lockerCorpse_C", [](void* ctx, void* c) { static_cast<std::vector<void*>*>(ctx)->push_back(c); }, &corpses);
    for (int i = 0; i < static_cast<int>(out.all.size()); ++i) {
        if (LC::HasHead(out.all[i])) out.heads.push_back(i);
        const FVector p = At(out.all[i]);
        for (void* c : corpses) {
            const FVector q = At(c);
            if (std::abs(p.X - q.X) + std::abs(p.Y - q.Y) + std::abs(p.Z - q.Z) < 10.f) out.corpses.push_back(i);
        }
    }
    return out;
}

// A head an opening spends: the trigger-wired locker's opening is left out, its door is mirrored another way.
std::vector<int> Spendable(const Lockers& l) {
    std::vector<int> out;
    for (const int i : l.heads) {
        bool open = true;
        if (DB::TryReadOpened(l.all[i], open) && !open &&
            ue_wrap::reflection::ClassNameOf(l.all[i]) != L"locker_death_C")
            out.push_back(i);
    }
    return out;
}

// What a player could find: the heads, the corpses, the corpses' loose remains and stains.
std::string Describe() {
    const Lockers l = Read();
    std::string s = "lockers " + std::to_string(l.all.size()) + " heads";
    for (const int i : l.heads) s += " " + std::to_string(i);
    s += " corpses";
    for (const int i : l.corpses) s += " " + std::to_string(i);
    int gibs = 0, stains = 0;
    WI::ForEach(L"prop_C", [](void* ctx, void* p) {
        if (ue_wrap::prop::GetPropNameString(p).rfind(L"goregib", 0) == 0) ++*static_cast<int*>(ctx);
    }, &gibs);
    WI::ForEach(L"grime_blood2_C", [](void* ctx, void*) { ++*static_cast<int*>(ctx); }, &stains);
    return s + " remains " + std::to_string(gibs) + " stains " + std::to_string(stains);
}

// The head's index a client is to spend and the one the host is to: the first two of the host's.
bool Spend(size_t which) {
    const Lockers l = Read();
    const std::vector<int> free = Spendable(l);
    if (which >= free.size()) return false;
    void* const locker = l.all[free[which]];
    const bool ran = DB::CallAction(locker, coop::players::Registry::Get().Local(), DB::kToggleAction);
    UE_LOGI("locker-drill: this player opened locker %d (ran=%d), its head %s", free[which], ran ? 1 : 0,
            LC::HasHead(locker) ? "still there" : "spent");
    return ran;
}

// ---- the host: round 1 before a client, 2 a second head and corpse live, 4 the client's opening, 5 its own ----

bool GuestJoined(coop::net::Session& session) {
    return session.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// The round's words, then its mark behind the lane's cues on the same ordered lane.
void MarkRound(coop::net::Session& session, int round) {
    PS::Mark(kHostWords, std::to_string(round) + "|" + Describe());
    if (!DM::SendToSlot(session, 1, kWords, static_cast<uint32_t>(round)))
        End(RV::Outcome::Invalid, "the host's mark was not sent");
}

void HostTick(coop::net::Session* session, ULONGLONG now) {
    if (g_wantHeads) {
        if (g_wantHeads == 1 && session->AnyWorldReadyPeer()) return End(RV::Outcome::Invalid, "the client was in before the lockers were filled");
        const Lockers l = Read();
        if (l.all.size() < 5 || !Gamemode()) return;
        const int corpses = static_cast<int>(l.corpses.size());
        if (g_corpsesBefore < 0 && static_cast<int>(Spendable(l).size()) < g_wantHeads) {
            for (int i = 0; i < kDicePerTick; ++i) Run(L"ticker_lockerhead");
            if ((g_dice += kDicePerTick) > kDiceMost) End(RV::Outcome::Invalid, "the host's dice put no head in a locker");
            return;
        }
        if (g_corpsesBefore < 0) {
            if (!Run(L"gorelockertest")) return End(RV::Outcome::Invalid, "the game's corpse test did not run");
            g_corpsesBefore = corpses;
            g_since = now;
            return;
        }
        // No corpse on either side would read as the same lockers: the round starts once the host holds one more.
        if (corpses <= g_corpsesBefore) {
            if (now - g_since > kBornMs) End(RV::Outcome::Invalid, "the game's corpse test left no corpse in a locker");
            return;
        }
        UE_LOGI("locker-drill: round %d: the host's dice, %d throws and one corpse (%d before): %s", g_wantHeads, g_dice, g_corpsesBefore,
                Describe().c_str());
        if (g_wantHeads == 2) { g_mark = 2; g_markAt = now + kSettleMs; }
        g_wantHeads = 0;
        g_corpsesBefore = -1;
    }
    if (!g_joinSeen && GuestJoined(*session)) {
        g_joinSeen = true;
        g_mark = 1;
        g_markAt = now + kSettleMs;
    }
    while (g_taken < DM::Count(kWords)) {
        const uint32_t word = DM::TokenAt(kWords, g_taken++);
        if (word == 1) g_wantHeads = 2;   // the second round, while the client plays
        else if (word == kSpent) {        // its opening is ahead of this on the lane
            g_mark = 4;
            g_markAt = now + kSettleMs;
        } else if (word == 4) {           // the client has spent the first: now the host's own
            if (!Spend(0)) return End(RV::Outcome::Invalid, "the host has no head left to spend");
            g_mark = 5;
            g_markAt = now + kSettleMs;
        }
    }
    if (g_mark && now >= g_markAt) {
        MarkRound(*session, g_mark);
        g_mark = 0;
    }
}

// ---- the client: its steps 1 the join, 2 live, 3 its own dice, 4 its opening, 5 the host's opening ----

void Say(coop::net::Session& session, uint32_t word) {
    if (!DM::Send(session, kWords, word)) End(RV::Outcome::Invalid, "the client's word was not sent");
}

void ClientTick(coop::net::Session& session, ULONGLONG now) {
    static int s_step = 1;
    static ULONGLONG s_since = 0, s_judgeAt = 0, s_spentAt = 0;
    static size_t s_heads = 0;
    static bool s_acted = false;
    static const char* const kWhat[] = {"", "at the join", "live", "after its own dice", "after its opening", "after the host's opening"};
    static const uint32_t kRound[] = {0, 1, 2, 2, 4, 5};   // the host's mark each step is judged at
    if (!s_since) s_since = now;
    if (s_step == 3 && !s_acted) {
        s_acted = true;
        for (int i = 0; i < kOwnDice; ++i) Run(L"ticker_lockerhead");
        UE_LOGI("locker-drill: the client threw its own dice %d times", kOwnDice);
        s_judgeAt = now + kLookMs;
    }
    if (s_step == 4 && !s_acted) {
        s_acted = true;
        s_heads = Read().heads.size();
        if (!Spend(0)) return End(RV::Outcome::Invalid, "the client has no head to spend");
        s_spentAt = now + kLookMs;
    }
    if (s_spentAt && now >= s_spentAt) {
        s_spentAt = 0;
        Say(session, kSpent);   // behind the door's own word
    }
    if (!s_judgeAt) {
        if (DM::Last(kWords) < kRound[s_step]) {
            if (now - s_since > kMarkMs) End(RV::Outcome::Invalid, std::string("the host's mark never came ") + kWhat[s_step]);
            return;
        }
        s_judgeAt = now + kLookMs;   // one more look, so what came ahead of the mark is applied
    }
    if (now < s_judgeAt) return;
    std::string host;
    const size_t bar = PS::Peek(kHostWords, host) ? host.find('|') : std::string::npos;
    if (bar == std::string::npos || std::atoi(host.c_str()) != static_cast<int>(kRound[s_step]))
        return End(RV::Outcome::Invalid, std::string("the host's words of this round are not there ") + kWhat[s_step]);
    const std::string mine = Describe();
    if (host.substr(bar + 1) != mine || (s_step >= 4 && Read().heads.size() + 1 != s_heads))
        return End(RV::Outcome::Fail, std::string(kWhat[s_step]) + ": the client has '" + mine + "', the host '" + host + "'");
    UE_LOGI("locker-drill: ok -- %s both have '%s'", kWhat[s_step], mine.c_str());
    if (s_step == 4) s_heads = Read().heads.size();
    if (s_step == 5) return End(RV::Outcome::Pass, "the same lockers at the join, live, after the client's own dice and after an opening on either side: " + mine);
    Say(session, static_cast<uint32_t>(s_step));
    ++s_step;
    s_since = now;
    s_judgeAt = 0;
    s_acted = false;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool sOn = coop::config::ResolveEnum(::coop::config_registry::rows::locker_drill) != "off";
    if (!sOn || g_done || !session || !session->running()) return;
    static const bool s_listening = (DM::Enable(), true);   // the host's first mark may come before this world settles
    (void)s_listening;
    const bool host = session->role() == coop::net::Role::Host;
    if (!host && !coop::net_pump::IsWorldSettled()) return;
    const ULONGLONG now = ::GetTickCount64();
    if (!g_began) {
        g_began = now;
        if (!PS::Begin(kTag)) {
            g_done = true;
            return;
        }
    }
    if (now - g_began > kBoundMs) return End(RV::Outcome::Invalid, "the drill did not end in time");
    if (host) HostTick(session, now);
    else      ClientTick(*session, now);
}

}  // namespace coop::dev::locker_contents_drill
