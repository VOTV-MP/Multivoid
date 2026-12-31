// coop/creatures/npc_mirror_brain.cpp -- see coop/creatures/npc_mirror_brain.h. The mark, the watches, the host's show
// marks, the death seam's end of a mirror and the dispatch to a family's presentation setup; the families' rows, with
// their lists of entries, are npc_mirror_families.cpp.

#include "coop/creatures/npc_mirror_brain.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/murderfur_red.h"  // [dev] the murder kerfur drill's red arm
#include "coop/dev/omega_red.h"      // [dev] the red arms of the kerfur Omega's copy
#include "coop/dev/show_red.h"       // [dev] the drill's red arm
#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "npc_mirror_families.h"  // src-local: the families' rows and the lookups over them
#include "npc_mirror_omega.h"     // src-local: SetUp, which names the kerfur Omega's rows
#include "npc_mirror_setups.h"    // src-local: the count AdoptedKickSkips reads

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/obj_keyed_cache.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>

namespace coop::npc_mirror_brain {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;

// ---- The mark ----

// A fixed open-addressed table, linear probing, no tombstones (a removal shifts the chain back). A mark is the actor's
// SlotId (index -1 empty). A mark of a dead world matches nothing, its slot holding another serial, so no world change
// empties the table: a live mirror stays marked.
constexpr size_t kMarkSlots = 512;  // a power of two: Home takes the hash's top nine bits
using Mark = R::SlotId;
Mark g_marks[kMarkSlots];

size_t Home(int32_t index) { return (static_cast<uint32_t>(index) * 2654435761u) >> 23; }

void ClearMarks() {
    for (Mark& m : g_marks) m = Mark{};
}

Mark* Find(int32_t index) {
    if (index < 0) return nullptr;
    size_t i = Home(index);
    for (size_t n = 0; n < kMarkSlots; ++n, i = (i + 1) & (kMarkSlots - 1)) {
        if (g_marks[i].index == index) return &g_marks[i];
        if (!g_marks[i].Valid()) return nullptr;
    }
    return nullptr;
}

// False when every slot holds another actor.
bool Insert(R::SlotId slot) {
    size_t i = Home(slot.index);
    for (size_t n = 0; n < kMarkSlots; ++n, i = (i + 1) & (kMarkSlots - 1)) {
        Mark& m = g_marks[i];
        if (m.index == slot.index) {  // a recycled slot's old mark
            m = slot;
            return true;
        }
        if (!m.Valid()) {
            m = slot;
            return true;
        }
    }
    return false;
}

// Empty the slot `hole` and move back each later entry of the chain whose home lies at or before the hole.
void EraseAt(size_t hole) {
    constexpr size_t kMask = kMarkSlots - 1;
    size_t j = hole;
    for (size_t n = 1; n < kMarkSlots; ++n) {
        j = (j + 1) & kMask;
        if (!g_marks[j].Valid()) break;
        const size_t home = Home(g_marks[j].index);
        if (((j - home) & kMask) >= ((j - hole) & kMask)) {
            g_marks[hole] = g_marks[j];
            hole = j;
        }
    }
    g_marks[hole] = Mark{};
}

// Drop every mark whose slot no longer holds its serial.
void DropStale() {
    Mark live[kMarkSlots];
    size_t kept = 0;
    for (const Mark& m : g_marks)
        if (m.Valid() && R::IsSlotStill(R::ObjectAt(m.index), m)) live[kept++] = m;
    ClearMarks();
    for (size_t i = 0; i < kept; ++i) Insert(live[i]);
}

// ---- The watches ----

// A watch's tag is this base plus the row of its family, so a call names its row at once.
constexpr int kTagBase = 0x4D504D00;  // 'MPM' and the row

// What changes at run time of the watch on a family's graph, by the family's row; a row with no graph has no watch.
struct Watch {
    R::ParamOffset entryParam{L"EntryPoint"};  // EntryPoint in this graph's frame
    bool           liveSeen = false;           // the gate has the name resolved and the watch enabled
    bool           liveWarned = false;
};
Watch g_watches[kFamilyCount];
uint32_t g_setUps[kFamilyCount];  // [dev] the mirrors each row set up

// [dev] mirror_brain_red names the one class whose graph watch a run leaves unregistered, so that class's mirror keeps
// every decision and its drill must see it act on its own.
bool LeftOutByRedArm(const ue_wrap::facts::Function& graph, const std::string& red) {
    if (red.empty() || std::wstring(red.begin(), red.end()) != graph.Class()) return false;
    UE_LOGW("npc_mirror_brain: [dev] mirror_brain_red -- the %ls graph watch is left out", graph.Class());
    return true;
}

// What the watches refused: each (graph, entry) pair counted, and said once.
struct Refusal {
    size_t   row;
    int32_t  entry;
    uint32_t count;
};
constexpr size_t kMaxRefusals = 64;
Refusal  g_refusals[kMaxRefusals];
size_t   g_refusalCount = 0;
uint32_t g_refusalsUnlisted = 0;
bool     g_unlistedSaid = false;

void NoteRefused(size_t row, int32_t entry) {
    for (size_t i = 0; i < g_refusalCount; ++i) {
        if (g_refusals[i].row == row && g_refusals[i].entry == entry) {
            ++g_refusals[i].count;
            return;
        }
    }
    if (g_refusalCount < kMaxRefusals) {
        g_refusals[g_refusalCount++] = Refusal{row, entry, 1};
        UE_LOGI("npc_mirror_brain: %ls mirror entry %d refused", kFamilies[row].graph->Class(), entry);
        return;
    }
    ++g_refusalsUnlisted;
    if (!g_unlistedSaid) {
        g_unlistedSaid = true;
        UE_LOGW("npc_mirror_brain: more than %zu distinct refused entries -- the rest are counted, not listed",
                kMaxRefusals);
    }
}

int32_t EntryOf(Watch& w, const sg::Call& call) {
    const int32_t off = w.entryParam.Of(call.function);
    int32_t entry = -1;
    if (off >= 0 && call.locals) std::memcpy(&entry, call.locals + off, sizeof(entry));
    return entry;
}

bool Listed(const int32_t* entries, size_t count, int32_t entry) {
    for (size_t i = 0; i < count; ++i)
        if (entries[i] == entry) return true;
    return false;
}

bool Allowed(const Family& f, int32_t entry) { return Listed(f.allowed, f.count, entry); }

// ---- The host's side of the same table (the show marks) ----

bool            g_showMarks = false;
int             g_markUsers = 0;
uintptr_t       g_runBit = 0;    // every graph run of a host creature of a parked family
uintptr_t       g_shownBit = 0;  // and of those, each the copy does not play
HostRunListener g_hostRunListener = nullptr;
HostRunListener    g_showBegin = nullptr;
HostRunEndListener g_showEnd = nullptr;
BirthWaitsFn       g_birthWaits = nullptr;

// A host's own creature that has its element, or will once the drain enrols its birth: the ones whose copies stand on
// the guests.
bool IsHostCreature(void* actor) {
    EL::Registry& registry = EL::Registry::Get();
    EL::Element* const el = registry.Get(registry.EidForActor(actor));
    if (el) return !el->IsMirror() && CarriesFamily(*el);
    return g_birthWaits && g_birthWaits(actor);
}

// An entry is shown to the others when the copy neither runs it (allowed) nor has it replayed (replayed). An allowed one
// run inside a shown run of the same creature is shown too, since the copy ran neither.
void MarkHostRun(const sg::Call& call, size_t row) {
    if (!IsHostCreature(call.object)) return;
    const Family& f = kFamilies[row];
    const int32_t entry = EntryOf(g_watches[row], call);
    const bool ownRun = Allowed(f, entry) && !coop::dev::show_red::MarksOwnRuns();  // [dev] red mark
    const Listing listing = ownRun                                       ? Listing::Allowed
                            : Listed(f.replayed, f.replayedCount, entry) ? Listing::Replayed
                                                                         : Listing::Unlisted;
    bool shown = listing == Listing::Unlisted;
    if (listing == Listing::Allowed) {
        uintptr_t outer = 0;
        shown = sg::FindMarkedScope(call.object, g_runBit, &outer) != 0 && (outer & g_shownBit) != 0;
    }
    sg::MarkScope(call, shown ? (g_runBit | g_shownBit) : g_runBit);
    if (g_hostRunListener) g_hostRunListener(call.object, entry, call.depth, listing, shown);
    if (g_showBegin) g_showBegin(call.object, entry, call.depth, listing, shown);
}

// ---- The one-shot pass (ScopedEntryPass) ----

constexpr size_t kPassEntries = 8;
struct Pass {
    bool           open = false;
    void*          actor = nullptr;
    int32_t        entries[kPassEntries] = {};
    bool           used[kPassEntries] = {};
    size_t         count = 0;
    const uint8_t* frame = nullptr;
};
thread_local Pass t_pass;

// Does the open pass let this entry of `actor`'s graph run? Each named entry runs once, and the frame it ran with is kept.
bool PassTakes(void* actor, int32_t entry, const uint8_t* locals) {
    Pass& p = t_pass;
    if (!p.open || p.actor != actor) return false;
    for (size_t i = 0; i < p.count; ++i) {
        if (p.entries[i] == entry && !p.used[i]) {
            p.used[i] = true;
            p.frame = locals;
            return true;
        }
    }
    return false;
}

RefusedListener g_refusedListener = nullptr;

// [dev] wolfgang_red: Wolfgang's copy is refused its start (`body`) or its end (`end`).
bool WolfgangRed(const Family& f, int32_t entry) {
    static const std::string s_red = coop::config::ResolveEnum(::coop::config_registry::rows::wolfgang_red);
    if (s_red == "off" || f.cls != ue_wrap::profile::name::NpcClass_Wolfgang) return false;
    return entry == (s_red == "body" ? kWolfgangBegin : kWolfgangEnd);
}

// Before a parked class's graph runs: a marked mirror's entry runs when its family's row lists it, and is refused
// otherwise. No session test: a mirror world can outlive its session, and the mark alone says what the body is. A body
// that is no mirror always runs; with the show marks on, a host creature's run takes its scope mark.
sg::Verdict OnGraphPre(const sg::Call& call) {
    const size_t row = static_cast<size_t>(call.tag - kTagBase);
    if (row >= kFamilyCount) return sg::Verdict::Run;
    if (!IsMarkedMirror(call.object)) {
        if (g_showMarks) MarkHostRun(call, row);
        return sg::Verdict::Run;
    }
    const int32_t entry = EntryOf(g_watches[row], call);
    if (t_pass.open && PassTakes(call.object, entry, call.locals)) return sg::Verdict::Run;
    if (Allowed(kFamilies[row], entry) && !WolfgangRed(kFamilies[row], entry)) return sg::Verdict::Run;
    // [dev] murderfur_red=brain: the murder kerfur's copy keeps its brain.
    if (coop::dev::murderfur_red::Is(coop::dev::murderfur_red::Red::Brain) &&
        std::wcscmp(kFamilies[row].cls, ue_wrap::profile::name::PropClass_MurderKerfur) == 0)
        return sg::Verdict::Run;
    // [dev] omega_red=row: the kerfur Omega's copy runs its graph.
    if (coop::dev::omega_red::RowOff() && kFamilies[row].setUp == &coop::npc_mirror_omega::SetUp)
        return sg::Verdict::Run;
    NoteRefused(row, entry);
    if (g_refusedListener) g_refusedListener(call.object, entry);
    return sg::Verdict::Cancel;
}

// After a parked class's graph ran: the show lane reads what a host creature's run left to be read.
void OnGraphPost(const sg::Call& call) {
    if (g_showMarks && g_showEnd && !IsMarkedMirror(call.object)) g_showEnd(call.object, call.depth);
}

// ---- The death seam ----

bool g_subscribed = false;
bool g_installWarned = false;
uint64_t g_installRetryAtMs = 0;
bool g_announced = false;
bool g_notLiveSaid = false;                         // a mirror that was not live has been said

// An Npc mirror's end, after the engine's own: its mark goes by the record's own slot and serial.
void OnNpcEnd(const EL::death_seam::Death& death) {
    UE_ASSERT_GAME_THREAD("npc_mirror_brain::OnNpcEnd");
    if (death.mirror) UnmarkMirror(death.slot);
}

// The watches of the families `cls` is or derives from must be live by the time a mirror is born: a Declared watch is
// live at its registration, and a class that lacks the function kills it once the class loads. A watch seen live is
// never asked again (a watch matches every incarnation of its class).
void CheckWatchesLive(void* cls) {
    for (size_t i = 0; i < kFamilyCount; ++i) {
        const Family& f = kFamilies[i];
        Watch& w = g_watches[i];
        if (!f.graph || w.liveSeen || !ChainHasFamily(cls, f)) continue;
        if (sg::NameWatchLive(*f.graph, kTagBase + static_cast<int>(i))) {
            w.liveSeen = true;
        } else if (!w.liveWarned) {
            w.liveWarned = true;
            UE_LOGW("npc_mirror_brain: %ls watch not live at a mirror's birth -- its BeginPlay runs",
                    f.graph->Class());
        }
    }
}

}  // namespace

