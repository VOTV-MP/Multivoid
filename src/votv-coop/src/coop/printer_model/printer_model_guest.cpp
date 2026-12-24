// coop/printer_model/printer_model_guest.cpp -- the guest's side of the kind (see coop/printer_model/printer_model.h):
// where each model a job or object names stands (the player's own folder, the host's file written out, or a box), what of
// the host's rows is offered for download, the check of a file that arrived and what is written of it.
//
// The check is the reader both sides share (coop/printer_model/model_file), over the whole file, so nothing a host sent
// reaches a parser of the engine or of its plugins. The own folder is hashed, and a file written out, on the module's
// worker.

#include "printer_model_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "coop/printer_model/model_expand.h"
#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_folder.h"
#include "coop/printer_model/model_names.h"
#include "coop/printer_model/model_rows.h"
#include "coop/printer_model/model_worker.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::printer_model::detail::guest {
namespace {

namespace CF = coop::content_fetch;
namespace CP = coop::content_policy;
namespace fs = std::filesystem;
using Buffer = std::vector<uint8_t>;

// A model written out, per file and name.
struct Written {
    enum class State : uint8_t { Writing, Done, Failed };
    State state = State::Writing;
    fs::path root;  // Done: the asset folder to load from
};

GuestRows g_table;
std::unordered_map<Id, uint32_t, CF::IdHash> g_kept;       // the files in the work area, by their length
std::map<std::pair<Id, std::wstring>, Written> g_written;
std::vector<StandingFn> g_listeners;
OwnFolderFn g_ownFolder = nullptr;
bool g_saidBound = false;
constexpr size_t kRulesKept = 64;            // [dev] the refusals the model drill reads
std::vector<std::string> g_refusedRules;
uint32_t g_generation = 1;                                 // a result of a cleared table is dropped

fs::path FileRel(const Id& id) { return fs::path(L"in") / (HexName(id.data(), id.size()) + L".vpm"); }

void Fire(uint64_t hash, const std::wstring& name) {
    for (const StandingFn fn : g_listeners) fn(hash, name);
}

// Every (hash, name) the test takes, told that its standing may have moved. The listeners may read the table.
template <class Test>
void FireWhere(Test test) {
    std::vector<std::pair<uint64_t, std::wstring>> moved;
    for (const auto& [hash, row] : g_table.All())
        for (const GuestRows::Name& n : row.names)
            if (test(row, n)) moved.emplace_back(hash, n.name);
    for (const auto& [hash, name] : moved) Fire(hash, name);
}

void StartWrite(const Id& id, uint32_t bytes, const std::wstring& name) {
    const fs::path root = WorkRoot();
    Written& written = g_written[{id, name}];
    if (root.empty() || CheckModelName(coop::text::ToUtf8Exact(name)) != Refusal::None) {
        written.state = Written::State::Failed;
        return;
    }
    worker::Post([root, id, bytes, name, generation = g_generation] {
        fs::path folder;
        worker::Guarded([&] {
            if (WorkTree().Open(root) && Expand(WorkTree(), FileRel(id), bytes, id, name))
                folder = WorkTree().Folder() / ExpandedRoot(id);
        });
        worker::PostDone([id, name, folder, generation] {
            if (generation != g_generation) return;
            Written& done = g_written[{id, name}];
            done.state = folder.empty() ? Written::State::Failed : Written::State::Done;
            done.root = folder;
            if (folder.empty()) {
                UE_LOGW("printer_model: '%ls' could not be written out -- the box stays", name.c_str());
                return;
            }
            FireWhere([&](const GuestRows::Row& row, const GuestRows::Name& n) {
                return row.has && row.id == id && n.name == name;
            });
        });
    });
}

// The row's file, when it is here, is written under every name whose own folder is not the host's.
void WriteWanted(const GuestRows::Row& row) {
    const Id* const file = row.File();
    const auto kept = file ? g_kept.find(*file) : g_kept.end();
    if (kept == g_kept.end()) return;
    for (const GuestRows::Name& n : row.names)
        if (n.own == Own::No && !g_written.count({*file, n.name})) StartWrite(*file, kept->second, n.name);
}

void Apply(const GuestRows::Due& due) {
    for (const Id& id : due.withdraw) CF::Forget(kFileKind, id);
    for (const GuestRows::Due::File& f : due.announce) {
        if (g_kept.count(f.id)) CF::Named(kFileKind, f.id, f.bytes);
        else CF::Announced(kFileKind, f.id, f.bytes);
    }
    if (due.listEnd) CP::offer::OnListEnd();
}

void OnChecked(uint64_t hash, const std::wstring& name, bool own) {
    GuestRows::Due due;
    g_table.Checked(hash, name, own, due);
    Apply(due);
    if (const GuestRows::Row* const row = g_table.Find(hash)) WriteWanted(*row);
    Fire(hash, name);
}

void StartCheck(uint64_t hash, const std::wstring& name) {
    // The rig's seam (the dev row printer_model_fake): its game copies share one asset folder, so a guest is told to read
    // as lacking every model, or as holding another copy.
    static const std::string fake = coop::config::ResolveEnum(coop::config_registry::rows::printer_model_fake);
    const fs::path dir = g_ownFolder && fake != "missing" && fake != "differs" ? g_ownFolder(name) : fs::path();
    if (dir.empty()) {
        OnChecked(hash, name, false);
        return;
    }
    worker::Post([dir, hash, name, generation = g_generation] {
        bool same = false;
        worker::Guarded([&] {
            std::vector<FolderFile> files;
            bool read = ListFolder(dir, name, files);
            FolderHash own;
            for (const FolderFile& f : files) read = read && own.Add(f);
            same = read && own.Value() == hash;
        });
        worker::PostDone([hash, name, same, generation] {
            if (generation == g_generation) OnChecked(hash, name, same);
        });
    });
}

}  // namespace

