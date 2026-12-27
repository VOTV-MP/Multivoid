// ui/file_window.cpp -- see ui/file_window.h.

#include "ui/file_window.h"

#include "coop/input/game_window_proc.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>

#include <atomic>
#include <optional>
#include <thread>
#include <utility>

namespace ui::file_window {
namespace {

namespace GT = ue_wrap::game_thread;

bool g_open = false;                  // game thread: from an Ask until its answer has reached the game thread
std::atomic<DWORD> g_thread{0};       // the window's thread while the window stands
std::optional<std::vector<std::wstring>> g_devAnswer;   // game thread

std::wstring Wide(const std::string& utf8) { return coop::text::FromUtf8Lossy(utf8.data(), utf8.size()); }

template <class T>
void Release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

BOOL CALLBACK ToFront(HWND window, LPARAM) {
    if (!::IsWindowVisible(window)) return TRUE;
    ::SetForegroundWindow(::GetLastActivePopup(window));   // a box of the window's own may stand over it
    return FALSE;
}

void AddPaths(IShellItemArray* items, std::vector<std::wstring>& paths) {
    DWORD count = 0;
    if (FAILED(items->GetCount(&count))) return;
    for (DWORD i = 0; i < count; ++i) {
        IShellItem* item = nullptr;
        if (FAILED(items->GetItemAt(i, &item)) || !item) continue;
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) paths.emplace_back(path);
        ::CoTaskMemFree(path);
        Release(item);
    }
}

// The window shown until the player closes it. The window's thread, with its apartment entered.
std::vector<std::wstring> Show(HWND owner, const Spec& spec) {
    std::vector<std::wstring> paths;
    IFileOpenDialog* dialog = nullptr;
    IShellItemArray* items = nullptr;
    HRESULT hr = ::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (SUCCEEDED(hr)) {
        FILEOPENDIALOGOPTIONS options = 0;
        hr = dialog->GetOptions(&options);
        if (SUCCEEDED(hr)) {
            options |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR;
            if (spec.folders) options |= FOS_PICKFOLDERS;
            else if (spec.many) options |= FOS_ALLOWMULTISELECT;
            hr = dialog->SetOptions(options);
        }
        const std::wstring title = Wide(spec.title), name = Wide(spec.filterName), pattern = Wide(spec.pattern);
        const COMDLG_FILTERSPEC filter{name.c_str(), pattern.c_str()};
        if (SUCCEEDED(hr) && !spec.folders) hr = dialog->SetFileTypes(1, &filter);
        if (SUCCEEDED(hr) && !title.empty()) hr = dialog->SetTitle(title.c_str());
        if (SUCCEEDED(hr)) hr = dialog->Show(owner);
        if (SUCCEEDED(hr)) hr = dialog->GetResults(&items);
        if (SUCCEEDED(hr)) AddPaths(items, paths);
    }
    if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED))
        UE_LOGW("file_window: the window for %s failed (0x%08lX)", spec.folders ? "a folder" : "files",
                static_cast<unsigned long>(hr));
    Release(items);
    Release(dialog);
    return paths;
}

void Answer(DoneFn done, std::vector<std::wstring> paths) {
    GT::Post([done = std::move(done), paths = std::move(paths)]() mutable {
        g_open = false;
        UE_LOGI("file_window: answered with %zu path(s)", paths.size());
        if (done) done(std::move(paths));
    });
}

}  // namespace

void Ask(Spec spec, DoneFn done) {
    if (g_open) {
        if (const DWORD thread = g_thread.load(std::memory_order_acquire)) ::EnumThreadWindows(thread, &ToFront, 0);
        return;
    }
    g_open = true;
    if (g_devAnswer) {
        std::vector<std::wstring> paths = std::move(*g_devAnswer);
        g_devAnswer.reset();
        Answer(std::move(done), std::move(paths));
        return;
    }
    const HWND owner = static_cast<HWND>(coop::input::game_window_proc::Hwnd());
    // Detached: the process may end while the window stands, and then no answer is wanted.
    std::thread([owner, spec = std::move(spec), done = std::move(done)]() mutable {
        g_thread.store(::GetCurrentThreadId(), std::memory_order_release);
        const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        std::vector<std::wstring> paths = Show(owner, spec);
        if (SUCCEEDED(com)) ::CoUninitialize();
        g_thread.store(0, std::memory_order_release);
        Answer(std::move(done), std::move(paths));
    }).detach();
}

void DevAnswer(std::vector<std::wstring> paths) { g_devAnswer = std::move(paths); }

}  // namespace ui::file_window
