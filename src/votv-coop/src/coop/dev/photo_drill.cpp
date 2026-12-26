// coop/dev/photo_drill.cpp -- see coop/dev/photo_drill.h.

#include "coop/dev/photo_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/photo/album_sync.h"
#include "coop/photo/photography_plus_sync.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"
#include "ue_wrap/devices/photography_plus.h"
#include "ue_wrap/world/economy.h"

#include <windows.h>

#include <initializer_list>
#include <string>
#include <vector>

namespace coop::dev::photo_drill {
namespace {

namespace PA = ue_wrap::photo_album;
namespace PP = ue_wrap::photography_plus;
namespace RV = coop::rig_verdict;

constexpr const char*    kTag = "photo";
constexpr const wchar_t* kList = L"photoIndexesEntitySpooky";
constexpr const wchar_t* kHostsOwn = L"specialItemCredits";
constexpr const wchar_t* kPage = L"purchasedHints";
constexpr const wchar_t* kHostMark = L"_DrillHost|";
constexpr const wchar_t* kClientMark = L"_DrillClient|";
constexpr int32_t        kForbiddenStep = 999;
constexpr ULONGLONG      kBoundMs = 180000;  // INVALID past it

enum class Step { Wait, Picture, List, Forbidden, Delete, Done };
Step                 g_step = Step::Wait;
ULONGLONG            g_start = 0;
int32_t              g_base = 0;   // the album's length before the drill: its pictures lie past it
int32_t              g_mine = -1;
std::vector<uint8_t> g_own, g_theirs;
bool                 g_mod = false;
int32_t              g_credits = 0;
int32_t              g_price = -1;   // -1: the page was bought before the drill
int32_t              g_points = 0;   // HOST: the balance a tick ago
bool                 g_bought = false;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::photo_drill);
    return mode;
}

void Say(RV::Outcome o, const char* why) {
    RV::Say(kTag, o, "%s", why);
    g_step = Step::Done;
}

// A flat baseline JPEG of the camera's size: every Huffman table holds one one-bit code, so the whole scan is zero bits.
// `shade` only changes the quantiser, which makes two pictures differ.
std::vector<uint8_t> MadePicture(uint8_t shade) {
    std::vector<uint8_t> j{0xFF, 0xD8};
    const auto put = [&j](std::initializer_list<int> v) { for (const int x : v) j.push_back(static_cast<uint8_t>(x)); };
    put({0xFF, 0xDB, 0, 67, 0});
    j.insert(j.end(), 64, shade);
    put({0xFF, 0xC0, 0, 17, 8, PA::kPhotoHeight >> 8, PA::kPhotoHeight & 0xFF, PA::kPhotoWidth >> 8, PA::kPhotoWidth & 0xFF, 3,
         1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0});
    for (const int table : {0x00, 0x10}) {
        put({0xFF, 0xC4, 0, 20, table, 1});
        j.insert(j.end(), 16, 0);
    }
    put({0xFF, 0xDA, 0, 12, 3, 1, 0, 2, 0, 3, 0, 0, 63, 0});
    j.insert(j.end(), PA::kPhotoWidth / 8 * (PA::kPhotoHeight / 8) * 3 * 2 / 8, 0);
    put({0xFF, 0xD9});
    return j;
}

bool Value(const wchar_t* id, PP::Value& out) {
    std::vector<PP::Value> all;
    PP::ReadAll(all);
    for (PP::Value& v : all)
        if (v.id == id) {
            out = std::move(v);
            return true;
        }
    return false;
}

bool WriteAsPlayer(const PP::Value& v) {
    if (!PP::Write(v)) return false;
    coop::photography_plus_sync::DevNoteWrite();
    return true;
}

bool Holds(int32_t index, const std::vector<uint8_t>& picture) {
    std::vector<uint8_t> b;
    return PA::Bytes(index, b) && b == picture;
}

// Where the other peer's picture lies, or -1.
int32_t Theirs() {
    for (int32_t i = g_base; i < PA::Count(); ++i)
        if (i != g_mine && Holds(i, g_theirs)) return i;
    return -1;
}

