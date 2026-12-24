// coop/printer_model/model_work.cpp -- the work area of the printer models and the session their files are served in.
// See printer_model_detail.h.

#include "printer_model_detail.h"

#include "ue_wrap/core/paths.h"

#include <string>

namespace coop::printer_model::detail {
namespace {

coop::net::Session* g_session = nullptr;  // game thread

}  // namespace

Tree& WorkTree() {
    // Never destroyed: the worker may still use it as the process ends, and the lock goes with the process.
    static Tree* const tree = new Tree;
    return *tree;
}

std::filesystem::path WorkRoot() {
    const std::wstring& data = ue_wrap::paths::ModDataDir();
    return data.empty() ? std::filesystem::path() : std::filesystem::path(data) / L"printer_models";
}

coop::net::Session* Sess() { return g_session; }

void SetSess(coop::net::Session* session) { g_session = session; }

}  // namespace coop::printer_model::detail