ScopedEntryPass::ScopedEntryPass(void* actor, std::initializer_list<int32_t> entries) {
    UE_ASSERT_GAME_THREAD("npc_mirror_brain::ScopedEntryPass");
    if (t_pass.open || entries.size() > kPassEntries) {
        UE_LOGE("npc_mirror_brain: a ScopedEntryPass was %s -- inert, its entries stay refused",
                t_pass.open ? "opened inside another" : "given too many entries");
        return;
    }
    t_pass = Pass{};
    t_pass.open = true;
    t_pass.actor = actor;
    const Family* const family = actor ? ParkedFamilyOf(R::ClassOf(actor)) : nullptr;
    for (int32_t e : entries) {
        if (family && Listed(family->replayed, family->replayedCount, e)) {
            t_pass.entries[t_pass.count++] = e;
            continue;
        }
        UE_LOGE("npc_mirror_brain: a ScopedEntryPass named entry %d, which the row of %ls does not name replayed -- "
                "refused", e, family ? family->cls : L"<no parked family>");
    }
    owns_ = true;
}

ScopedEntryPass::~ScopedEntryPass() {
    if (owns_) t_pass = Pass{};
}

const uint8_t* ScopedEntryPass::Frame() { return t_pass.open ? t_pass.frame : nullptr; }

