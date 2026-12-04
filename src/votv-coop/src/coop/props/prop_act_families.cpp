// coop/props/prop_act_families.cpp -- see coop/props/prop_act_families.h.

#include "coop/props/prop_act_families.h"

#include "coop/element/registry.h"
#include "coop/net/net_clock.h"

#include "ue_wrap/core/log.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <atomic>

namespace coop::prop_act_families {
namespace {

// The table is built on first use, so a registrar of any file runs against a constructed table whatever the order of the
// static initialisers.
struct Table {
    const Family* entries[kMaxFamilies] = {};
    size_t count = 0;
    size_t watchCount = 0;
    bool installed = false;
};
// The state classes as class pointers, by the family's place in the table: written on the game thread, read on any.
std::atomic<void*> g_statePtr[kMaxFamilies][kMaxStateClasses];
uint64_t g_setVersion = ~0ull, g_unlistVersion = ~0ull, g_retryAtMs = 0;
bool g_classMissing = false;

Table& Tab() {
    static Table t;
    return t;
}

}  // namespace

namespace {

// The pointers a family's apply mode dereferences on the host or the client; a null one is a crash on a peer's ask.
bool Complete(const Family& f) {
    if (!f.judge || (f.watchCount != 0 && !f.watches)) return false;
    if (f.stateKind != 0 && (!f.stateClasses || !f.stateClasses[0] || !f.read || !f.write || !f.valid)) return false;
    if (f.stateKind != 0) {
        size_t n = 0;
        while (f.stateClasses[n]) ++n;
        if (n > kMaxStateClasses) return false;
    }
    if (f.apply == Apply::AtGrant) return f.applyAtGrant != nullptr;
    if (f.apply == Apply::HostRun) return f.applyHostRun != nullptr;
    return f.runVerb && f.commitWord && f.applyAtCommit && f.aborted;
}

}  // namespace

Registrar::Registrar(const Family& family) {
    Table& t = Tab();
    if (!Complete(family)) {
        UE_LOGE("prop_act_families: family %u (%s) refused -- a pointer its apply mode or its state needs is null",
                static_cast<unsigned>(family.id), family.name);
        return;
    }
    if (t.count >= kMaxFamilies || Find(family.id)) {
        UE_LOGE("prop_act_families: family %u (%s) refused -- the table is full or the byte is taken",
                static_cast<unsigned>(family.id), family.name);
        return;
    }
    if (family.stateKind != 0 && FindState(family.stateKind)) {
        UE_LOGE("prop_act_families: family %u (%s) refused -- the state kind %u is taken", static_cast<unsigned>(family.id),
                family.name, static_cast<unsigned>(family.stateKind));
        return;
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

void RefreshStateClasses() {
    namespace OI = ue_wrap::object_index;
    const uint64_t setV = OI::ClassSetVersion(), unlistV = OI::ClassUnlistVersion();
    const uint64_t now = coop::net::NowMs();
    const bool moved = setV != g_setVersion || unlistV != g_unlistVersion;
    if (!moved && !(g_classMissing && now >= g_retryAtMs)) return;
    g_setVersion = setV;
    g_unlistVersion = unlistV;
    g_classMissing = false;
    g_retryAtMs = now + 1000;   // a class that has not loaded answers null, and finishing moves no number: asked again each second
    const Table& t = Tab();
    for (size_t i = 0; i < t.count; ++i) {
        const Family& f = *t.entries[i];
        if (f.stateKind == 0) continue;
        size_t j = 0;
        for (const wchar_t* const* cls = f.stateClasses; *cls && j < kMaxStateClasses; ++cls, ++j) {
            void* const ptr = OI::ClassByName(*cls);
            g_statePtr[i][j].store(ptr, std::memory_order_release);
            if (!ptr) g_classMissing = true;
        }
    }
}

const Family* StateFamilyOfClass(void* cls) {
    if (!cls) return nullptr;
    const Table& t = Tab();
    for (size_t i = 0; i < t.count; ++i) {
        if (t.entries[i]->stateKind == 0) continue;
        for (size_t j = 0; j < kMaxStateClasses; ++j)
            if (g_statePtr[i][j].load(std::memory_order_acquire) == cls) return t.entries[i];
    }
    return nullptr;
}

void* StateClassPtr(const Family& family, size_t j) {
    const size_t i = IndexOf(family.id);
    return i < kMaxFamilies && j < kMaxStateClasses ? g_statePtr[i][j].load(std::memory_order_acquire) : nullptr;
}

bool InStateClasses(const Family& family, void* actor) {
    if (!family.stateClasses) return true;
    if (!actor || !ue_wrap::reflection::IsLive(actor)) return false;
    RefreshStateClasses();
    void* const cls = ue_wrap::reflection::ClassOf(actor);
    for (size_t j = 0; j < kMaxStateClasses; ++j)
        if (cls && StateClassPtr(family, j) == cls) return true;
    return false;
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

}  // namespace coop::prop_act_families