Standing StandingOf(uint64_t hash, const std::wstring& name) {
    Standing box;
    if (hash == 0) return box;
    GuestRows::Due due;
    if (g_table.Named(hash, name, due)) {
        Apply(due);
        StartCheck(hash, name);
    }
    const GuestRows::Name* const n = g_table.Find(hash, name);
    if (!n || n->own == Own::Checking) return box;  // past the bound on names, or not known yet
    if (n->own == Own::Yes) return Standing{Standing::Where::Own, {}};
    const GuestRows::Row* const row = g_table.Find(hash);
    const Id* const file = row->File();
    if (!file || !CP::MayShow(CP::Kind::Models)) return box;
    WriteWanted(*row);
    const auto written = g_written.find({*file, name});
    if (written == g_written.end() || written->second.state != Written::State::Done) return box;
    return Standing{Standing::Where::Host, written->second.root};
}

void OnStandingChange(StandingFn fn) {
    if (fn && std::find(g_listeners.begin(), g_listeners.end(), fn) == g_listeners.end()) g_listeners.push_back(fn);
}

void SetOwnFolder(OwnFolderFn fn) { g_ownFolder = fn; }

void OnPolicyChange() {
    FireWhere([](const GuestRows::Row& row, const GuestRows::Name& n) { return row.has && n.own == Own::No; });
}

void OnRow(const coop::net::PrinterModelRowPayload& p) {
    Id id{};
    std::memcpy(id.data(), p.id, id.size());
    GuestRows::Due due;
    const bool taken = g_table.Add(p.hash, id, p.bytes, due);
    Apply(due);
    if (!taken && !g_saidBound) {
        g_saidBound = true;
        UE_LOGW("printer_model: the host names more models than this guest keeps rows for -- the rest stay boxes");
    }
    if (const GuestRows::Row* const row = g_table.Find(p.hash)) WriteWanted(*row);
}

void OnListEnd() {
    GuestRows::Due due;
    g_table.ListEnd(due);
    Apply(due);
}

CF::Checked Check(const Id&, const uint8_t* bytes, size_t len) {
    Model model;
    const Refusal why = ReadModel(bytes, len, model);
    if (why != Refusal::None) return {nullptr, RefusalName(why)};
    return {std::make_shared<Buffer>(bytes, bytes + len), nullptr};
}

CF::Landed Land(const Id& id, void* product) {
    const fs::path root = WorkRoot();
    if (root.empty() || !product) return CF::Landed::Refuse;
    const Buffer& file = *static_cast<const Buffer*>(product);
    g_kept[id] = static_cast<uint32_t>(file.size());
    worker::Post([root, id, file = Buffer(file), generation = g_generation] {
        bool written = false;
        worker::Guarded([&] { written = WorkTree().Open(root) && WorkTree().Write(FileRel(id), file); });
        if (written) return;
        worker::PostDone([id, generation] {
            if (generation != g_generation) return;
            g_kept.erase(id);
            UE_LOGW("printer_model: a model file did not go into the work area -- the box stays");
        });
    });
    // The write-out is queued behind the file's own write.
    for (const auto& [hash, row] : g_table.All())
        if (row.has && row.id == id) WriteWanted(row);
    return CF::Landed::Kept;
}

void Told(CF::Told what, const Id&, const char* rule) {
    if (what != CF::Told::Refused) return;
    UE_LOGW("printer_model: a model file is refused for this connection (%s)", rule);
    if (g_refusedRules.size() < kRulesKept) g_refusedRules.emplace_back(rule ? rule : "");
}

std::vector<std::string> RefusedRules() { return g_refusedRules; }

bool Holds(const Id& id) { return g_kept.count(id) != 0; }

void Clear() {
    ++g_generation;
    g_table.Clear();
    g_kept.clear();
    g_written.clear();
    g_refusedRules.clear();
    g_saidBound = false;
}

}  // namespace coop::printer_model::detail::guest