void SetRefusedListener(RefusedListener listener) { g_refusedListener = listener; }

bool SetShowMarks(bool on) {
    UE_ASSERT_GAME_THREAD("npc_mirror_brain::SetShowMarks");
    static const char s_runOwner = 0, s_shownOwner = 0;
    if (on && g_shownBit == 0) {
        g_runBit = sg::ScopeBitFor(&s_runOwner);
        g_shownBit = sg::ScopeBitFor(&s_shownOwner);
    }
    const bool have = g_runBit != 0 && g_shownBit != 0;
    if (on && have) ++g_markUsers;
    if (!on && g_markUsers > 0) --g_markUsers;
    g_showMarks = g_markUsers > 0;
    return !on || have;
}

uintptr_t HostRunBit() { return g_runBit; }
uintptr_t HostShownBit() { return g_shownBit; }
void SetHostRunListener(HostRunListener listener) { g_hostRunListener = listener; }
void SetShowRunListeners(HostRunListener begin, HostRunEndListener end) {
    g_showBegin = begin;
    g_showEnd = end;
}
void SetBirthWaits(BirthWaitsFn fn) { g_birthWaits = fn; }

void MarkMirror(void* actor) {
    UE_ASSERT_GAME_THREAD("npc_mirror_brain::MarkMirror");
    if (!actor) return;
    if (!R::IsLive(actor)) {
        // No class is read of an actor that is not live, so the line is once, not once per class.
        if (!g_notLiveSaid) {
            g_notLiveSaid = true;
            UE_LOGW("npc_mirror_brain: a mirror was not marked -- it is not live; its Blueprint runs");
        }
        return;
    }
    const R::SlotId slot = R::SlotOf(actor);
    if (slot.serial == 0) {
        UE_LOGW("npc_mirror_brain: %ls mirror not marked -- its slot gave no serial; its Blueprint runs",
                R::ClassNameOf(actor).c_str());
        return;
    }
    if (Insert(slot)) return;
    DropStale();
    if (Insert(slot)) return;
    UE_LOGW("npc_mirror_brain: %ls mirror not marked -- the table is full; its Blueprint runs",
            R::ClassNameOf(actor).c_str());
}

