// coop/dev/erie_drill_carry.cpp -- the Erie drill's carry arm: does a guest see the thing the host's Erie stole in its hand,
// and see it gone at the throw. See coop/dev/erie_drill.h.
//
// The host lays a hold and a cheese, and the client reads the cheese mirror's mesh. The host's Erie steals by its own
// thirty-second timer; the drill moves the cheese into its reach, names it as the thing to steal and runs the body that
// timer runs (getStolen). Once the host's Erie holds it at its hand the client judges its copy: the same mesh, at the hand.
// The host then runs the Erie's own throw, and the client judges its copy's hand empty.

#include "erie_drill_detail.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <cmath>

namespace coop::dev::erie_drill::detail {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;

namespace {

constexpr coop::element::ElementType kPropType = coop::element::ElementType::Prop;
constexpr float kAtHandCm = 1.f;   // the carried mesh's place relative to what it hangs from, at the end of its way

bool Run(void* erie, const wchar_t* function) {
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(erie), function));
    return pf.valid() && ue_wrap::Call(erie, pf);
}

// The mesh the thing in the Erie's hand shows (null when none does: a copy is hidden, not emptied), and how far it
// hangs from its place. False when it cannot be read.
bool Hand(void* erie, void*& mesh, float& away) {
    void* const component = ObjectOf(erie, L"stealMesh");
    bool visible = false;
    if (!component || !E::ReadStaticMesh(component, mesh) || !E::ReadComponentVisible(component, visible)) return false;
    if (!visible) mesh = nullptr;
    const ue_wrap::FVector at = E::GetComponentRelativeLocation(component);
    away = std::hypot(at.X, at.Y, at.Z);
    return true;
}

enum class HS { Start, WaitNamed, WaitCheese, WaitReady, WaitHand, WaitHeld, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;
uint32_t g_hostEid = 0;
void* g_cheese = nullptr;   // the laid cheese, read only through its element id once it has one
uint32_t g_cheeseEid = 0;

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

// HOST: the cheese in the Erie's reach, named as the thing to steal, and the timer's body run.
// False once it said INVALID.
bool Steal(void* erie, void* cheese) {
    const auto no = [](const char* why) { Invalid("%s", why); return false; };
    ue_wrap::FVector at{};
    if (BoolOf(erie, L"isCarrying")) return no("the host's Erie already carries a thing of its own choosing");
    if (!E::TryGetActorLocation(erie, at) || !E::SetActorLocation(cheese, at) ||
        !ue_wrap::field_io::WriteObjectProperty(erie, L"steal", cheese) || !Run(erie, L"getStolen"))
        return no("the host's Erie could not be given the cheese to steal");
    if (!BoolOf(erie, L"isCarrying") || R::IsLive(cheese)) return no("the host's Erie did not take the cheese");
    return true;
}

enum class CSt { WaitReady, WaitWord, WaitHeld, WaitThrown, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
uint32_t g_eid = 0;
void* g_wanted = nullptr;   // the cheese mirror's mesh

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

}  // namespace

void CarryHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        if (!LayProp(L"prop_erieHold_C")) return Invalid("the Erie hold did not spawn");
        HostGo(HS::WaitNamed);
        return;
    case HS::WaitNamed: {
        const Counted n = CountLiving();
        if (!n.eid) {
            g_hostWait.Late("nothing with an element id stood where it was laid");
            return;
        }
        g_hostEid = n.eid;
        g_cheese = LayPropAt(L"prop_food_cheese_C", kAheadCm, 150.f);
        if (!g_cheese) return Invalid("the cheese did not spawn");
        return HostGo(HS::WaitCheese);
    }
    case HS::WaitCheese: {
        if (!R::IsLive(g_cheese)) return Invalid("the laid cheese left the host's world before it had an element id");
        const EL::ElementId id = EL::Registry::Get().EidForActor(g_cheese);
        if (id == EL::kInvalidId) {
            g_hostWait.Late("the laid cheese never got an element id");
            return;
        }
        g_cheeseEid = static_cast<uint32_t>(id);
        Say(s, kData | g_hostEid);
        Say(s, kData | g_cheeseEid);
        Fact("named the Erie as eid %u and the cheese as eid %u", g_hostEid, g_cheeseEid);
        return HostGo(HS::WaitReady);
    }
    case HS::WaitReady: {
        if (!Heard(kReady)) {
            g_hostWait.Late("the client never read its copies", kBoundMs * 2);
            return;
        }
        void* const erie = MirrorOf(g_hostEid, kErieType);
        void* const cheese = MirrorOf(g_cheeseEid, kPropType);
        if (!erie || !cheese) return Invalid("the host's Erie or cheese is gone before the steal");
        if (!Steal(erie, cheese)) return;
        Fact("the host's Erie took the cheese");
        return HostGo(HS::WaitHand);
    }
    case HS::WaitHand: {
        void* const erie = MirrorOf(g_hostEid, kErieType);
        void* mesh = nullptr;
        float away = 0.f;
        if (!erie || !Hand(erie, mesh, away)) return Invalid("the host's Erie or its hand did not read");
        if (!mesh || away >= kAtHandCm) {
            g_hostWait.Late("the stolen thing never reached the host's Erie's hand");
            return;
        }
        Say(s, kGo);
        return HostGo(HS::WaitHeld);
    }
    case HS::WaitHeld: {
        if (!Heard(kActed)) {
            g_hostWait.Late("the client never judged the carried thing", kBoundMs * 2);
            return;
        }
        void* const erie = MirrorOf(g_hostEid, kErieType);
        if (!erie || !Run(erie, L"throw")) return Invalid("the host's Erie could not throw");
        if (BoolOf(erie, L"isCarrying")) return Invalid("the host's Erie still carries after its own throw");
        Fact("the host's Erie threw it");
        return HostGo(HS::WaitVerdict);
    }
    case HS::WaitVerdict:
        g_hostWait.Late("the client never said its verdict", kBoundMs * 2);
        return;
    }
}

