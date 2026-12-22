// ui/open_in_windows.cpp -- see ui/open_in_windows.h.

#include "ui/open_in_windows.h"

#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <filesystem>
#include <thread>
#include <utility>

namespace ui::open_in_windows {
namespace {

std::atomic<bool> g_openingUrl{false};
std::atomic<bool> g_openingFolder{false};
bool         g_recordOnly = false;   // the dev stand-in: ShowInFolder records and opens nothing
std::wstring g_asked;                // what it was asked for

// ShellExecute "open" on a worker of its own: it wants COM initialized on its thread, apartment-threaded. `what` is what the
// log names: a page's address, or a file's name without its folders, which may hold the player's.
void Open(std::atomic<bool>& inFlight, std::wstring file, std::wstring args, std::string what) {
    if (inFlight.exchange(true, std::memory_order_acq_rel)) return;
    std::thread([&inFlight, file = std::move(file), args = std::move(args), what = std::move(what)] {
        const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const INT_PTR r = reinterpret_cast<INT_PTR>(::ShellExecuteW(
            nullptr, L"open", file.c_str(), args.empty() ? nullptr : args.c_str(), nullptr, SW_SHOWNORMAL));
        if (SUCCEEDED(com)) ::CoUninitialize();
        if (r <= 32)
            UE_LOGW("open_in_windows: opening %s failed (ShellExecuteW %lld)", what.c_str(), static_cast<long long>(r));
        else
            UE_LOGI("open_in_windows: opened %s", what.c_str());
        inFlight.store(false, std::memory_order_release);
    }).detach();
}

}  // namespace

void Url(const std::string& url) {
    Open(g_openingUrl, std::wstring(url.begin(), url.end()), std::wstring(), url);
}

void ShowInFolder(const std::wstring& path) {
    if (g_recordOnly) {
        g_asked = path;
        return;
    }
    Open(g_openingFolder, L"explorer.exe", L"/select,\"" + path + L"\"",
         "the folder of " + coop::text::ToUtf8(std::filesystem::path(path).filename().wstring()));
}

void DevRecordOnly(bool on) {
    g_recordOnly = on;
    g_asked.clear();
}

const std::wstring& DevAskedFolder() { return g_asked; }

}  // namespace ui::open_in_windows
