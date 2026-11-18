// coop/building/building_adopt.cpp -- see coop/building/building_adopt.h.

#include "coop/building/building_adopt.h"

#include "coop/building/building_join.h"  // DestroyPiece
#include "coop/dev/building_join_drill.h"
#include "coop/element/building.h"
#include "coop/element/identity_create.h"  // CreateOrAdoptBuildingMirror
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/element/registry.h"
#include "coop/props/join_membership_sweep.h"  // HasLoadTailQuiesced
#include "coop/props/prop_key_index.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace coop::building_adopt {
namespace {

namespace R   = ue_wrap::reflection;
namespace KI  = coop::prop_key_index;
namespace BJD = coop::dev::building_join_drill;

// One piece the host named (or one it says is gone), and the key it is being looked for by.
struct Entry {
    uint32_t     eid;
    std::wstring key;
    std::wstring orig;
    std::wstring cls;
    bool         byOrig;  // asked by `orig`: `key` read no copy here
    bool         gone;    // the host's `gone` for `key`: a copy found is destroyed, not bound
};

enum class Outcome : uint8_t { Done, Pending, Absent, Refused };

std::vector<Entry> g_pending;   // the key index could not answer yet
std::vector<Entry> g_origPass;  // `key` read no copy: asked by `orig` at the end op
bool     g_endSeen = false;     // the replay's end op arrived
bool     g_settledSaid = false;
uint64_t g_triedVersion = 0;    // the index's table, as it stood when the pending were last asked

// The tally of the replay in progress.
struct Tally {
    int adopted = 0, byOrig = 0, lacking = 0, refused = 0, unresolved = 0, deleted = 0, goneAbsent = 0;
};
Tally g_tally;
constexpr int kNamedLacking = 20;  // the first few absent pieces are named; the rest are counted

std::string Narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(static_cast<char>(c & 0xFF));
    return s;
}

// A new replay begins at the first op after the last one settled.
void BeginReplayIfNew() {
    if (!g_settledSaid) return;
    g_endSeen = false;
    g_settledSaid = false;
    g_tally = Tally{};
}

// Bind `actor`, found by `e`'s key, to the host's id. One id per actor, and the copy is never replaced.
Outcome Bind(const Entry& e, void* actor) {
    if (R::ClassNameOf(actor) != e.cls) {
        UE_LOGW("building_adopt: eid=%u key='%ls' names a '%ls' here, not the host's '%ls' -- not bound", e.eid,
                (e.byOrig ? e.orig : e.key).c_str(), R::ClassNameOf(actor).c_str(), e.cls.c_str());
        return Outcome::Refused;
    }
    const coop::element::ElementId held = coop::element::Registry::Get().EidForActor(actor);
    if (held != coop::element::kInvalidId && held != e.eid) {
        UE_LOGW("building_adopt: eid=%u would bind an actor that already holds eid=%u (key='%ls') -- refused", e.eid,
                held, (e.byOrig ? e.orig : e.key).c_str());
        return Outcome::Refused;
    }
    if (!coop::element::CreateOrAdoptBuildingMirror(e.eid, actor, e.key, e.cls, /*senderSlot=*/0)) {
        UE_LOGW("building_adopt: eid=%u is bound to another actor here -- key='%ls' not bound", e.eid, e.key.c_str());
        return Outcome::Refused;
    }
    if (e.orig != e.key)
        if (auto* row = coop::element::BuildingMirrors().Get(e.eid)) row->SetOrigKey(Narrow(e.orig));
    return Outcome::Done;
}

// The host lost this piece since the joiner's capture: the copy goes, the nail's drop with it suppressed.
Outcome Delete(const Entry& e, void* actor) {
    if (!coop::building_join::DestroyPiece(actor)) {
        UE_LOGW("building_adopt: the host's gone for key='%ls' did not destroy the copy here", e.key.c_str());
        return Outcome::Refused;
    }
    UE_LOGI("building_adopt: key='%ls' is gone on the host -- the copy here is destroyed", e.key.c_str());
    return Outcome::Done;
}

Outcome TryOnce(const Entry& e) {
    void* actor = nullptr;
    switch (KI::ResolveIn(KI::Lane::Building, e.byOrig ? e.orig : e.key, &actor)) {
    case KI::Read::Pending: return Outcome::Pending;
    case KI::Read::Miss:    return Outcome::Absent;
    case KI::Read::Hit:     return e.gone ? Delete(e, actor) : Bind(e, actor);
    }
    return Outcome::Pending;
}

void NoteLacking(const Entry& e) {
    if (++g_tally.lacking <= kNamedLacking)
        UE_LOGI("building_adopt: the host's '%ls' eid=%u key='%ls' has no copy here", e.cls.c_str(), e.eid, e.key.c_str());
}

