// coop/printer_model/printer_model_guest.cpp -- the guest's side of the kind (see coop/printer_model/printer_model.h):
// the rows the host told it, the check of a file that arrived and what is kept of it.
//
// The check is the reader both sides share (coop/printer_model/model_file), over the whole file, so nothing a host sent
// reaches a parser of the engine or of its plugins.

#include "printer_model_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_worker.h"
#include "coop/printer_model/printer_model.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <filesystem>
#include <memory>
#include <unordered_set>
#include <vector>

namespace coop::printer_model::detail::guest {
namespace {

namespace CF = coop::content_fetch;
using Buffer = std::vector<uint8_t>;

std::unordered_set<Id, CF::IdHash> g_held;  // the files kept in the work area; game thread
uint32_t g_generation = 1;

}  // namespace

void OnRow(const coop::net::PrinterModelRowPayload& row) {
    Id id{};
    std::memcpy(id.data(), row.id, id.size());
    if (g_held.count(id)) CF::Named(kFileKind, id, row.bytes);
    else CF::Announced(kFileKind, id, row.bytes);
}

CF::Checked Check(const Id&, const uint8_t* bytes, size_t len) {
    Model model;
    const Refusal why = ReadModel(bytes, len, model);
    if (why != Refusal::None) return {nullptr, RefusalName(why)};
    return {std::make_shared<Buffer>(bytes, bytes + len), nullptr};
}

CF::Landed Land(const Id& id, void* product) {
    const std::filesystem::path root = WorkRoot();
    if (root.empty() || !product) return CF::Landed::Refuse;
    g_held.insert(id);
    worker::Post([root, id, bytes = *static_cast<const Buffer*>(product), generation = g_generation] {
        const bool written = WorkTree().Open(root) &&
                             WorkTree().Write(std::filesystem::path(L"in") / (HexName(id) + L".vpm"), bytes);
        if (written) return;
        worker::PostDone([id, generation] {
            if (generation != g_generation) return;
            g_held.erase(id);
            UE_LOGW("printer_model: a model file did not go into the work area -- the box stays");
        });
    });
    return CF::Landed::Kept;
}

void Told(CF::Told what, const Id&, const char* rule) {
    if (what == CF::Told::Refused) UE_LOGW("printer_model: a model file is refused for this connection (%s)", rule);
}

bool Holds(const Id& id) { return g_held.count(id) != 0; }

void Clear() {
    ++g_generation;
    g_held.clear();
}

}  // namespace coop::printer_model::detail::guest