void CarryClientTick(coop::net::Session& s) {
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        return ClientGo(CSt::WaitWord);
    case CSt::WaitWord: {
        g_eid = NamedEid();
        uint32_t cheeseEid = 0;
        void* const cheese = DataWord(1, cheeseEid) ? MirrorOf(cheeseEid, kPropType) : nullptr;
        void* mesh = nullptr;
        if (!g_eid || !MirrorOf(g_eid, kErieType) || !cheese ||
            !E::ReadStaticMesh(E::GetStaticMeshComponent(cheese), mesh) || !mesh) {
            g_clientWait.Late("the host's Erie and cheese never stood here with a mesh", kBoundMs * 2);
            return;
        }
        g_wanted = mesh;
        Say(s, kReady);
        return ClientGo(CSt::WaitHeld);
    }
    case CSt::WaitHeld: {
        void* const copy = MirrorOf(g_eid, kErieType);
        if (!copy) return Invalid("the mirrored Erie left this client's world before it was judged");
        if (!Heard(kGo) || !BoolOf(copy, L"isCarrying")) {
            g_clientWait.Late("the copy was never said to carry", kBoundMs * 2);
            return;
        }
        void* mesh = nullptr;
        float away = 0.f;
        if (!Hand(copy, mesh, away)) return Invalid("the copy's hand did not read");
        if (!mesh) {
            g_c = CSt::Done;
            return Fail("the copy carries with nothing in its hand");
        }
        if (mesh != g_wanted) {
            g_c = CSt::Done;
            return Fail("the copy holds another mesh than the stolen thing's");
        }
        Say(s, kActed);
        return ClientGo(CSt::WaitThrown);
    }
    case CSt::WaitThrown: {
        void* const copy = MirrorOf(g_eid, kErieType);
        if (!copy) return Invalid("the mirrored Erie left this client's world before the throw");
        if (BoolOf(copy, L"isCarrying")) {
            g_clientWait.Late("the copy was never said to have thrown", kBoundMs * 2);
            return;
        }
        void* mesh = nullptr;
        float away = 0.f;
        if (!Hand(copy, mesh, away)) return Invalid("the copy's hand did not read");
        g_c = CSt::Done;
        if (mesh) return Fail("a mesh stayed in the copy's hand after the throw");
        return Pass("the copy held the stolen thing's mesh, and none after the throw");
    }
    case CSt::Done:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
