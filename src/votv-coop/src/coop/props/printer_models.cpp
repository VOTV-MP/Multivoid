// coop/props/printer_models.cpp -- see coop/props/printer_models.h.

#include "coop/props/printer_models.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/printer_model/model_folder.h"
#include "coop/printer_model/model_names.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <system_error>
#include <vector>

namespace coop::printer_models {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace fs = std::filesystem;

// The game's gamemode, found through the object index (no walk of the object array) and kept until its slot says it is gone.
void* Gamemode() {
    static ue_wrap::CachedObjRef ref;
    if (void* const live = ref.Get()) return live;
    void* found = nullptr;
    if (void* const cls = OI::ClassByName(L"mainGamemode_C"))
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            void*& out = *static_cast<void**>(ctx);
            if (!out && obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) out = obj;
        }, &found);
    ref.Set(found);
    return found;
}

// lib_C's GetAssetFolder: the gamemode's `assetFolder`, or the player's local app data.
fs::path AssetFolder() {
    static R::InstanceOffset assetFolderOffset{L"assetFolder"};
    void* const gm = Gamemode();
    const int32_t off = gm ? assetFolderOffset.Of(gm) : -1;
    std::wstring set = off >= 0 ? ue_wrap::field_io::ReadFStringAt(gm, off) : std::wstring();
    if (!set.empty()) return fs::path(set);
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = ::GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (!n || n >= MAX_PATH) return {};
    return fs::path(buf) / L"VotV" / L"Assets";
}

// The signature of a model folder from outside (coop/printer_model/model_folder): a listing reads each file's attributes
// with the directory entry, so a call is one listing and no read of a file. A model whose signature is the one its hash was
// made under has the same hash, so N printed objects of one model, and every later event naming it, hash once; any file of
// the folder rewritten in place (a texture, a material, a file in a subfolder) moves its size or time and so the signature.
struct Cached {
    uint64_t signature = 0;
    uint64_t hash = 0;
};
std::map<std::wstring, Cached> g_cache;

uint64_t ModelHashOnDisc(const std::wstring& name);
uint64_t g_foldersRead = 0;  // game thread

std::wstring Lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(::towlower(c)); });
    return s;
}

}  // namespace

bool IsPlainName(const std::wstring& name) {
    if (name.empty() || name == L"." || name.find(L"..") != std::wstring::npos) return false;
    for (wchar_t c : name)
        if (coop::printer_model::IsRefusedPathChar(c)) return false;
    const std::string u = ToUtf8(name);
    return !u.empty() && u.size() <= 95;
}

fs::path ModelDir(const std::wstring& name) {
    if (!IsPlainName(name)) return {};
    const fs::path root = AssetFolder();
    return root.empty() ? fs::path() : root / L"meshes" / L"printer" / name;
}

bool HasModel(const std::wstring& name) {
    const fs::path dir = ModelDir(name);
    if (dir.empty()) return false;
    std::error_code ec;
    return fs::is_regular_file(dir / (name + L".obj"), ec);
}

uint64_t FoldersRead() { return g_foldersRead; }

uint64_t ModelHash(const std::wstring& name) {
    if (!IsPlainName(name)) return 0;
    // The rig's seam (the dev row printer_model_fake): its game copies share one asset folder, so a peer is told to read as
    // lacking every model
    // (missing) or as holding another copy of each (differs).
    static const std::string fake = coop::config::ResolveEnum(coop::config_registry::rows::printer_model_fake);
    if (fake == "missing") return 0;
    if (fake == "differs") return ModelHashOnDisc(name) ^ 0x5a5a5a5a5a5a5a5aull;
    return ModelHashOnDisc(name);
}

namespace {
uint64_t ModelHashOnDisc(const std::wstring& name) {
    const fs::path dir = ModelDir(name);
    if (dir.empty()) return 0;
    ++g_foldersRead;
    // The folder is listed and signed on each call; its bytes are read only when that signature is new. A read is on the
    // game thread, in the event that asked (a print's start, a printed object's state); it is bounded by one model's folder
    // and happens once per signature.
    std::vector<coop::printer_model::FolderFile> files;
    if (!coop::printer_model::ListFolder(dir, name, files)) return 0;
    const uint64_t sig = coop::printer_model::ListSignature(files);
    Cached& c = g_cache[Lower(name)];
    if (c.hash && c.signature == sig) return c.hash;
    coop::printer_model::FolderHash hash;
    for (const coop::printer_model::FolderFile& f : files)
        if (!hash.Add(f)) return 0;
    c.signature = sig;
    c.hash = hash.Value();
    UE_LOGI("printer_models: '%ls' is %zu file(s), hash %016llx", name.c_str(), files.size(),
            static_cast<unsigned long long>(c.hash));
    return c.hash;
}
}  // namespace

std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n : 0, '\0');
    if (n > 0) ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring FromUtf8(const char* s, size_t len) {
    if (!s || !len) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s, static_cast<int>(len), nullptr, 0);
    std::wstring out(n > 0 ? n : 0, L'\0');
    if (n > 0) ::MultiByteToWideChar(CP_UTF8, 0, s, static_cast<int>(len), out.data(), n);
    return out;
}

}  // namespace coop::printer_models