bool IsMarkedMirror(void* obj) {
    if (!obj) return false;
    const Mark* m = Find(R::SlotIndexOf(obj));
    return m && R::IsSlotStill(obj, *m);
}

void UnmarkMirror(R::SlotId slot) {
    UE_ASSERT_GAME_THREAD("npc_mirror_brain::UnmarkMirror");
    Mark* m = Find(slot.index);
    if (m && *m == slot) EraseAt(static_cast<size_t>(m - g_marks));
}

bool MarkStands(R::SlotId slot) {
    const Mark* m = Find(slot.index);
    return m && *m == slot;
}

bool IsParkedClass(void* cls) { return ParkedFamilyOf(cls) != nullptr; }

bool CarriesFamily(const EL::Element& el) {
    if (el.GetType() == EL::ElementType::Npc) return true;
    if (el.GetType() != EL::ElementType::Prop) return false;
    void* const actor = el.GetActor();
    return actor && R::IsSlotStill(actor, el.Slot()) && IsParkedClass(R::ClassOf(actor));
}

void PrepareBirth(void* actor) {
    UE_ASSERT_GAME_THREAD("npc_mirror_brain::PrepareBirth");
    void* const cls = actor ? R::ClassOf(actor) : nullptr;
    if (!IsParkedClass(cls)) return;
    MarkMirror(actor);
    CheckWatchesLive(cls);
}

