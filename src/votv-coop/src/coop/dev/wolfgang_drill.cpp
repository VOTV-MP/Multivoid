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
constexpr int     kBrood = 8;           // the young a Wolfgang bears where a parent stands
constexpr float   kYoungScale = 0.25f;  // and their size
constexpr int     kLeastBody = 5;       // fewer segments than this is no body
constexpr float   kLinkCm = 250.f;      // a segment this near the one before it is linked: the graph keeps them 75 cm apart
constexpr DWORD   kSettleMs = 1000;

int Standing(const wchar_t* cls) { return WI::ForEach(cls, [](void*, void*) {}, nullptr); }
int Segments() { return Standing(L"centipedeSegmet_C") + Standing(L"centipedeSegmet_jr_C"); }
int Heads() { return Standing(kHead) + Standing(kYoung); }

void* HeadOf(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Npc); }

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// What one machine holds of one head: its segments, the widest gap between two of them (the head the first), and
// whether it has a target.
struct Body {
    int   links = 0;
    float gap = 0.f;
    int   target = 0;
    float scale = 0.f;
};

bool Look(void* head, Body& out) {
    static R::InstanceOffset s_segment(L"segment");
    static R::InstanceOffset s_target(L"Target");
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
        const float dx = here.X - last.X, dy = here.Y - last.Y, dz = here.Z - last.Z;
        out.gap = (std::max)(out.gap, std::sqrt(dx * dx + dy * dy + dz * dz));
        last = here;
        ++out.links;
    }
    void* target = nullptr;
    std::memcpy(&target, static_cast<const uint8_t*>(head) + targetAt, sizeof(target));
    out.target = target ? 1 : 0;
    out.scale = E::GetActorScale3D(head).X;
    return true;
}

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

// `ok links gap scale heads segments events`, the copy of `eid` once it stands and its body has settled.
std::string See(uint32_t eid) {
    if (!TU::Poll("Wolfgang's copy", 30, [&] { return HeadOf(eid) != nullptr; }))
        return TU::Text("FAIL the host's Wolfgang %u never stood on the guest", eid);
    ::Sleep(3 * kSettleMs);  // its segments are born in one heap and pulled out behind it
    Body body;
    bool there = false;
    int heads = 0, segments = 0;
    bool event = false;
    TU::OnGT([&] {
        there = Look(HeadOf(eid), body);
        heads = Heads();
        segments = Segments();
        event = HoldsEvent(HeadOf(eid));
        int32_t running = 0;
        if (event && g_eventsWithout < 0 && ue_wrap::active_events::ReadCount(running)) g_eventsWithout = running - 1;
    });
    if (!there) return "INVALID the copy could not be read";
    return TU::Text("ok %d %.0f %.3f %d %d %d", body.links, body.gap, body.scale, heads, segments, event ? 1 : 0);
}

// The copy watched for `seconds` with food by it: it may take no target.
std::string Hunt(uint32_t eid) {
    if (!TU::Poll("the food by the copy", 20, [] { return Standing(kFood) > 0; }))
        return "INVALID the host's food never came to the guest";
    bool read = false;
    const bool hunts = TU::Poll("the copy to hunt", 8, [&] {
        Body body;
        if (!Look(HeadOf(eid), body)) return false;
        read = true;
        return body.target != 0;
    });
    if (!read) return "INVALID the copy could not be read";
    return hunts ? "FAIL the guest's copy hunts food by itself" : "ok";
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

std::string Gone() {
    if (!TU::Poll("the copies to go", 20, [] { return Heads() == 0; })) return "FAIL a copy outlived the host's";
    ::Sleep(kSettleMs);
    int left = 0;
    int32_t running = -1;
    TU::OnGT([&] {
        left = Segments();
        ue_wrap::active_events::ReadCount(running);
    });
    if (left) return TU::Text("FAIL %d segments stayed when the copies went", left);
    if (running > g_eventsWithout)
        return TU::Text("FAIL %d events run where %d did without Wolfgang", running, g_eventsWithout);
    return "ok";
}

std::string RunCommand(int, const std::string& command) {
    const size_t gap = command.find(' ');
    const std::string verb = command.substr(0, gap);
    const uint32_t eid =
        gap == std::string::npos ? 0u : static_cast<uint32_t>(std::strtoul(command.c_str() + gap, nullptr, 10));
    if (verb == "see") return See(eid);
    if (verb == "hunt") return Hunt(eid);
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
bool SameBody(uint32_t eid, int count, const char* what) {
    std::string text;
    if (TU::Ask(TU::Text("see %u", eid), 60, text) != TU::Answer::Ok) return false;
    Body host, guest;
    int heads = 0, segments = 0, hostSegments = 0;
    int events = 0;
    if (std::sscanf(text.c_str(), "%d %f %f %d %d %d", &guest.links, &guest.gap, &guest.scale, &heads, &segments,
                    &events) != 6)
        return TU::Invalid("the guest's answer does not read: %s", text.c_str()), false;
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
    if (!SameBody(eid, 1, "Wolfgang")) return 0;
    TU::StepPassed();
    return eid;
}

bool HuntStep(uint32_t eid) {
    TU::StepIs("hunt");
    ue_wrap::CachedObjRef food;
    TU::OnGT([&] {
        FVector at{};
        if (DS::PlaceAhead(HeadOf(eid), 800.f, at)) food.Set(ue_wrap::item_spawn::Spawn(kFood, at));
    });
    if (!food.Get()) return TU::Invalid("the food did not spawn"), false;
    if (!TU::Asked(TU::Text("hunt %u", eid), 60)) return false;
    Body host;
    bool eaten = false;
    TU::OnGT([&] {
        eaten = !food.Get();
        Look(HeadOf(eid), host);
        if (void* const left = food.Get()) E::DestroyActor(left);
    });
    UE_LOGI("wolfgang: the host's %hs", eaten ? "ate the food" : host.target ? "hunts the food" : "found no way to it");
    TU::StepPassed();
    return true;
}

bool CaveStep() {
    TU::StepIs("cave");
    if (!TU::Asked("cave", 60)) return false;
    TU::StepPassed();
    return true;
}

// A Wolfgang born where a parent stands bears its brood in its begin play.
bool YoungStep(ue_wrap::CachedObjRef& parent, ue_wrap::CachedObjRef& mother) {
    TU::StepIs("young");
    TU::OnGT([&] {
        parent.Set(Stand(kParent, DS::Puppet(), 1500.f));
        if (parent.Get()) mother.Set(Stand(kHead, DS::Puppet(), 1500.f));
    });
    if (!parent.Get() || !mother.Get()) return TU::Invalid("the parent or its Wolfgang did not spawn"), false;
    TU::Poll("the brood", 10, [] { return Standing(kYoung) >= kBrood; });
    std::vector<uint32_t> young;
    int heads = 0;
    TU::OnGT([&] {
        coop::npc_world_enum::DrainPendingExSpawns();
        heads = Heads();
        WI::ForEach(kYoung, [](void* ctx, void* one) { static_cast<std::vector<uint32_t>*>(ctx)->push_back(EidOf(one)); },
                    &young);
    });
    if (static_cast<int>(young.size()) != kBrood)
        return TU::Invalid("the host's Wolfgang bore %d young", static_cast<int>(young.size())), false;
    for (const uint32_t eid : young) {
        if (!eid) return TU::Fail("a young one on the host is not shared"), false;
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
