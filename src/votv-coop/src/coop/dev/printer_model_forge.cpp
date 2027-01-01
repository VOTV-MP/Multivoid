// coop/dev/printer_model_forge.cpp -- see coop/dev/printer_model_forge.h. Each forged file starts from the made one, read by the
// guest's own reader so its parts are valid, and breaks ONE thing:
//   bad1  a usemtl name with a path in it        bad4  a cfg of 100,000 lines
//   bad2  a vertex that is not a number          bad5  a texture whose header says 4096 x 4096
//   bad3  an obj stream longer than announced    bad6  an entry of a role that does not exist
// Runs on the module's worker, which alone touches the work area.

#include "coop/dev/printer_model_forge.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/crc32.h"
#include "coop/net/sha256.h"
#include "coop/printer_model/model_convert.h"
#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_tree.h"
#include "coop/printer_model/printer_model.h"

#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::dev::printer_model_forge {
namespace {

namespace PM = coop::printer_model;

constexpr uint32_t kForgedSide = 4096;
constexpr uint32_t kShortBy = 16;            // bytes the obj entry announces short of what its stream holds
constexpr int      kCfgLines = 100000;
constexpr size_t   kIhdrAt = 16;             // a PNG's width, behind its signature and its IHDR's length and type
constexpr size_t   kIhdrCrcAt = 29;

std::atomic<bool> g_failed{false};  // written on the module's worker, read by the drill on the game thread

PM::Entry Text(PM::Role role, const std::string& text) {
    PM::Entry e;
    e.role = role;
    e.rawBytes = static_cast<uint32_t>(text.size());
    PM::PackText(text, e.packed);
    return e;
}

void PutBe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

std::filesystem::path OutRel(const uint8_t* id) {
    return std::filesystem::path(L"out") / (PM::HexName(id, 32) + L".vpm");
}

// The forged entries of kind `k` (1..6) from the made model's parts; empty when the model lacks what the kind breaks.
std::vector<PM::Entry> Entries(const PM::Model& m, int k) {
    std::string obj = m.obj, cfg = m.cfg;
    if (k == 1) obj += "usemtl a\\..\\b\nf 1 2 3\n";
    if (k == 2) obj = "v nan 0 0\n" + obj;
    if (k == 4) {
        cfg.clear();
        for (int i = 0; i < kCfgLines; ++i) cfg += "health=0\n";
    }
    std::vector<PM::Entry> out;
    out.push_back(Text(PM::Role::Obj, obj));
    if (k == 3 && out.back().rawBytes > kShortBy) out.back().rawBytes -= kShortBy;
    if (m.hasMtl) out.push_back(Text(PM::Role::Mtl, m.mtl));
    if (m.hasCfg || k == 4) out.push_back(Text(PM::Role::Cfg, cfg));
    for (const PM::Texture& t : m.textures) {
        PM::Entry e{t.role, t.name, static_cast<uint32_t>(t.png.size()), t.png};
        out.push_back(std::move(e));
    }
    if (k != 5 && k != 6) return out;
    if (m.textures.empty()) return {};
    if (k == 5) {
        PM::Entry& e = out[out.size() - m.textures.size()];
        if (e.packed.size() < kIhdrCrcAt + 4) return {};
        PutBe32(e.packed.data() + kIhdrAt, kForgedSide);
        PutBe32(e.packed.data() + kIhdrAt + 4, kForgedSide);
        PutBe32(e.packed.data() + kIhdrCrcAt, coop::net::Crc32(e.packed.data() + 12, 17));
    } else {
        PM::Entry e = out.back();
        e.role = static_cast<PM::Role>(7);
        out.push_back(std::move(e));
    }
    return out;
}

void Forge(const std::wstring& name, PM::Tree& tree, PM::Converted& made) {
    const size_t at = name.rfind(L"bad");
    if (at == std::wstring::npos || at + 4 != name.size() || name.back() < L'1' || name.back() > L'6') return;
    const int k = name.back() - L'0';
    std::vector<uint8_t> file, forged;
    PM::Model model;
    uint8_t id[32] = {};
    bool done = false;
    if (tree.Read(OutRel(made.id), made.bytes, file) &&
        PM::ReadModel(file.data(), file.size(), model) == PM::Refusal::None) {
        const std::vector<PM::Entry> entries = Entries(model, k);
        done = !entries.empty() && PM::Serialize(entries, forged) == PM::Refusal::None &&
               coop::net::Sha256(forged.data(), forged.size(), id) && tree.Write(OutRel(id), forged);
    }
    if (!done) {
        g_failed = true;
        UE_LOGW("printer_model_forge: model bad%d could not be forged -- its own file goes", k);
        return;
    }
    std::memcpy(made.id, id, sizeof(made.id));
    made.bytes = static_cast<uint32_t>(forged.size());
    made.file = tree.Folder() / OutRel(id);
    UE_LOGI("printer_model_forge: model bad%d replaced by a forged file of %u bytes", k, made.bytes);
}

}  // namespace

void Install() {
    static const bool s_on = coop::config::ResolveFlag(coop::config_registry::rows::prn_forge);   // read once: this runs per frame
    if (s_on) PM::dev::SetForge(&Forge);
}

bool Failed() { return g_failed; }

}  // namespace coop::dev::printer_model_forge