void SetUpPresentation(void* actor, Origin origin) {
    UE_ASSERT_GAME_THREAD("npc_mirror_brain::SetUpPresentation");
    if (!actor || !R::IsLive(actor) || !IsMarkedMirror(actor)) return;
    const Family* const family = ParkedFamilyOf(R::ClassOf(actor));
    const char* presentation = "none";
    if (family && HasPresentation(*family)) {
        const bool all = Present(*family, actor, origin == Origin::Adopted);
        presentation = all ? "set up" : "incomplete";
        if (all) ++g_setUps[family - kFamilies];
    }
    UE_LOGI("npc_mirror_brain: %ls mirror brain off, presentation %s", R::ClassNameOf(actor).c_str(), presentation);
}

void EndPresentation(void* actor) {
    UE_ASSERT_GAME_THREAD("npc_mirror_brain::EndPresentation");
    if (!actor || !R::IsLive(actor) || !IsMarkedMirror(actor)) return;
    const Family* const family = ParkedFamilyOf(R::ClassOf(actor));
    if (family && family->onEnd) family->onEnd(actor);
}

uint32_t AdoptedKickSkips() { return KickSkipCount(); }

uint32_t RefusedRuns(const wchar_t* className) {
    uint32_t n = 0;
    for (size_t i = 0; i < g_refusalCount; ++i)
        if (std::wcscmp(kFamilies[g_refusals[i].row].cls, className) == 0) n += g_refusals[i].count;
    return n;
}

uint32_t RefusedEntry(const wchar_t* className, int32_t entry) {
    uint32_t n = 0;
    for (size_t i = 0; i < g_refusalCount; ++i)
        if (g_refusals[i].entry == entry && std::wcscmp(kFamilies[g_refusals[i].row].cls, className) == 0)
            n += g_refusals[i].count;
    return n;
}

uint32_t SetUps(const wchar_t* className) {
    uint32_t n = 0;
    for (size_t i = 0; i < kFamilyCount; ++i)
        if (std::wcscmp(kFamilies[i].cls, className) == 0) n += g_setUps[i];
    return n;
}

void Install() {
    ResolveClassNames();   // a latch; the lookups also ask for it
    static bool s_watchesTried = false, s_watchesTaken = true;
    static size_t s_graphs = 0;  // the families with a graph to watch
    if (!s_watchesTried) {
        s_watchesTried = true;
        const std::string red = coop::config::ResolveString(::coop::config_registry::rows::mirror_brain_red);
        bool leftOut = false;
        // A refusal is final for this game build: one attempt, said once.
        for (size_t i = 0; i < kFamilyCount; ++i) {
            const ue_wrap::facts::Function* const graph = kFamilies[i].graph;
            if (!graph) continue;
            ++s_graphs;
            if (LeftOutByRedArm(*graph, red)) {
                leftOut = true;
                continue;
            }
            if (sg::WatchName(*graph, kTagBase + static_cast<int>(i), &OnGraphPre, &OnGraphPost)) continue;
            s_watchesTaken = false;
            UE_LOGE("npc_mirror_brain: the graph watch on %ls::%ls was refused -- its mirrors keep their own decisions",
                    graph->Class(), graph->Name());
        }
        if (!red.empty() && !leftOut)
            UE_LOGE("npc_mirror_brain: [dev] mirror_brain_red='%s' names no class with a graph watch", red.c_str());
    }
    // The seam's install can fail until the engine hook is armed: said once, asked again at most once a second.
    if (!g_subscribed && coop::net::NowMs() >= g_installRetryAtMs) {
        if (EL::death_seam::Install()) {
            EL::death_seam::Subscribe(EL::ElementType::Npc, &OnNpcEnd);
            g_subscribed = true;
        } else {
            g_installRetryAtMs = coop::net::NowMs() + 1000;
            if (!g_installWarned) {
                g_installWarned = true;
                UE_LOGW("npc_mirror_brain: the death seam did not install -- retried each second");
            }
        }
    }
    if (s_watchesTaken && g_subscribed && !g_announced) {
        g_announced = true;
        UE_LOGI("npc_mirror_brain: %zu graph watches registered and every mirror's "
                "end is heard (the death seam)", s_graphs);
    }
}

void OnDisconnect() {
    for (size_t i = 0; i < g_refusalCount; ++i) {
        const Refusal& r = g_refusals[i];
        UE_LOGI("npc_mirror_brain: %ls entry %d: %u calls refused over the session",
                kFamilies[r.row].graph->Class(), r.entry, r.count);
    }
    if (g_refusalsUnlisted > 0)
        UE_LOGI("npc_mirror_brain: %u calls of entries past the list refused over the session", g_refusalsUnlisted);
    g_refusalCount = 0;
    g_refusalsUnlisted = 0;
    g_unlistedSaid = false;
    g_notLiveSaid = false;
    ClearMarks();
}

}  // namespace coop::npc_mirror_brain
