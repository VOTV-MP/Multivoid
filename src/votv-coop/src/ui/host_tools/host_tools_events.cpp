// ui/host_tools/host_tools_events.cpp -- see ui/host_tools/host_tools_events.h. The list is
// ui/host_tools/host_tools_event_list and the pane ui/host_tools/host_tools_event_pane; this file is the tab.

#include "ui/host_tools/host_tools_events.h"

#include "coop/dev/dev_gate.h"
#include "coop/dev/event_trigger.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "ui/event_binds.h"
#include "ui/host_tools/host_tools_event_list.h"
#include "ui/host_tools/host_tools_event_pane.h"
#include "ui/host_tools/host_tools_tab.h"

#define NOMINMAX
#include <windows.h>   // GetTickCount64

#include <cstdint>

namespace ui::host_tools {
namespace {

namespace G  = coop::permissions::grants;
namespace LG = coop::session::local_grants;

constexpr uint64_t kReadEveryMs = 250;

class Events final : public Tab {
public:
    const char* Name() const override { return L10N_MARK("Events"); }
    bool Offered() const override { return coop::dev_gate::Allowed() || LG::Has(G::Projected::Cheats); }
    bool TwoPane() const override { return true; }
    bool Build(const TabParts& parts) override;
    void Show() override;
    void Hide() override;
    void Tick() override;
    void Forget() override;

    void Picked(const coop::dev::event_trigger::EventInfo* event) { event_pane::Pick(event); Read(); }
    void BindsChanged() { if (built_) event_pane::ShowBinds(); }

    // ---- what the drill reads
    int ShownCount() { return built_ ? list_.Count() : 0; }
    int RankOf(const char* name) const { return built_ ? list_.RankOf(name) : -1; }
    ui::native_row_list::List* BuiltList() { return built_ ? &list_.Rows() : nullptr; }

private:
    void Read();

    EventList list_;
    bool built_ = false;
    void (*statusNote_)(const std::string&) = nullptr;   // the window's status line
    uint64_t readAt_ = 0;
};

Events g_events;

void OnPicked(const coop::dev::event_trigger::EventInfo* event) { g_events.Picked(event); }

void OnBinds() { g_events.BindsChanged(); }

void Events::Read() {
    readAt_ = ::GetTickCount64();
    const bool canAsk = event_pane::Read(coop::dev_gate::Allowed());
    statusNote_(canAsk ? std::string()
                       : std::string(l10n::T("Not available right now: the host is not ready for another request")));
}

bool Events::Build(const TabParts& parts) {
    statusNote_ = parts.statusNote;
    if (!list_.Build(parts.head, parts.list, parts.barDonor, &OnPicked) ||
        !event_pane::Build(parts.detail, parts.buttonDonor))
        return false;
    built_ = true;
    return true;
}

void Events::Show() {
    list_.Load(coop::dev_gate::Allowed());
    list_.Shown();
}

void Events::Hide() {
    list_.Blur();
    event_pane::Leave();
}

// The buttons turn on as a guest's request bucket refills and the volume's state is native code's, so both are read.
void Events::Tick() {
    if (::GetTickCount64() - readAt_ >= kReadEveryMs) Read();
}

void Events::Forget() {
    list_.Forget();
    event_pane::Forget();
    built_ = false;
    readAt_ = 0;
}

}  // namespace

Tab& EventsTab() { return g_events; }

namespace events {

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    event_binds::bindsChanged.Add(&OnBinds);
}

int DevCount() { return g_events.ShownCount(); }
int DevRankOf(const std::string& name) { return g_events.RankOf(name.c_str()); }
ui::native_row_list::List* DevList() { return g_events.BuiltList(); }

}  // namespace events
}  // namespace ui::host_tools
