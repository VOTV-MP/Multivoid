// coop/dev/mod_settings_drill_game.cpp -- the mod-settings drill's byte comparison of the game's settingsCopy. See
// coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::game {
namespace {

namespace R = ue_wrap::reflection;

// settingsCopy's bytes when the sections were first filled; later comparisons are made against it.
std::vector<uint8_t> g_base;

struct Layout {
    int32_t off = -1;
    int32_t size = 0;
    void*   type = nullptr;
};

// Where settingsCopy sits in the screen and how big it is, from reflection.
bool SettingsLayout(void* screen, Layout& out) {
    void* cls = R::ClassOf(screen);
    out.off = R::FindPropertyOffset(cls, L"settingsCopy");
    out.type = R::PropertyInnerStruct(cls, L"settingsCopy");
    out.size = out.type ? R::StructSize(out.type) : 0;
    return out.off >= 0 && out.size > 0;
}

bool Read(void* screen, std::vector<uint8_t>& out) {
    Layout l;
    if (!screen || !SettingsLayout(screen, l)) return false;
    const uint8_t* p = static_cast<const uint8_t*>(screen) + l.off;
    out.assign(p, p + l.size);
    return true;
}

// The member of settingsCopy that holds byte `at`, as its reflected name.
std::string MemberAt(void* screen, int32_t at) {
    Layout l;
    if (!screen || !SettingsLayout(screen, l)) return "?";
    for (const auto& f : R::EnumerateStructFields(l.type))
        if (at >= f.offset && at < f.offset + f.size) return ui::mod_settings::calls::Narrow(f.name);
    return "?";
}

}  // namespace

bool Baseline(void* screen) {
    if (!Read(screen, g_base)) {
        g_base.clear();
        UE_LOGW("%s: the baseline of the game's settings could not be read", kTag);
        return false;
    }
    UE_LOGI("%s: baseline of the game's settings taken (%zu bytes)", kTag, g_base.size());
    return true;
}

Snap Compare(void* screen, const char* at, std::string& where) {
    where.clear();
    std::vector<uint8_t> now;
    if (g_base.empty() || !Read(screen, now)) {
        UE_LOGW("%s: GAME SETTINGS UNREADABLE, read at %s", kTag, at);
        return Snap::Unread;
    }
    if (now.size() == g_base.size() && std::memcmp(now.data(), g_base.data(), now.size()) == 0) {
        UE_LOGI("%s: GAME SETTINGS UNCHANGED (%zu bytes, read at %s)", kTag, now.size(), at);
        return Snap::Unchanged;
    }
    size_t d = 0;
    while (d < now.size() && d < g_base.size() && now[d] == g_base[d]) ++d;
    char buf[200];
    std::snprintf(buf, sizeof(buf), "offset %zu (member %s)", d, MemberAt(screen, static_cast<int32_t>(d)).c_str());
    where = buf;
    UE_LOGW("%s: GAME SETTINGS CHANGED at %s, read at %s", kTag, where.c_str(), at);
    return Snap::Changed;
}

}  // namespace coop::dev::mod_settings_drill::detail::game
