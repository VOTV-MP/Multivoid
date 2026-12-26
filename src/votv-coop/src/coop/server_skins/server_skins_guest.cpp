// coop/server_skins/server_skins_guest.cpp -- the guest's side (see coop/server_skins/server_skins.h): the row that
// stands, the file received for it and what the body code is answered about it.
//
// The file is judged by the reader both sides share (coop/skin_file/skin_file), so nothing a host sent reaches the engine
// unchecked, and a file that says its body is an adult one is refused here whatever the row said.

#include "server_skins_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/policy.h"
#include "coop/dev/server_skin_red.h"  // [dev] what the drill breaks
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_file.h"
#include "coop/skin_file/skin_maker.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <memory>
#include <mutex>
#include <utility>

namespace coop::server_skins::detail::guest {
namespace {

namespace CF  = coop::content_fetch;
namespace CP  = coop::content_policy;
namespace FS  = coop::file_skins;
namespace Red = coop::dev::server_skin_red;
namespace SF  = coop::skin_file;

// The one row that stands.
struct Standing {
    bool on = false;
    Id id{};
    uint32_t bytes = 0;
    std::shared_ptr<const SF::Skin> skin;  // the file, once it landed
};

Standing g_row;
std::mutex g_titleMu;  // the title and the name it goes by are read on any thread
std::string g_title, g_hostName;
coop::net::RefusalTally g_tally{"server_skins"};  // what is only counted
std::string g_denied;       // [dev] why the last denied ask was denied
constexpr const char* kAdultRule = "the file says it is an adult one";
std::string g_refused;      // [dev] why the last refused file was refused
constexpr uint32_t kRowLines = 4;  // the line about a new row is said this often a connection, then counted
uint32_t g_rowLines = 0;

// The host's title as a name may be shown.
std::string Shown(const std::string& title) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(title.data(), title.size(), &wide)) return {};
    return coop::text::ToUtf8(coop::text::ComposeNfc(coop::text::FilterNameChars(wide)));
}

// The row goes: nobody wants its file, and what was built of it is asked for no more. `tell`: the screens hear it.
void Drop(bool tell) {
    if (!g_row.on) return;
    CF::Forget(kKind, g_row.id);
    SF::maker::ForgetServer();
    g_row = {};
    {
        std::lock_guard<std::mutex> lk(g_titleMu);
        g_title.clear();
        g_hostName.clear();
    }
    if (tell) FS::ServerSkinChanged(FS::ServerChange::Gone);
}

void Take(const Row& row) {
    if (row.gone) {
        if (g_row.on && g_row.id == row.id) Drop(true);
        return;
    }
    if (g_row.on && g_row.id == row.id) {  // the same row again, as after a join
        if (g_row.skin) CF::Named(kKind, g_row.id, g_row.bytes);
        else if (!Red::Is(Red::Arm::UnnamedRow)) CF::Announced(kKind, g_row.id, g_row.bytes);
        return;
    }
    Drop(false);  // one row stands at a time
    g_row = Standing{true, row.id, row.bytes, nullptr};
    {
        std::lock_guard<std::mutex> lk(g_titleMu);
        g_title = Shown(row.title);
        g_hostName = coop::skins::HostSkinName(row.id);
    }
    // At once: the row comes before the host's word that its list is whole, and the window lists what was announced.
    if (!Red::Is(Red::Arm::UnnamedRow)) CF::Announced(kKind, row.id, row.bytes);
    if (g_rowLines < kRowLines) {
        ++g_rowLines;
        UE_LOGI("server_skins: the host gives out a skin file of %u bytes", row.bytes);
    } else {
        g_tally.Note(coop::net::RefusalTally::kNoSender, "the host gave out another skin file -- only counted now",
                     coop::net::RefusalTally::Clock::now());
    }
    FS::ServerSkinChanged(FS::ServerChange::Row);
}

}  // namespace

void OnRow(const Row& row) { Take(row); }

void WorldReplaced() { Drop(false); }

void Clear() {
    WorldReplaced();
    g_denied.clear();
    g_refused.clear();
    g_rowLines = 0;
}

std::string RowTitle(const std::string& name) {
    std::lock_guard<std::mutex> lk(g_titleMu);
    return !name.empty() && name == g_hostName ? g_title : std::string();
}

bool RowStands(std::span<const uint8_t> id) {
    return g_row.on && id.size() == g_row.id.size() && std::memcmp(id.data(), g_row.id.data(), id.size()) == 0;
}

FS::Answer Ask(const std::string& name) {
    if (!g_row.on || name != g_hostName) return {FS::Wearable::No};
    if (!CP::MayShow(CP::Kind::Skins) || CF::Refused(kKind, g_row.id)) return {FS::Wearable::No};
    if (!g_row.skin) return {FS::Wearable::Making};  // on its way
    return SF::maker::AskServer(g_row.skin);
}

CF::Checked Check(const Id&, const uint8_t* bytes, size_t len) {
    auto skin = std::make_shared<SF::Skin>();
    const SF::Refusal why = SF::Check(bytes, len, *skin);
    if (why != SF::Refusal::None) return {nullptr, SF::RefusalName(why)};
    // Refused here, an adult file is neither kept on this PC nor landed, whether it came or was kept.
    if (skin->adult && !Red::Is(Red::Arm::SkipMark)) return {nullptr, kAdultRule};
    return {std::move(skin), nullptr};
}

CF::Landed Land(const Id& id, void* product) {
    if (!product) return CF::Landed::Refuse;
    SF::Skin& skin = *static_cast<SF::Skin*>(product);
    if (!g_row.on || g_row.id != id || g_row.skin) return CF::Landed::Kept;  // no row waits for it: dropped
    g_row.skin = std::make_shared<const SF::Skin>(std::move(skin));
    FS::ServerSkinChanged(FS::ServerChange::Landed);
    return CF::Landed::Kept;
}

void Told(CF::Told what, const Id& id, const char* rule) {
    if (what == CF::Told::Denied) g_denied = rule ? rule : "";
    if (what != CF::Told::Refused) return;
    g_refused = rule ? rule : "";
    UE_LOGW("server_skins: the host's skin file is refused for this connection (%s)", rule);
    if (g_row.on && g_row.id == id) FS::ServerSkinChanged(FS::ServerChange::Failed);
}

bool Holds(const Id& id) { return g_row.on && g_row.id == id && g_row.skin != nullptr; }

bool StandingRow(Id& id, bool& held) {
    if (!g_row.on) return false;
    id = g_row.id;
    held = g_row.skin != nullptr;
    return true;
}

coop::net::RefusalTally& Tally() { return g_tally; }
std::string DeniedRule() { return g_denied; }
std::string RefusedRule() { return g_refused; }
bool RefusedAsAdult() { return g_refused == kAdultRule; }

}  // namespace coop::server_skins::detail::guest
