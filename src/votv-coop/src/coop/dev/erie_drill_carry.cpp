// coop/dev/erie_drill_carry.cpp -- the Erie drill's carry arm: does a guest see the host's Erie carry what it stole, and
// see it stop at the throw. See coop/dev/erie_drill.h.
//
// The host lays a hold. Its Erie steals by its own thirty-second timer; the drill lays a cheese in its reach, names it as
// the thing to steal and runs the body that timer runs (getStolen). The arms go up on a timeline (the animation's
// `carrying`, 0 to 1); the thing itself is not seen in the hand in the game either, since the Erie looks for its row name
// in the record's strings and a prop keeps it in the names. Once the host's arms are up the client judges its copy: they
// were told to go up before that word, so they have run as long. The host then runs the Erie's own throw, and judges the
// same way down.

#include "erie_drill_detail.h"

#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

namespace coop::dev::erie_drill::detail {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

namespace {

constexpr float kUp = 0.99f, kDown = 0.01f;   // the host's arms are all the way up, or down
constexpr float kHalf = 0.5f;                 // the copy's, told a moment before: past the middle of their way

bool Run(void* erie, const wchar_t* function) {
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(erie), function));
    return pf.valid() && ue_wrap::Call(erie, pf);
}

// How far up the Erie's arms are, 0 to 1; negative when it cannot be read.
float Arms(void* erie) {
    void* const anim = ObjectOf(erie, L"anim");
    return anim && R::IsLive(anim) ? FloatOf(anim, L"carrying") : -1.f;
}

// HOST: a cheese in the Erie's reach, named as the thing to steal, and the timer's body run. Null when it carries it, else
// why not.
const char* Steal(void* erie) {
    if (BoolOf(erie, L"isCarrying")) return "the host's Erie already carries a thing of its own choosing";
    void* const cheese = LayPropAt(L"prop_food_cheese_C", kAheadCm, 150.f);
    ue_wrap::FVector at{};
    if (!cheese || !E::TryGetActorLocation(erie, at) || !E::SetActorLocation(cheese, at) ||
        !ue_wrap::field_io::WriteObjectProperty(erie, L"steal", cheese) || !Run(erie, L"getStolen"))
        return "the host's Erie could not be given a cheese to steal";
    if (!BoolOf(erie, L"isCarrying") || R::IsLive(cheese)) return "the host's Erie did not take the cheese";
    void* mesh = nullptr;
    if (!E::ReadStaticMesh(ObjectOf(erie, L"stealMesh"), mesh)) return "the host's Erie's hand did not read";
    if (mesh) return "the host's Erie shows what it stole: a guest should see it too, and no look carries it";
    return nullptr;
}

enum class HS { Start, WaitNamed, WaitReady, WaitUp, WaitJudged, WaitDown, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;
uint32_t g_hostEid = 0;

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

enum class CSt { WaitReady, WaitWord, WaitUp, WaitDown, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
uint32_t g_eid = 0;

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

}  // namespace

void CarryHostTick(coop::net::Session& s) {
    void* const erie = g_hostEid ? MirrorOf(g_hostEid, kErieType) : nullptr;
    if (g_hostEid && !erie && g_h != HS::WaitVerdict) return Invalid("the host's Erie is gone before the arm was over");
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        if (!LayProp(L"prop_erieHold_C")) return Invalid("the Erie hold did not spawn");
        return HostGo(HS::WaitNamed);
    case HS::WaitNamed: {
        const Counted n = CountLiving();
        if (!n.eid) {
            g_hostWait.Late("nothing with an element id stood where it was laid");
            return;
        }
        g_hostEid = n.eid;
        Say(s, kData | g_hostEid);
        Fact("named the Erie as eid %u", g_hostEid);
        return HostGo(HS::WaitReady);
    }
    case HS::WaitReady:
        if (!Heard(kReady)) {
            g_hostWait.Late("the client never bound its copy", kBoundMs * 2);
            return;
        }
        if (const char* const why = Steal(erie)) return Invalid("%s", why);
        Fact("the host's Erie took the cheese, and shows nothing in its hand");
        return HostGo(HS::WaitUp);
    case HS::WaitUp:
        if (Arms(erie) < kUp) {
            g_hostWait.Late("the host's Erie never had its arms up");
            return;
        }
        Say(s, kGo);
        Fact("the host's Erie has its arms up");
        return HostGo(HS::WaitJudged);
    case HS::WaitJudged:
        if (!Heard(kActed)) {
            g_hostWait.Late("the client never judged the carrying", kBoundMs * 2);
            return;
        }
        if (!Run(erie, L"throw")) return Invalid("the host's Erie could not throw");
        if (BoolOf(erie, L"isCarrying")) return Invalid("the host's Erie still carries after its own throw");
        Fact("the host's Erie threw it");
        return HostGo(HS::WaitDown);
    case HS::WaitDown: {
        const float arms = Arms(erie);
        if (arms < 0.f || arms > kDown) {
            g_hostWait.Late("the host's Erie never had its arms down again");
            return;
        }
        Say(s, kAgain);
        return HostGo(HS::WaitVerdict);
    }
    case HS::WaitVerdict:
        g_hostWait.Late("the client never said its verdict", kBoundMs * 2);
        return;
    }
}

void CarryClientTick(coop::net::Session& s) {
    void* const copy = g_eid ? MirrorOf(g_eid, kErieType) : nullptr;
    if (g_eid && !copy && g_c != CSt::Done) return Invalid("the mirrored Erie left this client's world before it was judged");
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        return ClientGo(CSt::WaitWord);
    case CSt::WaitWord: {
        const uint32_t eid = NamedEid();
        if (!eid || !MirrorOf(eid, kErieType)) {
            g_clientWait.Late("the host's Erie never stood here as a mirror", kBoundMs * 2);
            return;
        }
        g_eid = eid;
        Say(s, kReady);
        return ClientGo(CSt::WaitUp);
    }
    case CSt::WaitUp: {
        if (!Heard(kGo)) {
            g_clientWait.Late("the host never said that its Erie carries", kBoundMs * 2);
            return;
        }
        const float arms = Arms(copy);
        if (arms < 0.f) return Invalid("the copy's animation did not read");
        Fact("the copy says carrying %d, its arms %.2f", BoolOf(copy, L"isCarrying") ? 1 : 0, arms);
        if (!BoolOf(copy, L"isCarrying") || arms < kHalf) {
            g_c = CSt::Done;
            return Fail("the copy's arms hang (%.2f) while the host's Erie carries", arms);
        }
        Say(s, kActed);
        return ClientGo(CSt::WaitDown);
    }
    case CSt::WaitDown: {
        if (!Heard(kAgain)) {
            g_clientWait.Late("the host never said that its Erie threw", kBoundMs * 2);
            return;
        }
        const float arms = Arms(copy);
        g_c = CSt::Done;
        if (BoolOf(copy, L"isCarrying") || arms > kHalf)
            return Fail("the copy's arms are still up (%.2f) after the host's Erie threw", arms);
        return Pass("the copy's arms went up with the host's Erie's, and down after its throw");
    }
    case CSt::Done:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
