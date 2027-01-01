// coop/props/prop_act_families.cpp -- see coop/props/prop_act_families.h.

#include "coop/props/prop_act_families.h"

#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

namespace coop::prop_act_families {
namespace {

// The table is built on first use, so a registrar of any file runs against a constructed table whatever the order of the
// static initialisers.
struct Table {
    const Family* entries[kMaxFamilies] = {};
    size_t count = 0;
    size_t watchCount = 0;
    size_t refused = 0;
    bool installed = false;
};

// The classes a family's target is, by name: a state family's, or a stateless family's `targetClasses`; null names none.
const wchar_t* const* NamesOf(const Family& f) { return f.stateKind != 0 ? f.stateClasses : f.targetClasses; }

// The classes of each family as the class set resolves them: the named classes and every loaded descendant, sorted by class
// pointer. A set is built whole and never changed once published: written on the game thread, read on any.
struct Member {
    void* cls;
    std::wstring name;
};
struct ClassSets {
    std::vector<Member> members[kMaxFamilies];   // by the family's place in the table
};
std::atomic<const ClassSets*> g_sets{nullptr};
// A replaced set is kept until no reader holds it: a reader (the births' class test among them) counts itself in
// before it loads the published set and out after it has read it, and the game thread frees the retired sets each
// tick while the count is zero. A reader that counted in after the swap loaded the new set, and one that loaded the
// old set is still counted in.
std::atomic<uint32_t> g_readers{0};
std::vector<const ClassSets*> g_retired;
// The names the last resolution could not find: a class that has not loaded answers null, and finishing moves no number, so
// these are asked again each second (an unannounced state, so a poll), and the sets are rebuilt when one answers.
struct Missing {
    const wchar_t* name;
};
std::vector<Missing> g_missing;
// The resolution as it grows, game thread only: the named classes that resolved, the sets built from them, and how far into the
// class index's log (the classes in the order they were listed) the sets have looked. A class listed since is looked at alone; a
// class unlisted, or a name that resolved late, starts the resolution over.
ClassSets g_work;
void* g_bases[kMaxFamilies][kMaxStateClasses];
size_t g_nBases[kMaxFamilies] = {};
size_t g_cursor = 0;
std::vector<size_t> g_unloaded;   // log positions of classes listed before they finished loading
uint64_t g_unlistVersion = ~0ull, g_retryAtMs = 0;
bool g_overlapSaid[kMaxFamilies] = {};

Table& Tab() {
    static Table t;
    return t;
}

size_t NameCount(const wchar_t* const* names) {
    size_t n = 0;
    while (names && names[n]) ++n;
    return n;
}

// Whether two level families name one class: the registration refuses the later one.
bool NamesOverlap(const Family& a, const Family& b) {
    for (const wchar_t* const* x = a.stateClasses; x && *x; ++x)
        for (const wchar_t* const* y = b.stateClasses; y && *y; ++y)
            if (std::wcscmp(*x, *y) == 0) return true;
    return false;
}

const Member* FindMember(const std::vector<Member>& sorted, void* cls) {
    const auto it = std::lower_bound(sorted.begin(), sorted.end(), cls, [](const Member& m, void* c) { return m.cls < c; });
    return it != sorted.end() && it->cls == cls ? &*it : nullptr;
}

}  // namespace

// The pointers a family's apply mode dereferences on the host or the client; a null one is a crash on a peer's ask.
bool IsComplete(const Family& f) {
    if (f.acceptReport && !f.aspect) return false;   // a client's report is an aspect's alone
    if (f.aspect) {   // a state of any element with no verb: its own snapshot stands where the class sweep would
        if (f.apply != Apply::None || f.stateKind == 0 || f.stateClasses || f.targetClasses || f.event) return false;
        if (f.watchCount != 0 && !f.watches) return false;
        if (!f.read || !f.write || !f.valid || !f.snapshotVisit) return false;
        if (f.judge || f.wanted || f.ignoresReservation || f.ignoresHold || f.onReply || f.replyBytes || f.onReplyBytes) return false;
        if (f.reachPoint || f.onRefused) return false;
        return !f.runVerb && !f.commitWord && !f.applyAtGrant && !f.applyAtCommit && !f.aborted && !f.applyHostRun;
    }
    if (f.snapshotVisit) return false;   // a class family's snapshot is the class sweep
    if (f.apply == Apply::None) {   // a state with no verb: everything a peer's ask or a grant would call is refused
        if (f.watchCount != 0 && !f.watches) return false;
        if (f.stateKind == 0 || !f.stateClasses || !f.stateClasses[0] || !f.read || !f.write || !f.valid) return false;
        if (NameCount(NamesOf(f)) > kMaxStateClasses) return false;
        if (f.judge || f.wanted || f.ignoresReservation || f.ignoresHold || f.onReply || f.replyBytes || f.onReplyBytes) return false;
        if (f.reachPoint || f.onRefused) return false;
        return !f.runVerb && !f.commitWord && !f.applyAtGrant && !f.applyAtCommit && !f.aborted && !f.applyHostRun;
    }
    if (!f.judge || (f.watchCount != 0 && !f.watches)) return false;
    if (f.stateKind != 0 && (!f.stateClasses || !f.stateClasses[0] || !f.read || !f.write || !f.valid)) return false;
    if (f.event && f.stateKind == 0) return false;   // an event is a kind of state
    if (NameCount(NamesOf(f)) > kMaxStateClasses) return false;
    if (f.wanted && f.apply != Apply::HostRun) return false;   // a wanted state is told by the host's own run of the verb
    if (f.ignoresReservation && f.apply == Apply::AtCommit) return false;   // a commit needs the reservation it ends
    if (f.ignoresHold && f.apply == Apply::AtCommit) return false;   // a commit is a hold of its own
    if ((f.onReply || f.replyBytes || f.onReplyBytes) && f.apply != Apply::HostRun) return false;   // the other modes answer through their own replay or commit
    if (f.apply == Apply::AtGrant) return f.applyAtGrant != nullptr;
    if (f.apply == Apply::HostRun) return f.applyHostRun != nullptr;
    return f.runVerb && f.commitWord && f.applyAtCommit && f.aborted;
}

Registrar::Registrar(const Family& family) {
    Table& t = Tab();
    if (!IsComplete(family)) {
        ++t.refused;
        const size_t names = NameCount(NamesOf(family));
        if (names > kMaxStateClasses)
            UE_LOGE("prop_act_families: family %u (%s) refused -- it names %zu classes and the cap is %zu",
                    static_cast<unsigned>(family.id), family.name, names, kMaxStateClasses);
        else
            UE_LOGE("prop_act_families: family %u (%s) refused -- a pointer its apply mode or its state needs is null",
                    static_cast<unsigned>(family.id), family.name);
        return;
    }
    if (t.count >= kMaxFamilies || Find(family.id)) {
        ++t.refused;
        UE_LOGE("prop_act_families: family %u (%s) refused -- the table is full or the byte is taken",
                static_cast<unsigned>(family.id), family.name);
        return;
    }
    if (family.stateKind != 0 && FindState(family.stateKind)) {
        ++t.refused;
        UE_LOGE("prop_act_families: family %u (%s) refused -- the state kind %u is taken", static_cast<unsigned>(family.id),
                family.name, static_cast<unsigned>(family.stateKind));
        return;
    }
    if (family.stateKind != 0 && !family.event) {   // a class has one LEVEL family, decided here by names; events stand beside it
        for (size_t i = 0; i < t.count; ++i) {
            if (t.entries[i]->stateKind == 0 || t.entries[i]->event || !NamesOverlap(*t.entries[i], family)) continue;
            ++t.refused;
            UE_LOGE("prop_act_families: family %u (%s) refused -- it names a class family %u (%s) names", static_cast<unsigned>(family.id),
                    family.name, static_cast<unsigned>(t.entries[i]->id), t.entries[i]->name);
            return;
        }
    }
    t.entries[t.count++] = &family;
    t.watchCount += family.watchCount;
}

const Family* Find(uint8_t family) {
    const Table& t = Tab();
    for (size_t i = 0; i < t.count; ++i)
        if (t.entries[i]->id == family) return t.entries[i];
    return nullptr;
}

size_t RefusedCount() { return Tab().refused; }

size_t IndexOf(uint8_t family) {
    const Table& t = Tab();
    for (size_t i = 0; i < t.count; ++i)
        if (t.entries[i]->id == family) return i;
    return kMaxFamilies;
}

const Family* FindState(uint8_t stateKind) {
    if (stateKind == 0) return nullptr;
    const Table& t = Tab();
    for (size_t i = 0; i < t.count; ++i)
        if (t.entries[i]->stateKind == stateKind) return t.entries[i];
    return nullptr;
}

namespace {

// A class added to a family's working set, in place; false when it is there already, or when it is a level family's and an
// earlier level family holds it (a class has one level family, whose descendants the names do not show: said once).
bool AddMember(size_t i, void* cls, const wchar_t* name) {
    const Table& t = Tab();
    const Family& f = *t.entries[i];
    if (f.stateKind != 0 && !f.event) {
        for (size_t g = 0; g < i; ++g) {
            if (t.entries[g]->stateKind == 0 || t.entries[g]->event || !FindMember(g_work.members[g], cls)) continue;
            if (!g_overlapSaid[i]) {
                g_overlapSaid[i] = true;
                UE_LOGE("prop_act_families: family %u (%s) does not hold %ls -- an earlier level family's classes hold it (said once)",
                        static_cast<unsigned>(f.id), f.name, name);
            }
            return false;
        }
    }
    std::vector<Member>& m = g_work.members[i];
    const auto at = std::lower_bound(m.begin(), m.end(), cls, [](const Member& a, void* c) { return a.cls < c; });
    if (at != m.end() && at->cls == cls) return false;
    m.insert(at, Member{cls, name});
    return true;
}

// The resolution from nothing: each family's names asked of the class index, and the named classes that answered are the sets'
// first members; the log is then read from its start.
void Restart() {
    namespace OI = ue_wrap::object_index;
    const Table& t = Tab();
    g_work = ClassSets{};
    g_missing.clear();
    g_unloaded.clear();
    g_cursor = 0;
    for (size_t i = 0; i < kMaxFamilies; ++i) g_nBases[i] = 0;
    for (size_t i = 0; i < t.count; ++i) {
        size_t j = 0;
        for (const wchar_t* const* name = NamesOf(*t.entries[i]); name && *name && j < kMaxStateClasses; ++name, ++j) {
            void* const base = OI::ClassByName(*name);
            if (!base) {
                g_missing.push_back(Missing{*name});
                continue;
            }
            g_bases[i][g_nBases[i]++] = base;
            AddMember(i, base, *name);
        }
    }
}

// One class the index listed: a member of each family whose named classes it descends from. True when a set grew.
bool VisitListed(void* cls) {
    const Table& t = Tab();
    std::wstring name;
    bool grew = false;
    for (size_t i = 0; i < t.count; ++i) {
        if (g_nBases[i] == 0 || !ue_wrap::reflection::IsDescendantOfAny(cls, g_bases[i], g_nBases[i])) continue;
        if (name.empty()) name = ue_wrap::reflection::ToString(ue_wrap::reflection::NameOf(cls));
        grew = AddMember(i, cls, name.c_str()) || grew;
    }
    return grew;
}

// The classes the index has listed since the cursor, each looked at once: the log only grows, so a class that loaded since is
// all there is to read. A class listed before its super chain is linked is kept and looked at again each tick, until it is.
bool ScanLog() {
    namespace OI = ue_wrap::object_index;
    bool grew = false;
    for (size_t k = 0; k < g_unloaded.size();) {
        bool loaded = false;
        void* const cls = OI::ClassLogAt(g_unloaded[k], &loaded);
        if (cls && !loaded) {
            ++k;
            continue;
        }
        if (cls) grew = VisitListed(cls) || grew;
        g_unloaded.erase(g_unloaded.begin() + static_cast<std::ptrdiff_t>(k));
    }
    const size_t size = OI::ClassLogSize();
    for (size_t pos = g_cursor; pos < size; ++pos) {
        bool loaded = false;
        void* const cls = OI::ClassLogAt(pos, &loaded);
        if (!cls) continue;
        if (!loaded) g_unloaded.push_back(pos);
        else grew = VisitListed(cls) || grew;
    }
    g_cursor = size;
    return grew;
}

// The working sets, copied and published by one swap. The set they replace is kept until no reader holds it.
void Publish() {
    const ClassSets* const old = g_sets.exchange(new ClassSets(g_work));
    if (old) g_retired.push_back(old);
}

void FreeRetired() {
    if (g_retired.empty() || g_readers.load() != 0) return;
    for (const ClassSets* s : g_retired) delete s;
    g_retired.clear();
}

}  // namespace

void RefreshStateClasses() {
    namespace OI = ue_wrap::object_index;
    FreeRetired();
    const uint64_t unlistV = OI::ClassUnlistVersion();
    bool restart = unlistV != g_unlistVersion;   // a class unloaded: what was resolved may point at it
    if (!restart && g_missing.empty() && g_unloaded.empty() && g_cursor >= OI::ClassLogSize()) return;
    if (!restart && !g_missing.empty()) {
        // A class that had not loaded answers null and finishing moves no number: asked again each second, for the names that were
        // missing alone, and the resolution starts over when one answers.
        const uint64_t now = coop::net::NowMs();
        if (now >= g_retryAtMs) {
            g_retryAtMs = now + 1000;
            for (const Missing& m : g_missing) restart = restart || OI::ClassByName(m.name) != nullptr;
        }
    }
    g_unlistVersion = unlistV;
    bool grew = false;
    if (restart) {
        Restart();
        grew = true;
    }
    if (ScanLog() || grew) Publish();
}

const Family* StateFamilyOfClass(void* cls) {
    if (!cls) return nullptr;
    // Any thread: counted in before the published set is loaded and out after it was read, so the game thread frees no set a
    // reader holds.
    g_readers.fetch_add(1);
    const ClassSets* const sets = g_sets.load();
    const Family* found = nullptr;
    if (sets) {
        const Table& t = Tab();
        for (size_t i = 0; i < t.count && !found; ++i)
            if (t.entries[i]->stateKind != 0 && !t.entries[i]->event && FindMember(sets->members[i], cls)) found = t.entries[i];
    }
    g_readers.fetch_sub(1);
    return found;
}

std::vector<std::wstring> ResolvedClassNames(const Family& family) {
    std::vector<std::wstring> out;
    const ClassSets* const sets = g_sets.load(std::memory_order_acquire);
    const size_t i = IndexOf(family.id);
    if (!sets || i >= kMaxFamilies) return out;
    for (const Member& m : sets->members[i]) out.push_back(m.name);
    return out;
}

std::wstring ResolvedClassName(const Family& family, void* cls) {
    const ClassSets* const sets = g_sets.load(std::memory_order_acquire);
    const size_t i = IndexOf(family.id);
    const Member* const m = sets && cls && i < kMaxFamilies ? FindMember(sets->members[i], cls) : nullptr;
    return m ? m->name : std::wstring();
}

bool InStateClasses(const Family& family, void* actor) {
    if (!NamesOf(family)) return true;
    if (!actor || !ue_wrap::reflection::IsLive(actor)) return false;
    RefreshStateClasses();
    void* const cls = ue_wrap::reflection::ClassOf(actor);
    const ClassSets* const sets = g_sets.load(std::memory_order_acquire);
    const size_t i = IndexOf(family.id);
    return cls && sets && i < kMaxFamilies && FindMember(sets->members[i], cls) != nullptr;
}

const Family* StateFamilyOf(void* actor) {
    if (!actor || !ue_wrap::reflection::IsLive(actor)) return nullptr;
    RefreshStateClasses();
    return StateFamilyOfClass(ue_wrap::reflection::ClassOf(actor));
}

size_t StateFamilyCount() {
    const Table& t = Tab();
    size_t n = 0;
    for (size_t i = 0; i < t.count; ++i)
        if (t.entries[i]->stateKind != 0) ++n;
    return n;
}

const Family& StateFamilyAt(size_t i) {
    const Table& t = Tab();
    for (size_t f = 0; f < t.count; ++f) {
        if (t.entries[f]->stateKind == 0) continue;
        if (i == 0) return *t.entries[f];
        --i;
    }
    return *t.entries[0];   // unreachable for i < StateFamilyCount()
}

size_t WatchCount() { return Tab().watchCount; }

const WatchDef& WatchAt(size_t i) {
    const Table& t = Tab();
    for (size_t f = 0; f < t.count; ++f) {
        if (i < t.entries[f]->watchCount) return t.entries[f]->watches[i];
        i -= t.entries[f]->watchCount;
    }
    return t.entries[0]->watches[0];   // unreachable for i < WatchCount()
}

void OnRelease(uint8_t slot) {
    const Table& t = Tab();
    for (size_t i = 0; i < t.count; ++i)
        if (t.entries[i]->onRelease) t.entries[i]->onRelease(slot);
}

void OnPeerGone(uint8_t slot) {
    const Table& t = Tab();
    for (size_t i = 0; i < t.count; ++i)
        if (t.entries[i]->onPeerGone) t.entries[i]->onPeerGone(slot);
}

void OnDisconnect() {
    const Table& t = Tab();
    for (size_t i = 0; i < t.count; ++i)
        if (t.entries[i]->onDisconnect) t.entries[i]->onDisconnect();
}

void InstallFamilies() {
    Table& t = Tab();
    if (t.installed) return;
    t.installed = true;
    for (size_t i = 0; i < t.count; ++i)
        if (t.entries[i]->install) t.entries[i]->install();
}

bool SharedTarget(void* actor, coop::element::ElementType type, coop::element::ElementId& eid) {
    namespace EL = coop::element;
    eid = EL::Registry::Get().EidForActor(actor);
    const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    return el && el->IsMirror() && el->GetType() == type;
}

bool NotBoundYet(void* actor, void* inWorld) {
    namespace EL = coop::element;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    if (eid != EL::kInvalidId && EL::Registry::Get().Get(eid)) return false;
    if (coop::net_pump::IsInAnnouncedWorld(inWorld)) return false;
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    return !key.empty() && key != L"None";
}

}  // namespace coop::prop_act_families
