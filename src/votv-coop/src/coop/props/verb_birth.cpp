// coop/props/verb_birth.cpp -- see coop/props/verb_birth.h.

#include "coop/props/verb_birth.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <unordered_set>

namespace coop::verb_birth {
namespace {

namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowBroken, "verb_birth", nullptr, L"broken", AnyClass);
// A mining hit: the veins (the iron vein inherits the coal vein's) and the two crystals that drop their ore by it.
UE_FACT_FN(kRowMinedCoal, "verb_birth", L"prop_coalVein_C", L"damageByPlayer", Declared);
UE_FACT_FN(kRowMinedRad, "verb_birth", L"prop_radCrystal_C", L"damageByPlayer", Declared);
UE_FACT_FN(kRowMinedQuartz, "verb_birth", L"prop_radCrystal_quartz_C", L"damageByPlayer", Declared);
// A dough ball shaped by a hit: its products.
UE_FACT_FN(kRowShapedDough, "verb_birth", L"prop_doughball_C", L"damageByPlayer", Declared);
UE_FACT_FN(kRowAction, "verb_birth", nullptr, L"actionOptionIndex", AnyClass);
UE_FACT_FN(kRowUsedOn, "verb_birth", nullptr, L"playerUsedOn", AnyClass);
UE_FACT_FN(kRowSlice, "verb_birth", nullptr, L"slice", AnyClass);
UE_FACT_FN(kRowFuel, "verb_birth", nullptr, L"gascanFuel", AnyClass);
UE_FACT_FN(kRowGrab, "verb_birth", nullptr, L"playerGrabbed", AnyClass);
// A plank's cut by a held saw: its two halves.
UE_FACT_FN(kRowPlankCut, "verb_birth", L"customPlank_C", L"Cut", Declared);
constexpr int kTag = 0x56424930;   // 'VBI0'
const ue_wrap::facts::Function* const kRows[] = {&kRowBroken, &kRowMinedCoal, &kRowMinedRad, &kRowMinedQuartz, &kRowShapedDough, &kRowAction, &kRowUsedOn, &kRowSlice, &kRowFuel, &kRowGrab, &kRowPlankCut};

coop::net::Session* g_session = nullptr;
bool g_watched = false;
uintptr_t g_bit = 0;
std::unordered_set<void*> g_marked;   // the verb functions whose bodies this lane has marked

// A shared prop: a mirror of the host's prop element, not a copy of this client's own.
bool SharedProp(void* o) {
    if (!o || !R::IsLive(o) || !ue_wrap::prop::IsDescendantOfProp(o)) return false;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(o);
    const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    return el && el->IsMirror() && el->GetType() == EL::ElementType::Prop;
}

sg::Verdict OnVerbPre(const sg::Call& c) {
    if (c.tag != kTag || !g_bit || !g_session || !g_session->connected() || g_session->role() != coop::net::Role::Client)
        return sg::Verdict::Run;
    if (coop::prop_act_request::internal::ReplayInProgress() || !SharedProp(c.object)) return sg::Verdict::Run;
    sg::MarkScope(c, g_bit);
    g_marked.insert(c.function);
    return sg::Verdict::Run;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    g_bit = sg::ScopeBitFor(&g_marked);
    if (!g_bit) {
        UE_LOGE("verb_birth: no scope bit -- a client's verb on a shared prop makes its births there alone");
        return;
    }
    for (const ue_wrap::facts::Function* row : kRows)
        if (!sg::WatchName(*row, kTag, &OnVerbPre, nullptr))
            UE_LOGE("verb_birth: the watch on %ls was refused", row->Name());
}

bool InVerb() {
    // A honey jar's granted eat, replayed here: the clean jar it leaves (replaceProp) is no hand's, and the host's jar only
    // ends at the commit.
    if (void* const t = coop::prop_act_request::internal::ReplayTarget();
        t && R::IsLive(t) && R::NameEquals(R::NameOf(R::ClassOf(t)), L"prop_jar_honey_C"))
        return true;
    if (!g_bit) return false;
    for (void* fn : g_marked)
        if (sg::ScopeBits(fn) & g_bit) return true;
    return false;
}

}  // namespace coop::verb_birth