// Settle one entry's outcome into the tally and the queues. `ended`: the end op has arrived, so a key that read no copy
// goes on to its origKey now instead of waiting for the end.
void Settle(Entry e, Outcome o, bool ended) {
    for (;;) {
        switch (o) {
        case Outcome::Done:
            if (e.gone) {
                ++g_tally.deleted;
                return;
            }
            ++g_tally.adopted;
            if (e.byOrig) ++g_tally.byOrig;
            return;
        case Outcome::Refused:
            ++g_tally.refused;
            return;
        case Outcome::Pending:
            g_pending.push_back(std::move(e));
            return;
        case Outcome::Absent:
            if (e.gone) {  // the copy is not here either: nothing to delete
                ++g_tally.goneAbsent;
                return;
            }
            if (e.byOrig || e.orig == e.key) {
                NoteLacking(e);
                return;
            }
            if (!ended) {
                g_origPass.push_back(std::move(e));
                return;
            }
            e.byOrig = true;
            o = TryOnce(e);
            continue;
        }
    }
}

void SettleIfDue() {
    if (!g_endSeen || !g_pending.empty() || g_settledSaid) return;
    g_settledSaid = true;
    UE_LOGI("building_adopt: the host's replay settled: %d adopted (%d by the key they were found with), %d with no copy "
            "here, %d copies destroyed as gone (%d already absent), %d refused, %d unresolved",
            g_tally.adopted, g_tally.byOrig, g_tally.lacking, g_tally.deleted, g_tally.goneAbsent, g_tally.refused,
            g_tally.unresolved);
    coop::dev::building_join_drill::NoteSettled();  // [dev] the join drill's verdict point (a latched read when off)
}

}  // namespace

void OnPiece(uint32_t eid, const std::wstring& key, const std::wstring& origKey, const std::wstring& cls) {
    UE_ASSERT_GAME_THREAD("building_adopt::OnPiece");
    BeginReplayIfNew();
    if (BJD::CurrentArm() == BJD::Arm::AdoptOff) {  // [dev] the join drill's red
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("building_adopt: [dev] building_join_drill=adopt_off -- no piece is bound");
        }
        return;
    }
    Entry e{eid, key, origKey, cls, false, false};
    const Outcome o = TryOnce(e);
    Settle(std::move(e), o, g_endSeen);
}

void OnGone(const std::wstring& key) {
    UE_ASSERT_GAME_THREAD("building_adopt::OnGone");
    BeginReplayIfNew();
    Entry e{0, key, key, std::wstring(), false, true};
    const Outcome o = TryOnce(e);
    Settle(std::move(e), o, g_endSeen);
}

void OnEnd() {
    UE_ASSERT_GAME_THREAD("building_adopt::OnEnd");
    BeginReplayIfNew();
    g_endSeen = true;
    std::vector<Entry> pass;
    pass.swap(g_origPass);
    for (Entry& e : pass) {
        e.byOrig = true;
        const Outcome o = TryOnce(e);
        Settle(std::move(e), o, true);
    }
    SettleIfDue();
}

void Tick() {
    if (g_pending.empty()) return;
    UE_ASSERT_GAME_THREAD("building_adopt::Tick");
    // The table's version is read each tick, as cord_sync, garbage_bin_sync, woodchipper_sync and glowstick_struck read it
    // for the keys they wait on (src/coop/interactables/cord_sync.cpp): the index offers no callback for it.
    const uint64_t v = KI::Version();
    const bool last = g_endSeen && coop::join_membership_sweep::HasLoadTailQuiesced();
    if (v == g_triedVersion && !last) return;
    g_triedVersion = v;
    std::vector<Entry> again;
    again.swap(g_pending);
    for (Entry& e : again) {
        const Outcome o = TryOnce(e);
        Settle(std::move(e), o, g_endSeen);
    }
    if (last) {
        for (const Entry& e : g_pending)
            UE_LOGW("building_adopt: the host's %s for key='%ls' (eid=%u) could not be looked up here (the key index could not "
                    "answer) -- left as it is", e.gone ? "gone" : "piece", (e.byOrig ? e.orig : e.key).c_str(), e.eid);
        g_tally.unresolved += static_cast<int>(g_pending.size());
        g_pending.clear();
    }
    SettleIfDue();
}

void Reset() {
    g_pending.clear();
    g_origPass.clear();
    g_endSeen = false;
    g_settledSaid = false;
    g_triedVersion = 0;
    g_tally = Tally{};
}

}  // namespace coop::building_adopt
