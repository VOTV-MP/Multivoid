// coop/dev/wolfgang_drill.cpp -- see coop/dev/wolfgang_drill.h.

#include "coop/dev/wolfgang_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_world_enum.h"  // DrainPendingExSpawns
#include "coop/dev/births_red.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/world/shared_births.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/active_events.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::wolfgang_drill {
namespace {

namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace WI = ue_wrap::world_instances;
using ue_wrap::FVector;

constexpr wchar_t kHead[] = L"centipedeHead_C";
constexpr wchar_t kYoung[] = L"wolfgangJr_C";
constexpr wchar_t kParent[] = L"parentWolfgang_C";
constexpr wchar_t kSpawner[] = L"antibreatherSPawner_C";
constexpr wchar_t kFood[] = L"prop_food_pumpkin_C";
constexpr float   kViewCm = 10000.f;    // how near this camera its view loop counts the event
constexpr float   kYoungScale = 0.25f;  // and their size
constexpr int     kLeastBody = 5;       // fewer segments than this is no body
constexpr float   kStepCm = 75.f;       // what the graph keeps between two segments, times the head's size
constexpr float   kLinkCm = 250.f;      // a segment farther than this from the one before it is torn off the chain
constexpr float   kReachCm = 1500.f;    // how far the head's own graph looks for food
constexpr int     kHuntWaits = 400;     // looks at the host's hunt before it says INVALID
constexpr DWORD   kSettleMs = 1000;

int Standing(const wchar_t* cls) { return WI::ForEach(cls, [](void*, void*) {}, nullptr); }
int Segments() { return Standing(L"centipedeSegmet_C") + Standing(L"centipedeSegmet_jr_C"); }
int Heads() { return Standing(kHead) + Standing(kYoung); }

void* HeadOf(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Npc); }

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// What one machine holds of one head: its segments, the widest gap between two of them (the head the first), the
// narrowest between two segments, its target, the food it has eaten and whether its view loop sees this camera.
struct Body {
    int   links = 0;
    float gap = 0.f;
    float least = 1.0e9f;
    void* target = nullptr;
    int32_t eats = 0;
    bool  rendered = false;
    float scale = 0.f;
};

