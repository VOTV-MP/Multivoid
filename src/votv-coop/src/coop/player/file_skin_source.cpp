// coop/player/file_skin_source.cpp -- see coop/player/file_skin_source.h.

#include "coop/player/file_skin_source.h"

#include <algorithm>
#include <atomic>
#include <vector>

namespace coop::file_skins {
namespace {

Source g_source;                                  // written once, before g_installed publishes it
std::atomic<const Source*> g_installed{nullptr};

const Source* Installed() { return g_installed.load(std::memory_order_acquire); }

ServerSource g_server;                                  // written once, before g_serverInstalled publishes it
std::atomic<const ServerSource*> g_serverInstalled{nullptr};

const ServerSource* Server() { return g_serverInstalled.load(std::memory_order_acquire); }

std::vector<ServerChangedFn>& ServerSubscribers() {
    static std::vector<ServerChangedFn> v;
    return v;
}

}  // namespace

void Install(const Source& source) {
    g_source = source;
    g_installed.store(&g_source, std::memory_order_release);
}

std::string TitleOf(const std::string& name) {
    const Source* const s = Installed();
    return s ? s->title(name) : std::string();
}

bool Held(const std::string& name) {
    const Source* const s = Installed();
    return s && s->held(name);
}

Answer Ask(const std::string& name) {
    const Source* const s = Installed();
    return s ? s->ask(name) : Answer{};
}

void Refresh() {
    if (const Source* const s = Installed()) s->refresh();
}

void Stop() {
    if (const Source* const s = Installed()) s->stop();
}

void InstallServer(const ServerSource& source) {
    g_server = source;
    g_serverInstalled.store(&g_server, std::memory_order_release);
}

std::string SharedId(const std::string& name) {
    const ServerSource* const s = Server();
    return s ? s->sharedId(name) : std::string();
}

bool OnlyMine(const std::string& name) {
    const ServerSource* const s = Server();
    return !s || s->onlyMine(name);
}

std::string RowTitle(const std::string& name) {
    const ServerSource* const s = Server();
    return s ? s->rowTitle(name) : std::string();
}

bool RowStands(std::span<const uint8_t> id) {
    const ServerSource* const s = Server();
    return s && s->rowStands(id);
}

Answer AskServer(const std::string& name) {
    const ServerSource* const s = Server();
    return s ? s->ask(name) : Answer{};
}

void SubscribeServer(ServerChangedFn fn) {
    std::vector<ServerChangedFn>& v = ServerSubscribers();
    if (fn && std::find(v.begin(), v.end(), fn) == v.end()) v.push_back(fn);
}

void ServerSkinChanged(ServerChange change) {
    for (const ServerChangedFn fn : ServerSubscribers()) fn(change);
}

}  // namespace coop::file_skins
