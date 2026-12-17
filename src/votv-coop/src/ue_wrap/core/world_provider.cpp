// ue_wrap/core/world_provider.cpp -- see ue_wrap/core/world_provider.h.

#include "ue_wrap/core/world_provider.h"

namespace ue_wrap::world_provider {

namespace {
// Constant-initialized (all null): placed in the image before any dynamic initializer runs, so
// the filler's static initializer may write it whatever the translation-unit order.
Provider g_provider{};
}  // namespace

void Set(const Provider& p) { g_provider = p; }

void* Current() { return g_provider.current ? g_provider.current() : nullptr; }

void* WorldOf(void* obj) { return g_provider.worldOf ? g_provider.worldOf(obj) : nullptr; }

uint32_t Generation() { return g_provider.generation ? g_provider.generation() : 0; }

bool Degraded() { return g_provider.degraded ? g_provider.degraded() : true; }

}  // namespace ue_wrap::world_provider
