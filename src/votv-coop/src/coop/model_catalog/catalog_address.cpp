// coop/model_catalog/catalog_address.cpp -- see catalog_address.h.

#include "catalog_address.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <mutex>

namespace coop::model_catalog::address {
namespace {

constexpr const char* kListHost = "wootguy.github.io:443";
constexpr const char* kFileHost = "wootdata.github.io:443";

// The site spreads its models over 32 folders by the hash of the name.
constexpr uint32_t kFolders = 32;

std::string& BaseText() {
    static std::string* const base = new std::string;   // a thread may read it while the process ends
    return *base;
}

Url At(std::string_view base, const char* host, std::string path) {
    return Url{base.empty() ? std::string(host) : std::string(base), std::move(path)};
}

}  // namespace

std::string Encode(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(bytes.size() * 3);
    for (const char c : bytes) {
        const auto b = static_cast<unsigned char>(c);
        const bool plain = (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') || b == '-' ||
                           b == '_' || b == '.' || b == '~';
        if (plain) {
            out += c;
        } else {
            out += '%';
            out += kHex[b >> 4];
            out += kHex[b & 15];
        }
    }
    return out;
}

Url ListUrl(std::string_view base, coop::catalog_cache::ListFile which) {
    using coop::catalog_cache::ListFile;
    const char* file = which == ListFile::Models ? "models" : which == ListFile::Tags ? "tags" : "versions";
    return At(base, kListHost, std::string("/pmodels/database/hl/") + file + ".json");
}

Url FileUrl(std::string_view base, std::string_view name, coop::catalog_cache::Kind kind) {
    using coop::catalog_cache::Kind;
    const char* tail = kind == Kind::Small   ? "_small.png"
                       : kind == Kind::Large ? "_large.png"
                       : kind == Kind::Model ? ".mdl"
                                             : "t.mdl";
    const std::string encoded = Encode(name);
    return At(base, kFileHost,
              "/hlmodels_data_" + std::to_string(coop::catalog_cache::SiteHash(name) % kFolders) + "/models/player/" +
                  encoded + "/" + encoded + tail);
}

bool IsLoopbackBase(std::string_view base) {
    for (const std::string_view head : {std::string_view("http://127.0.0.1:"), std::string_view("http://[::1]:")}) {
        if (base.substr(0, head.size()) != head) continue;
        const std::string_view port = base.substr(head.size());
        if (port.empty() || port.size() > 5) return false;
        uint32_t number = 0;
        for (const char c : port) {
            if (c < '0' || c > '9') return false;
            number = number * 10 + static_cast<uint32_t>(c - '0');
        }
        return number >= 1 && number <= 65535;
    }
    return false;
}

void ReadBase() {
    static std::once_flag once;
    std::call_once(once, [] {
        const std::string value = coop::config::ResolveString(coop::config_registry::rows::catalog_base);
        if (value.empty()) return;
        if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty() || !IsLoopbackBase(value)) {
            UE_LOGW("model_catalog: catalog_base is taken only as a loopback address in a rig's game, so it is not");
            return;
        }
        BaseText() = value;
        UE_LOGI("model_catalog: a developer's address stands in for the site");
    });
}

const std::string& Base() { return BaseText(); }

}  // namespace coop::model_catalog::address
