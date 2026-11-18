// coop/dev/building_join_drill.cpp -- the building join drill's arming, its staged loss and its steps; see
// coop/dev/building_join_drill.h.

#include "coop/dev/building_join_drill.h"

#include "coop/building/building_enrol.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"  // DestroyActor
#include "ue_wrap/engine/world_identity.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::building_join_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "building-join";
constexpr const char* kPosterSignal = "bjd-poster";  // the host: the key of the poster it destroyed after the capture
constexpr uint64_t kRejoinBoundMs = 420000;          // the host: the rejoined client's word, past its leaving, boot and join
constexpr uint64_t kPollMs = 250;                    // the host reads its peer's signals this often

enum class Role : uint8_t { Solo, Host, Client };
enum class Phase : uint8_t { Waiting, HostLife2, Done };

bool        g_tried = false;     // PS::Begin ran
bool        g_armed = false;     // the first tick said its line
Phase       g_phase = Phase::Waiting;
uint64_t    g_phaseMs = 0;
uint64_t    g_polledMs = 0;
int         g_captures = 0;      // HOST: captures this process has taken; the second is the rejoin's
std::wstring g_posterKey;        // CLIENT: the poster the host destroyed
bool        g_pre = false;       // CLIENT: it held that poster when it was ready

bool Armed() { return CurrentArm() != Arm::Off; }

// The rejoined client is a second process of the run: the rig sets the rejoin variable for it alone.
int LifeOf() {
    static const int life = coop::config::ReadEnv("VOTVCOOP_BUILDING_JOIN_REJOIN") == "1" ? 2 : 1;
    return life;
}

Role RoleOf(const coop::net::Session& session) {
    if (session.running()) return session.role() == coop::net::Role::Host ? Role::Host : Role::Client;
    static const std::string configured = coop::config::ResolveEnum(::coop::config_registry::rows::net_role);
    return configured == "host" ? Role::Host : configured == "client" ? Role::Client : Role::Solo;
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

// A verdict said, and the drill over: a FAIL runs no later step.
template <class... Args>
void End(Outcome o, const char* fmt, Args... args) {
    coop::rig_verdict::Say(kTag, o, fmt, args...);
    g_phase = Phase::Done;
}

// One level-placed piece of the current world, as the drill reads it.
struct Item {
    void*        actor;
    std::wstring cls;
    std::wstring key;
    bool         bound;  // the actor holds a Building row
};

bool Persistent(void* actor) {
    void* level = R::OuterOf(actor);
    void* owner = level ? R::OuterOf(level) : nullptr;
    return owner && owner == ue_wrap::world_identity::CurrentWorld();
}

bool IsPoster(const std::wstring& cls) { return cls.rfind(L"poster", 0) == 0; }  // poster_C and the level's poster_c

void CollectItem(void* ctx, void* actor, void*) {
    if (!Persistent(actor)) return;
    const std::wstring cls = R::ClassNameOf(actor);
    if (cls != L"customWall_C" && !IsPoster(cls)) return;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    const bool bound = eid != coop::element::kInvalidId && coop::element::BuildingMirrors().Get(eid) != nullptr;
    static_cast<std::vector<Item>*>(ctx)->push_back(
        Item{actor, cls, ue_wrap::prop::GetInteractableKeyString(actor), bound});
}

struct Census {
    std::vector<Item> items;
    int               walls = 0;
    int               posters = 0;
};

bool Collect(Census& c) {
    c.items.clear();
    if (!coop::building_enrol::WalkLivePieces(&CollectItem, &c.items)) return false;
    c.walls = c.posters = 0;
    for (const Item& i : c.items) (IsPoster(i.cls) ? c.posters : c.walls)++;
    return true;
}

// The first unbound item, or null.
const Item* FirstUnbound(const Census& c) {
    for (const Item& i : c.items)
        if (!i.bound) return &i;
    return nullptr;
}

void AtSettledFirstJoin() {
    Census c;
    if (!Collect(c)) {
        End(Outcome::Invalid, "the client's world could not be walked at the end op");
        return;
    }
    if (c.walls != 1 || c.posters != 5) {
        End(Outcome::Invalid, "the client's world is not a New Game's: %d level wall(s) and %d level poster(s), expected 1 and 5",
            c.walls, c.posters);
        return;
    }
    if (const Item* bad = FirstUnbound(c)) {
        End(Outcome::Fail, "j1: the client's %s key '%s' holds no host Building row at the end op of the host's replay",
            Narrow(bad->cls).c_str(), Narrow(bad->key).c_str());
        return;
    }
    PS::Mark("bjd-ok-1");
    UE_LOGI("building-join: j1 ok -- the level wall and the five posters are bound to host rows");
    UE_LOGI("building-join: client life 1 done");
    g_phase = Phase::Done;
}

void AtSettledRejoin() {
    if (!g_pre) return;  // INVALID was said at the ready edge
    void* standing = nullptr;
    if (coop::prop_key_index::ResolveIn(coop::prop_key_index::Lane::Building, g_posterKey, &standing) ==
            coop::prop_key_index::Read::Hit &&
        standing && R::IsLive(standing)) {
        End(Outcome::Fail,
            "j2: the poster '%s' the host destroyed after the capture still stands at the rejoined client's end op",
            Narrow(g_posterKey).c_str());
        return;
    }
    UE_LOGI("building-join: j2 ok -- the poster the host lost after the capture is gone from the rejoined client");
    Census c;
    if (!Collect(c)) {
        End(Outcome::Invalid, "the rejoined client's world could not be walked at the end op");
        return;
    }
    if (c.walls != 1 || c.posters != 4) {
        End(Outcome::Fail, "j3: the rejoined client holds %d level wall(s) and %d level poster(s), expected 1 and 4", c.walls,
            c.posters);
        return;
    }
    if (const Item* bad = FirstUnbound(c)) {
        End(Outcome::Fail, "j3: the rejoined client's %s key '%s' holds no host Building row at the end op",
            Narrow(bad->cls).c_str(), Narrow(bad->key).c_str());
        return;
    }
    PS::Mark("bjd-ok-2");
    UE_LOGI("building-join: j3 ok -- the wall and the four other posters stand, bound");
    g_phase = Phase::Done;
}

// The host's wait for its peer's word, polled; a bound says INVALID.
void HostStep(uint64_t now) {
    if (now - g_polledMs < kPollMs) return;
    g_polledMs = now;
    std::string text;
    if (g_phase == Phase::Waiting) {
        if (!PS::Peek("bjd-ok-1", text)) return;
        UE_LOGI("building-join: the client's first join adopted the level pieces");
        g_phase = Phase::HostLife2;
        g_phaseMs = now;
        return;
    }
    if (g_phase == Phase::HostLife2) {
        if (PS::Peek("bjd-ok-2", text)) {
            End(Outcome::Pass, "the host's level pieces are bound on a joiner, and a piece lost after the capture is deleted by name");
            return;
        }
        if (now - g_phaseMs >= kRejoinBoundMs)
            End(Outcome::Invalid, "no word of the rejoined client's end op within %llu s",
                static_cast<unsigned long long>(kRejoinBoundMs / 1000));
    }
}

}  // namespace

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::building_join_drill);
        if (v == "green") return Arm::Green;
        if (v == "enrol_off") return Arm::EnrolOff;
        if (v == "adopt_off") return Arm::AdoptOff;
        if (v == "gone_off") return Arm::GoneOff;
        return Arm::Off;
    }();
    return arm;
}