void Begin(bool host) {
    g_mod = PP::Present();
    PP::Value list, credits, page;
    if (g_mod && (!Value(kList, list) || !Value(kHostsOwn, credits) || !Value(kPage, page))) {
        Say(RV::Outcome::Invalid, "the mod lacks a value the drill writes");
        return;
    }
    if (host && (list.text.find(kHostMark) != std::wstring::npos || list.text.find(kClientMark) != std::wstring::npos)) {
        Say(RV::Outcome::Invalid, "this save holds an earlier run's entries");
        return;
    }
    g_base = PA::Count();
    g_own = MadePicture(host ? 8 : 9);
    g_theirs = MadePicture(host ? 9 : 8);
    coop::album_sync::DevCameraIsAsked();
    g_mine = PA::Count();
    if (!PA::Put(g_mine, g_own.data(), g_own.size())) {
        Say(RV::Outcome::Invalid, "the made picture did not go in the album");
        return;
    }
    if (g_mod) {
        g_credits = credits.number;
        if (!page.flag && !PP::UpgradePrice(kPage, g_price)) {
            Say(RV::Outcome::Invalid, "the page's price is unread");
            return;
        }
        if (host && g_price > 0) ue_wrap::economy::AddPoints(g_price);
        list.text += std::to_wstring(g_mine) + (host ? kHostMark : kClientMark);
        WriteAsPlayer(list);
    }
    g_step = Step::Picture;
    UE_LOGI("photo-drill: %s's picture is %d of %d, Photography Plus %s, the page %d", host ? "the host" : "the client", g_mine, g_base,
            g_mod ? "present" : "absent", g_price);
}

void ClientTick() {
    switch (g_step) {
    case Step::Picture:
        if (Theirs() < 0) return;
        UE_LOGI("photo-drill: the host's picture is here, number %d", Theirs());
        g_step = g_mod ? Step::List : Step::Delete;
        return;
    case Step::List: {
        PP::Value list, v;
        if (!Value(kList, list) || list.text.find(kHostMark) == std::wstring::npos || list.text.find(kClientMark) == std::wstring::npos)
            return;
        Value(kHostsOwn, v);
        v.number = g_credits + kForbiddenStep;
        WriteAsPlayer(v);
        g_step = Step::Forbidden;
        return;
    }
    case Step::Forbidden: {
        PP::Value v;
        if (!Value(kHostsOwn, v) || v.number != g_credits) return;
        UE_LOGI("photo-drill: the host's value came back over the client's own");
        if (g_price >= 0 && Value(kPage, v)) {
            v.flag = true;
            WriteAsPlayer(v);
        }
        g_step = Step::Delete;
        return;
    }
    case Step::Delete:
        UE_LOGI("photo-drill: the client deletes the host's picture: %s", PA::Clear(Theirs()) ? "ok" : "not done");
        g_step = Step::Done;
        return;
    default:
        return;
    }
}

void HostTick() {
    PP::Value list, credits, page;
    if (g_mod && (!Value(kList, list) || !Value(kHostsOwn, credits) || !Value(kPage, page))) return;
    if (g_mod && credits.number != g_credits) {
        Say(RV::Outcome::Fail, "the client's write of a host's value reached the host");
        return;
    }
    int32_t points = 0;
    ue_wrap::economy::ReadPoints(&points);
    if (g_price >= 0 && page.flag && !g_bought) {
        g_bought = true;
        if (points != g_points - g_price) {
            Say(RV::Outcome::Fail, "the page was not charged at its price");
            return;
        }
    }
    g_points = points;
    const bool lists = !g_mod || (list.text.find(kHostMark) != std::wstring::npos && list.text.find(kClientMark) != std::wstring::npos);
    if (Theirs() < 0 || !lists || (g_price >= 0 && !g_bought) || Holds(g_mine, g_own)) return;
    Say(RV::Outcome::Pass, g_mod ? "both pictures, both entries, the purchase, the refusal and the deletion"
                                 : "both pictures and the deletion (no Photography Plus here)");
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (Mode() == "off" || !session || g_step == Step::Done || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    const auto album = coop::album_sync::Read();
    if (g_step == Step::Wait) {
        coop::album_sync::DevHoldArrivals(true);   // until this peer's own picture is in
        if (host ? !session->AnyWorldReadyPeer() : !coop::net_pump::HasAnnouncedWorldReady()) return;
        if (g_start == 0) g_start = ::GetTickCount64();
    }
    if (::GetTickCount64() - g_start > kBoundMs) {
        Say(RV::Outcome::Invalid, "a step never came");
        return;
    }
    if (g_step == Step::Wait) {
        if (album.step == 0 || !PA::Ready()) return;
        if (!host && PP::Present() && !coop::photography_plus_sync::Read().whole) return;
        coop::album_sync::DevSetNoOwnNumbers(Mode() == "red");
        Begin(host);
        coop::album_sync::DevHoldArrivals(false);
        return;
    }
    std::vector<uint8_t> b;
    if (album.refused > 0 || (PA::Bytes(g_mine, b) && b != g_own)) {
        Say(RV::Outcome::Fail, "two pictures took one number");
        return;
    }
    if (host) HostTick();
    else ClientTick();
}

void OnDisconnect() {
    if (Mode() == "off") return;
    coop::album_sync::DevHoldArrivals(false);
    coop::album_sync::DevSetNoOwnNumbers(false);
    g_step = Step::Wait;
    g_start = 0;
    g_mine = -1;
    g_price = -1;
    g_bought = false;
}

}  // namespace coop::dev::photo_drill
