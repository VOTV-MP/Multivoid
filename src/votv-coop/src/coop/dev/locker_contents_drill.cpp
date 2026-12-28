// coop/dev/locker_contents_drill.cpp -- see coop/dev/locker_contents_drill.h.

#include "coop/dev/locker_contents_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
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
namespace E  = ue_wrap::engine;
namespace LC = coop::locker_contents_sync;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace WI = ue_wrap::world_instances;
namespace WS = ue_wrap::world_singleton;
using ue_wrap::FVector;

constexpr const char* kTag = "locker-contents";
constexpr const char* kHostMark = "locker_host";       // "<round>|<Describe>", again and again
constexpr const char* kClientMark = "locker_client";   // the last round the client found the same
constexpr ULONGLONG kLookMs = 1000;
constexpr ULONGLONG kSameMs = 60000;        // the client must read the host's own words within this
constexpr ULONGLONG kHoldMs = 5000;         // after the client's own dice, and before each word is taken as settled
constexpr ULONGLONG kBornMs = 10000;        // the object index holds a corpse a tick or more after its birth
constexpr ULONGLONG kBoundMs = 330000;
constexpr int kDicePerTick = 4, kDiceMost = 4000, kOwnDice = 300;

struct Lockers {
    std::vector<void*> all;   // by place, so an index names the same locker on both
    std::vector<int> heads, corpses;
};

int g_round = 0, g_dice = 0, g_wantHeads = 1, g_corpsesBefore = -1;
ULONGLONG g_began = 0, g_next = 0, g_since = 0;
bool g_done = false, g_spent = false;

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

// ---- the host: round 0 before a client, 1 two heads and a second corpse live, 2 the client's opening, 3 its own ----

void HostTick(coop::net::Session* session, ULONGLONG now) {
    std::string said;
    const int same = PS::Peek(kClientMark, said) ? std::atoi(said.c_str()) : 0;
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
        g_round = g_wantHeads;
        g_wantHeads = 0;
        g_corpsesBefore = -1;
    }
    if (g_round == 1 && same >= 1) { g_wantHeads = 2; return; }   // the second round, while the client plays
    if (g_round == 2 && same >= 4) {                              // the client has spent the first: now the host's own
        if (!Spend(0)) return End(RV::Outcome::Invalid, "the host has no head left to spend");
        g_round = 3;
    }
    if (now < g_next) return;
    g_next = now + kLookMs;
    PS::Mark(kHostMark, std::to_string(g_round) + "|" + Describe());
}

// ---- the client: its steps 1 the join, 2 live, 3 its own dice, 4 its opening, 5 the host's opening ----

void ClientTick(ULONGLONG now) {
    static int s_step = 1;
    static ULONGLONG s_sameSince = 0;
    static size_t s_heads = 0;
    static std::string s_before;
    static const char* const kWhat[] = {"", "at the join", "live", "after its own dice", "after its opening", "after the host's opening"};
    if (now < g_next) return;
    g_next = now + kLookMs;
    if (!g_since) g_since = now;
    if (s_step == 3 && !g_spent) {
        g_spent = true;
        for (int i = 0; i < kOwnDice; ++i) Run(L"ticker_lockerhead");
        UE_LOGI("locker-drill: the client threw its own dice %d times", kOwnDice);
    }
    if (s_step == 4 && !g_spent) {
        g_spent = true;
        s_heads = Read().heads.size();
        if (!Spend(0)) return End(RV::Outcome::Invalid, "the client has no head to spend");
    }
    std::string host;
    const bool word = PS::Peek(kHostMark, host);
    const int wantRound = s_step == 1 ? 1 : s_step == 5 ? 3 : 2;
    const size_t bar = host.find('|');
    const std::string mine = Describe();
    const bool same = word && bar != std::string::npos && std::atoi(host.c_str()) == wantRound && host.substr(bar + 1) == mine &&
                      (s_step < 4 || Read().heads.size() + 1 == s_heads);
    if (!same) {
        s_sameSince = 0;
        if (now - g_since > kSameMs) {
            if (!word || (bar != std::string::npos && std::atoi(host.c_str()) < wantRound && s_step != 1))
                return End(RV::Outcome::Invalid, "the host did not come to its round");
            End(RV::Outcome::Fail, std::string(kWhat[s_step]) + ": the client has '" + mine + "', the host '" + host + "'");
        }
        return;
    }
    if (!s_sameSince) s_sameSince = now;
    if (now - s_sameSince < kHoldMs) return;
    UE_LOGI("locker-drill: ok -- %s both have '%s'", kWhat[s_step], mine.c_str());
    if (s_step == 4) s_heads = Read().heads.size();
    if (s_step == 5) return End(RV::Outcome::Pass, "the same lockers at the join, live, after the client's own dice and after an opening on either side: " + mine);
    PS::Mark(kClientMark, std::to_string(s_step));
    ++s_step;
    s_sameSince = 0;
    g_since = now;
    g_spent = false;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool sOn = coop::config::ResolveEnum(::coop::config_registry::rows::locker_drill) != "off";
    if (!sOn || g_done || !session || !session->running()) return;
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
    else      ClientTick(now);
}

}  // namespace coop::dev::locker_contents_drill