void Init() {
    if (!Armed() || g_tried) return;
    g_tried = true;
    if (!PS::Begin(kTag)) {  // says its own INVALID line
        g_phase = Phase::Done;
        return;
    }
    UE_LOGI("building-join: signal clock started, dir='%s'", PS::Dir().c_str());
}

void NoteCaptured(int slot) {
    if (!Armed() || !g_tried || g_phase == Phase::Done) return;
    if (++g_captures != 2) return;  // the first capture is the first join's; the rejoin's is the second
    Census c;
    if (!Collect(c)) {
        End(Outcome::Invalid, "the host's world could not be walked to stage the loss");
        return;
    }
    for (const Item& i : c.items) {
        if (!IsPoster(i.cls) || !coop::building_enrol::WireableKey(i.key)) continue;
        ue_wrap::engine::DestroyActor(i.actor);
        PS::Mark(kPosterSignal, Narrow(i.key));
        UE_LOGI("building-join: STAGED slot=%d poster '%ls' key='%ls' destroyed on the host after the capture of slot %d's "
                "world; the rejoiner's copy of it must be deleted by name", slot, i.cls.c_str(), i.key.c_str(), slot);
        return;
    }
    End(Outcome::Invalid, "the host holds no keyed level poster to lose");
}

void NoteWorldReady() {
    if (!Armed() || !g_tried || g_phase == Phase::Done || LifeOf() != 2) return;
    std::string text;
    if (!PS::Peek(kPosterSignal, text)) {
        End(Outcome::Invalid, "no staging signal from the host at the rejoined client's ready edge");
        return;
    }
    g_posterKey.assign(text.begin(), text.end());
    void* held = nullptr;
    if (coop::prop_key_index::ResolveIn(coop::prop_key_index::Lane::Building, g_posterKey, &held) !=
        coop::prop_key_index::Read::Hit) {
        End(Outcome::Invalid,
            "the rejoined client holds no poster '%s' at its ready edge: its world was cut after the host lost it, so there "
            "is nothing to delete", text.c_str());
        return;
    }
    g_pre = true;
    UE_LOGI("building-join: the rejoined client holds the poster '%s' before the host's replay", text.c_str());
}

void NoteSettled() {
    if (!Armed() || !g_tried || g_phase == Phase::Done) return;
    if (LifeOf() == 1) AtSettledFirstJoin();
    else AtSettledRejoin();
}

void Tick(coop::net::Session& session) {
    if (!Armed() || g_phase == Phase::Done) return;
    void* world = ue_wrap::world_identity::CurrentWorld();
    if (!world || ue_wrap::world_identity::CurrentWorldKind() != ue_wrap::world_identity::WorldKind::Gameplay) return;
    const Role role = RoleOf(session);
    if (!g_armed) {
        g_armed = true;
        UE_LOGI("building-join: armed role=%s life=%d", role == Role::Host ? "host" : role == Role::Client ? "client" : "solo",
                LifeOf());
    }
    if (role == Role::Solo) {
        End(Outcome::Invalid, "a host and a client run this drill: this process has no role");
        return;
    }
    if (role == Role::Host) HostStep(coop::net::NowMs());
}

}  // namespace coop::dev::building_join_drill
