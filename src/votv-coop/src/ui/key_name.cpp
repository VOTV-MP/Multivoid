// ui/key_name.cpp -- see ui/key_name.h.

#include "ui/key_name.h"

#include "coop/text/utf8_codec.h"

#include <windows.h>

#include <cstdio>

namespace ui::key_name {

std::string Name(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk == VK_MBUTTON) return "Middle mouse";
    if (vk == VK_XBUTTON1) return "Mouse 4";
    if (vk == VK_XBUTTON2) return "Mouse 5";
    LONG scan = static_cast<LONG>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC)) << 16;
    switch (vk) {
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_RCONTROL: case VK_RMENU: case VK_DIVIDE:
        scan |= 1 << 24;   // the extended keys, or the name is the number pad's
        break;
    default: break;
    }
    wchar_t w[64] = {};
    if (scan && GetKeyNameTextW(scan, w, 64) > 0) {
        std::string name = coop::text::ToUtf8(w);
        if (!name.empty()) return name;
    }
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%02X", vk);
    return hex;
}

}  // namespace ui::key_name
