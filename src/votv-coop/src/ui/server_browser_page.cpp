// ui/server_browser_page.cpp -- see ui/server_browser_page.h.

#include "ui/server_browser_page.h"

namespace ui::server_browser_page {
namespace {

Ops g_ops{};

}  // namespace

void Install(const Ops& ops) { g_ops = ops; }

void Open() {
    if (g_ops.open) g_ops.open();
}

void Close() {
    if (g_ops.close) g_ops.close();
}

bool CloseNow() { return g_ops.closeNow && g_ops.closeNow(); }

bool IsOpen() { return g_ops.isOpen && g_ops.isOpen(); }

}  // namespace ui::server_browser_page
