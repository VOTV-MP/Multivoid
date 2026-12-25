// coop/net/lobby_access.cpp -- see coop/net/lobby_access.h.

#include "coop/net/lobby_access.h"

#include "ue_wrap/core/log.h"

namespace coop::net {

void LobbyAccess::Seed(const std::string& password) {
    std::lock_guard<std::mutex> lk(mutex_);
    value_.password = password;
    ++value_.generation;
    seeded_ = true;
}

void LobbyAccess::Unseed() {
    std::lock_guard<std::mutex> lk(mutex_);
    seeded_ = false;
}

bool LobbyAccess::Set(const std::string& password) {
    std::lock_guard<std::mutex> lk(mutex_);
    if (value_.password == password) return false;
    value_.password = password;
    ++value_.generation;
    return true;
}

LobbyAccess::Value LobbyAccess::Current() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return value_;
}

bool LobbyAccess::Locked() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return !value_.password.empty();
}

bool LobbyAccess::Seeded() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return seeded_;
}

bool LobbyAccess::RunSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("lobby_access selftest FAIL: %s", what);
    };

    LobbyAccess a;
    check(!a.Seeded() && !a.Locked(), "an unseeded value asks nobody and says it is unseeded");
    a.Seed("first");
    const Value seeded = a.Current();
    check(a.Seeded() && a.Locked() && seeded.password == "first", "a seed is read back and locks");
    check(!a.Set("first") && a.Current().generation == seeded.generation,
          "the same value answers false and keeps the generation");
    check(a.Set("second") && a.Current().generation > seeded.generation && a.Current().password == "second",
          "a new value moves the generation");
    check(a.Set("") && !a.Locked(), "an empty value asks nobody");
    const uint32_t beforeRestart = a.Current().generation;
    a.Seed("");
    check(a.Current().generation > beforeRestart, "seeding again keeps the generation growing");
    a.Unseed();
    check(!a.Seeded(), "a client's start leaves no host value");

    if (pass == total) {
        UE_LOGI("lobby_access selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("lobby_access selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::net
