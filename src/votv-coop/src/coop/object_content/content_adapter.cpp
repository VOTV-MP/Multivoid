// coop/object_content/content_adapter.cpp -- see coop/object_content/content_adapter.h.

#include "coop/object_content/content_adapter.h"

#include "ue_wrap/core/log.h"

#include <atomic>

namespace coop::object_content {
namespace {

struct Slot {
    std::atomic<bool> set{false};
    Adapter           adapter;
};
Slot g_slots[kMaxKinds];
int  g_count = 0;           // game thread (the boot): the registration order, which At walks
int  g_order[kMaxKinds] = {};

bool Valid(const Adapter& a) {
    return a.kind < kMaxKinds && a.directions != 0 && (a.directions & ~(coop::net::bulk::kHostToClient | coop::net::bulk::kClientToHost)) == 0 &&
           a.facts && a.format && a.resolve && a.apply && (a.claimKeyOf == nullptr) == (a.parseClaimKey == nullptr) &&
           // An object's picture is read back by `capture`; only a kind the host alone sends from its own bytes, with no
           // claim key to announce by, has none.
           (a.capture != nullptr || (a.claimKeyOf == nullptr && a.directions == coop::net::bulk::kHostToClient));
}

}  // namespace

bool Register(const Adapter& adapter) {
    if (!Valid(adapter)) {
        UE_LOGE("object_content: a kind (%u) did not register: a member it needs is missing, or its number is out of range",
                static_cast<unsigned>(adapter.kind));
        return false;
    }
    Slot& s = g_slots[adapter.kind];
    if (s.set.load(std::memory_order_acquire)) {
        UE_LOGE("object_content: kind %u is already registered", static_cast<unsigned>(adapter.kind));
        return false;
    }
    s.adapter = adapter;
    s.set.store(true, std::memory_order_release);
    g_order[g_count++] = adapter.kind;
    return true;
}

const Adapter* Find(Kind kind) {
    if (kind >= kMaxKinds) return nullptr;
    const Slot& s = g_slots[kind];
    return s.set.load(std::memory_order_acquire) ? &s.adapter : nullptr;
}

const Adapter* ForClaimKey(const wchar_t* claimKey, Key& key) {
    if (!claimKey) return nullptr;
    for (int i = 0; i < g_count; ++i) {
        const Adapter& a = g_slots[g_order[i]].adapter;
        if (a.parseClaimKey && a.parseClaimKey(claimKey, key)) return &a;
    }
    return nullptr;
}

int Count() { return g_count; }

const Adapter* At(int index) { return index >= 0 && index < g_count ? &g_slots[g_order[index]].adapter : nullptr; }

const char* FormatName(FormatResult r) {
    switch (r) {
    case FormatResult::Ok:        return "ok";
    case FormatResult::Grammar:   return "grammar";
    case FormatResult::AllowList: return "allow-list";
    case FormatResult::Dimensions: return "dimensions";
    }
    return "?";
}

}  // namespace coop::object_content