float Apart(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool Look(void* head, Body& out) {
    static R::InstanceOffset s_segment(L"segment");
    static R::InstanceOffset s_target(L"Target");
    static R::InstanceOffset s_eats(L"eats");
    static R::InstanceOffset s_rendered(L"rendered");
    const int32_t at = head ? s_segment.Of(head) : -1;
    const int32_t targetAt = head ? s_target.Of(head) : -1;
    FVector last{};
    if (at < 0 || targetAt < 0 || !E::TryGetActorLocation(head, last)) return false;
    ue_wrap::field_io::TArrayView list{};
    std::memcpy(&list, static_cast<const uint8_t*>(head) + at, sizeof(list));
    for (int32_t i = 0; list.data && i < list.num; ++i) {
        void* link = nullptr;
        std::memcpy(&link, list.data + static_cast<size_t>(i) * sizeof(void*), sizeof(void*));
        FVector here{};
        if (!link || !R::IsLive(link) || !E::TryGetActorLocation(link, here)) continue;  // the first entry is empty
        const float apart = Apart(here, last);
        out.gap = (std::max)(out.gap, apart);
        if (out.links > 0) out.least = (std::min)(out.least, apart);
        last = here;
        ++out.links;
    }
    const auto* const bytes = static_cast<const uint8_t*>(head);
    std::memcpy(&out.target, bytes + targetAt, sizeof(out.target));
    if (const int32_t eatsAt = s_eats.Of(head); eatsAt >= 0) std::memcpy(&out.eats, bytes + eatsAt, sizeof(out.eats));
    if (const int32_t seenAt = s_rendered.Of(head); seenAt >= 0) out.rendered = bytes[seenAt] != 0;
    out.scale = E::GetActorScale3D(head).X;
    return true;
}

// The segments are born in a heap at the head; its own tick then pulls each one out to the graph's step behind the one
// before it, so a chain with no two segments nearer than half that step has been pulled out.
bool Linked(const Body& body) { return body.links < 2 || body.least >= kStepCm * 0.5f * body.scale; }

// ---- the guest ----

int32_t g_eventsWithout = -1;  // this machine's running events less the first copy's own, once it was seen to hold one

// Whether this machine's event list names `head`: the copy counted its event by this camera. Game thread.
bool HoldsEvent(void* head) {
    ue_wrap::active_events::Senders held{};
    if (!head || !ue_wrap::active_events::EnsureResolved() || !ue_wrap::active_events::ReadSenders(held)) return false;
    for (int32_t i = 0; held.data && i < held.num; ++i)
        if (held.data[i] == head) return true;
    return false;
}

// `ok links gap scale heads segments events`, the copy of `eid` once it and the host's `count` heads stand here and its
// chain is pulled out. A copy's begin play runs inside its spawn, so every segment it will have is there when it is
// found. One head alone is read once its view loop has seen a camera within its reach, the run that counts the event;
// `events` is -1 while the camera is farther, for it walks where it likes. A copy with no body never starts that loop
// and is read at once.
std::string See(uint32_t eid, int count) {
    if (!TU::Poll("Wolfgang's copy", 30, [&] { return HeadOf(eid) != nullptr && Heads() >= count; }))
        return TU::Text("INVALID the host's Wolfgang %u and its %d heads never stood on the guest", eid, count);
    Body body;
    bool there = false;
    int heads = 0, segments = 0;
    int event = 0;
    const bool ready = TU::Poll("the copy's chain", 30, [&] {
        body = {};
        there = Look(HeadOf(eid), body);
        if (!there || !Linked(body)) return false;
        FVector at{};
        const bool inReach = E::TryGetActorLocation(HeadOf(eid), at) && Apart(at, E::GetCameraLocation()) <= kViewCm;
        if (count == 1 && body.links >= kLeastBody && inReach && !body.rendered) return false;
        heads = Heads();
        segments = Segments();
        event = HoldsEvent(HeadOf(eid)) ? 1 : inReach ? 0 : -1;
        int32_t running = 0;
        if (event > 0 && g_eventsWithout < 0 && ue_wrap::active_events::ReadCount(running)) g_eventsWithout = running - 1;
        return true;
    });
    if (!there) return "INVALID the copy could not be read";
    if (!ready)
        return TU::Text("INVALID the copy's chain was not pulled out, or its view loop never saw the camera: "
                        "%d segments, the narrowest gap %.0f cm", body.links, body.least);
    return TU::Text("ok %d %.0f %.3f %d %d %d", body.links, body.gap, body.scale, heads, segments, event);
}

// Whether a pumpkin stands within the head's own reach of `head`. Game thread.
bool FoodBeside(void* head) {
    void* food[16] = {};
    const int32_t n = WI::Find(kFood, food, 16);
    FVector at{}, here{};
    if (!head || !E::TryGetActorLocation(head, at)) return false;
    for (int32_t i = 0; i < n; ++i)
        if (E::TryGetActorLocation(food[i], here) && Apart(at, here) <= kReachCm) return true;
    return false;
}

// The copy watched with the food beside it until the host says its own Wolfgang's hunt is over (the command's abort
// mark): the copy may take no target.
std::string Hunt(int n, uint32_t eid) {
    const std::string closed = TU::AbortName(n);
    bool read = false, beside = false, over = false, hunts = false;
    TU::Poll("the host's hunt to end", 90, [&] {
        std::string mark;
        over = PS::Peek(closed.c_str(), mark);  // before the look, so that one look follows the mark
        Body body;
        if (!Look(HeadOf(eid), body)) return over;
        read = true;
        beside = beside || FoodBeside(HeadOf(eid));
        hunts = body.target != nullptr;
        return hunts || over;
    });
    if (hunts) return "FAIL the guest's copy hunts food by itself";
    if (!read) return "INVALID the copy could not be read";
    if (!over) return "INVALID the host's hunt never ended";
    return beside ? "ok" : "INVALID the host's food never stood beside the guest's copy";
}

// This machine's own cave spawner told to bear a Wolfgang. It keeps what it bore in `brether`, read in the same task: one
// born where the cave leaves no room is ended by the engine at once.
std::string Cave() {
    static R::InstanceOffset s_bore(L"brether");
    bool ran = false, held = false, bore = false;
    int before = 0, after = 0;
    uint32_t refusedBefore = 0, refused = 0;
    TU::OnGT([&] {
        void* spawner = nullptr;
        if (WI::Find(kSpawner, &spawner, 1) < 1) return;
        void* const fn = R::FindFunction(R::ClassOf(spawner), L"cencipede");
        const int32_t at = s_bore.Of(spawner);
        const auto holds = [&] {
            void* one = nullptr;
            std::memcpy(&one, static_cast<const uint8_t*>(spawner) + at, sizeof(one));
            return one != nullptr;
        };
        if (!fn || at < 0) return;
        held = holds();
        before = Heads();
        refusedBefore = coop::shared_births::RefusalsOf(kHead);
        ran = R::CallFunction(spawner, fn, nullptr);
        bore = holds();
    });
    if (!ran) return "INVALID the guest's cave spawner did not run";
    ::Sleep(kSettleMs);
    TU::OnGT([&] {
        after = Heads();
        refused = coop::shared_births::RefusalsOf(kHead) - refusedBefore;
    });
    if (held) return "INVALID the guest's cave spawner held a creature before the step";
    UE_LOGI("wolfgang: the guest's cave bore %d, heads %d then %d, refused %u", bore ? 1 : 0, before, after, refused);
    if (bore || after > before) return "FAIL the guest's cave bore a Wolfgang of its own";
    return refused ? "ok" : "INVALID the spawner ran and bore nothing to refuse";
}

// The command's own mark is a file and the copies' ends are packets, with no order between the two: a copy still here
// at the bound is INVALID.
std::string Gone() {
    int left = 0;
    int32_t running = -1;
    if (!TU::Poll("the copies to go", 20, [&] {
            if (Heads() != 0) return false;
            // A copy's end runs inside its destroy: what it takes with it is gone in the task that finds it gone.
            left = Segments();
            ue_wrap::active_events::ReadCount(running);
            return true;
        }))
        return "INVALID the guest's copies never went";
    if (left) return TU::Text("FAIL %d segments stayed when the copies went", left);
    if (running > g_eventsWithout)
        return TU::Text("FAIL %d events run where %d did without Wolfgang", running, g_eventsWithout);
    return "ok";
}

std::string RunCommand(int n, const std::string& command) {
    const size_t gap = command.find(' ');
    const std::string verb = command.substr(0, gap);
    char* rest = nullptr;
    const uint32_t eid =
        gap == std::string::npos ? 0u : static_cast<uint32_t>(std::strtoul(command.c_str() + gap, &rest, 10));
    if (verb == "see") return See(eid, rest ? std::atoi(rest) : 0);
    if (verb == "hunt") return Hunt(n, eid);
    if (verb == "cave") return Cave();
    if (verb == "gone") return Gone();
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

// ---- the host ----

// `cls` stood `cm` ahead of `of` through the game's spawn, its births drained. Null when it did not stand. Game thread.
void* Stand(const wchar_t* cls, void* of, float cm) {
    FVector at{};
    if (!DS::PlaceAhead(of, cm, at)) return nullptr;
    void* actor = nullptr;
    {
        const coop::dev::births_red::InStep step;
        actor = coop::dev::spawn_npc::SpawnAt(cls, at);
    }
    coop::npc_world_enum::DrainPendingExSpawns();
    return actor;
}

// The guest's view of `eid` against the host's: as many segments, one behind the other, at the same size. `count` is how
// many heads stand on the host.
bool SameBody(uint32_t eid, int count, const char* what, int* eventsOut = nullptr) {
    std::string text;
    if (TU::Ask(TU::Text("see %u %d", eid, count), 90, text) != TU::Answer::Ok) return false;
    Body host, guest;
    int heads = 0, segments = 0, hostSegments = 0;
    int events = 0;
    if (std::sscanf(text.c_str(), "%d %f %f %d %d %d", &guest.links, &guest.gap, &guest.scale, &heads, &segments,
                    &events) != 6)
        return TU::Invalid("the guest's answer does not read: %s", text.c_str()), false;
    if (eventsOut) *eventsOut = events;
    bool mine = false;
    TU::OnGT([&] {
        mine = Look(HeadOf(eid), host);
        hostSegments = Segments();
    });
    if (!mine || host.links < kLeastBody)
        return TU::Invalid("the host's %s holds %d segments", what, host.links), false;
    UE_LOGI("wolfgang: %hs: host %d segments, widest gap %.0f cm, scale %.3f, %d in all; guest %d, %.0f cm, %.3f, %d in "
            "all, %d heads, event %d", what, host.links, host.gap, host.scale, hostSegments, guest.links, guest.gap,
            guest.scale, segments, heads, events);
    if (heads != count) return TU::Fail("the guest has %d heads where the host has %d", heads, count), false;
    if (guest.links != host.links || segments != hostSegments)
        return TU::Fail("the guest's %s has %d segments, the host's %d", what, guest.links, host.links), false;
    if (guest.gap > kLinkCm)
        return TU::Fail("the guest's %s is torn: two segments stand %.0f cm apart", what, guest.gap), false;
    if (count == 1 && events == 0) return TU::Fail("the guest's camera beside Wolfgang counts no event"), false;
    if (std::fabs(guest.scale - host.scale) > 0.01f)
        return TU::Fail("the guest's %s is %.3f in size, the host's %.3f", what, guest.scale, host.scale), false;
    return true;
}

// Wolfgang stood on the host and seen whole on the guest. Its id, or 0 with the verdict said.
uint32_t BodyStep(ue_wrap::CachedObjRef& head) {
    TU::StepIs("body");
    int before = 0;
    uint32_t eid = 0;
    TU::OnGT([&] {
        before = Heads();
        if (before == 0) head.Set(Stand(kHead, DS::Puppet(), 1000.f));
        eid = EidOf(head.Get());
    });
    if (before != 0) return TU::Invalid("the host's world already holds %d", before), 0;
    if (!head.Get()) return TU::Invalid("Wolfgang did not spawn"), 0;
    if (!eid) return TU::Fail("the host's Wolfgang is not shared: no guest sees it"), 0;
    int events = 0;
    if (!SameBody(eid, 1, "Wolfgang", &events)) return 0;
    if (events < 0) return TU::Invalid("the guest's camera is too far from Wolfgang to count its event"), 0;
    TU::StepPassed();
    return eid;
}

// The host's own Wolfgang goes for the food put ahead of it, and the guest watches its copy until the food is eaten. A
// hunt given up does not end the watch: the game's own thinks again. The eating comes well after the target is taken, so the copy's own half-second
// think has its turn; the target taken is not the end of the watch.
bool HuntStep(uint32_t eid) {
    TU::StepIs("hunt");
    ue_wrap::CachedObjRef food;
    int32_t ateBefore = 0;
    TU::OnGT([&] {
        Body host;
        FVector at{};
        if (Look(HeadOf(eid), host)) ateBefore = host.eats;
        if (DS::PlaceAhead(HeadOf(eid), 800.f, at)) food.Set(ue_wrap::item_spawn::Spawn(kFood, at));
    });
    if (!food.Get()) return TU::Invalid("the food did not spawn"), false;
    bool hunted = false, ate = false, over = false;
    int waited = 0;
    std::string text;
    const int asked = TU::Send(TU::Text("hunt %u", eid));
    const TU::Answer answer = TU::Await(
        asked, 120, text,
        [&] {
            TU::OnGT([&] {
                Body host;
                if (!Look(HeadOf(eid), host)) return;
                const bool after = food.Get() && host.target == food.Get();
                hunted = hunted || after;
                ate = host.eats > ateBefore;
                over = ate;
            });
            return over;
        },
        [&] {
            if (!over && ++waited == kHuntWaits)
                TU::Invalid("the host's Wolfgang %hs", hunted ? "hunted and never ate" : "neither hunted nor ate");
        });
    TU::OnGT([&] {
        if (void* const left = food.Get()) E::DestroyActor(left);
    });
    if (answer != TU::Answer::Ok) return TU::Invalid("the watch of the copy was not answered"), false;
    UE_LOGI("wolfgang: the host's ate the food");
    TU::StepPassed();
    return true;
}

bool CaveStep() {
    TU::StepIs("cave");
    if (!TU::Asked("cave", 60)) return false;
    TU::StepPassed();
    return true;
}

// A Wolfgang born where a parent stands bears its brood in its begin play: eight where there is room for eight, and the
// game leaves out each one whose place is taken.
bool YoungStep(ue_wrap::CachedObjRef& parent, ue_wrap::CachedObjRef& mother) {
    TU::StepIs("young");
    TU::OnGT([&] {
        parent.Set(Stand(kParent, DS::Puppet(), 1500.f));
        if (parent.Get()) mother.Set(Stand(kHead, DS::Puppet(), 1500.f));
    });
    if (!parent.Get() || !mother.Get()) return TU::Invalid("the parent or its Wolfgang did not spawn"), false;
    std::vector<uint32_t> young;
    int heads = 0;
    TU::OnGT([&] {
        coop::npc_world_enum::DrainPendingExSpawns();
        heads = Heads();
        WI::ForEach(kYoung, [](void* ctx, void* one) { static_cast<std::vector<uint32_t>*>(ctx)->push_back(EidOf(one)); },
                    &young);
    });
    if (young.empty()) return TU::Invalid("the host's Wolfgang bore no young"), false;
    UE_LOGI("wolfgang: the host's bore %d young", static_cast<int>(young.size()));
    // Every one shared first: the guest waits for all the host's heads before it reads one.
    if (std::find(young.begin(), young.end(), 0u) != young.end())
        return TU::Fail("a young one on the host is not shared"), false;
    for (const uint32_t eid : young) {
        if (!SameBody(eid, heads, "young one")) return false;
        Body one;
        TU::OnGT([&] { Look(HeadOf(eid), one); });
        if (std::fabs(one.scale - kYoungScale) > 0.01f)
            return TU::Invalid("the host's young one is %.3f in size", one.scale), false;
    }
    TU::StepPassed();
    return true;
}

bool EndStep(const std::vector<const ue_wrap::CachedObjRef*>& actors) {
    TU::StepIs("end");
    TU::OnGT([&] {
        for (const ue_wrap::CachedObjRef* const one : actors)
            if (void* const actor = one->Get()) E::DestroyActor(actor);  // a mother's own end takes its young with it
    });
    if (!TU::Poll("the host's to go", 20, [] { return Heads() == 0; }))
        return TU::Invalid("the host's own did not go"), false;
    if (!TU::Asked("gone", 60)) return false;
    TU::StepPassed();
    return true;
}

void Play() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    ue_wrap::CachedObjRef head, parent, mother;
    const uint32_t eid = BodyStep(head);
    if (!eid || !HuntStep(eid) || !CaveStep() || !YoungStep(parent, mother) ||
        !EndStep({&head, &parent, &mother}))
        return;
    TU::PassAll();
}

void Join() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp()) return;
    TU::StepIs("join");
    ue_wrap::CachedObjRef head;
    bool early = false;
    uint32_t eid = 0;
    TU::OnGT([&] {
        early = !DS::Puppet() && Heads() == 0;
        if (early) head.Set(Stand(kHead, PL::Registry::Get().Local(), 600.f));
        eid = EidOf(head.Get());
    });
    if (!early) return TU::Invalid("a guest or a Wolfgang was there before the drill's");
    if (!head.Get()) return TU::Invalid("Wolfgang did not spawn");
    if (!eid) return TU::Fail("the host's Wolfgang has no element");
    if (!DS::GuestAlive() || !SameBody(eid, 1, "standing Wolfgang")) return;
    TU::StepPassed();
    TU::PassAll();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveEnum(coop::config_registry::rows::wolfgang_drill);
    if (arm == "off") return 0;
    TU::Open("wolfgang", "wolfgang");
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, "", [] {}, &RunCommand);
    else if (arm == "play")
        Play();
    else
        Join();
    return 0;
}

}  // namespace coop::dev::wolfgang_drill
