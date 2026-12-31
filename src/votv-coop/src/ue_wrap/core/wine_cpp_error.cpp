// ue_wrap/core/wine_cpp_error.cpp -- see ue_wrap/core/wine_cpp_error.h.

#include "ue_wrap/core/wine_cpp_error.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <system_error>
#include <vector>

namespace ue_wrap::wine_cpp_error {
namespace {

constexpr char kName[] = "?_Throw_Cpp_error@std@@YAXH@Z";
constexpr int kLoggedCalls = 32;  // the first calls name their callers; later ones are only thrown
// The modules whose import is taken, the two binaries that are patched: the game's exe (no name) and UE4SS.
// RadeonRays.dll in the game's Phonon folder imports the call too and is not patched: whether the game loads it was
// not measured.
constexpr const wchar_t* kModules[] = {nullptr, L"UE4SS.dll"};
std::atomic<int> g_calls{0};

// The library's codes, in the order of its own enum, and the error each stands for.
constexpr std::errc kCodes[] = {
    std::errc::device_or_resource_busy, std::errc::invalid_argument,        std::errc::no_such_process,
    std::errc::not_enough_memory,       std::errc::operation_not_permitted, std::errc::resource_deadlock_would_occur,
    std::errc::resource_unavailable_try_again};

void LogCaller(int code, void* from, int n) {
    HMODULE mod = nullptr;
    wchar_t path[MAX_PATH] = L"?";
    if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             static_cast<LPCWSTR>(from), &mod))
        ::GetModuleFileNameW(mod, path, MAX_PATH);
    const wchar_t* const slash = std::wcsrchr(path, L'\\');
    UE_LOGW("wine_cpp_error: a thread or mutex call failed (code %d) in %ls+0x%llX (call %d) -- thrown as an error",
            code, slash ? slash + 1 : path,
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(from) - reinterpret_cast<uintptr_t>(mod)), n);
}

[[noreturn]] void __cdecl ThrowCppError(int code) {
    void* const from = _ReturnAddress();
    const int n = g_calls.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= kLoggedCalls) LogCaller(code, from, n);
    const bool known = code >= 0 && code < static_cast<int>(std::size(kCodes));
    throw std::system_error(std::make_error_code(known ? kCodes[code] : std::errc::invalid_argument));
}

// `mod`'s import slot of MSVCP140's _Throw_Cpp_error, or null.
ULONGLONG* SlotOf(HMODULE mod) {
    auto* const b = reinterpret_cast<uint8_t*>(mod);
    const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(b + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return nullptr;
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (const auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(b + dir.VirtualAddress); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(b + d->Name), "msvcp140.dll") != 0 || !d->OriginalFirstThunk) continue;
        const auto* names = reinterpret_cast<const IMAGE_THUNK_DATA64*>(b + d->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA64*>(b + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            const auto* const byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(b + names->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(byName->Name), kName) == 0) return &slots->u1.Function;
        }
    }
    return nullptr;
}

// The slot of each of those two modules that has one. `say`: one not loaded, or without the import, is said in the log.
std::vector<ULONGLONG*> Slots(bool say) {
    std::vector<ULONGLONG*> out;
    for (const wchar_t* const name : kModules) {
        const HMODULE mod = ::GetModuleHandleW(name);
        ULONGLONG* const slot = mod ? SlotOf(mod) : nullptr;
        if (slot)
            out.push_back(slot);
        else if (say)
            UE_LOGI("wine_cpp_error: %ls %ls", name ? name : L"the game's exe",
                    mod ? L"does not import std::_Throw_Cpp_error" : L"is not loaded");
    }
    return out;
}

bool Write(ULONGLONG* slot) {
    DWORD old = 0;
    if (!::VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) return false;
    *slot = reinterpret_cast<ULONGLONG>(&ThrowCppError);
    DWORD tmp = 0;
    ::VirtualProtect(slot, sizeof(*slot), old, &tmp);
    return true;
}

}  // namespace

bool OnWine() {
    const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    return ntdll && ::GetProcAddress(ntdll, "wine_get_version");
}

void Install() {
    if (!OnWine()) return;
    const std::vector<ULONGLONG*> slots = Slots(true);
    size_t done = 0;
    for (ULONGLONG* const slot : slots) done += Write(slot) ? 1 : 0;
    if (done < slots.size())
        UE_LOGW("wine_cpp_error: %zu of %zu imports could not be written -- a failed thread or mutex call there still cannot "
                "be caught", slots.size() - done, slots.size());
    UE_LOGI("wine_cpp_error: under Wine -- a failed thread or mutex call in %zu module(s) is thrown as an error; where "
            "nobody catches it the game still ends", done);
}

Import FindImport() {
    const std::vector<ULONGLONG*> slots = Slots(false);
    if (slots.empty()) return {};
    Import i;
    i.call = reinterpret_cast<void (*)(int)>(*slots.front());
    i.ours = std::all_of(slots.begin(), slots.end(),
                         [](const ULONGLONG* s) { return *s == reinterpret_cast<ULONGLONG>(&ThrowCppError); });
    return i;
}

}  // namespace ue_wrap::wine_cpp_error
