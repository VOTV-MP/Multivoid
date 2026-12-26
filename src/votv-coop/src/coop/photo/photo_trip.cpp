// coop/photo/photo_trip.cpp -- see coop/photo/photo_trip.h.

#include "coop/photo/photo_trip.h"

#include "coop/content_policy/policy.h"
#include "coop/net/session.h"
#include "coop/photo/album_sync.h"
#include "coop/photo/photography_plus_sync.h"
#include "coop/session/net_pump.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"
#include "ue_wrap/devices/photography_plus.h"

#include <algorithm>
#include <string>

namespace coop::photo_trip {
namespace {

namespace PA = ue_wrap::photo_album;
namespace PP = ue_wrap::photography_plus;

constexpr const wchar_t* kLeftBy = L"saveFileToHell";       // the save a trip began in; one letter for a repeated trip
constexpr const wchar_t* kCameFrom = L"saveFileFromHell";   // the same, written when the photograph is taken
constexpr const wchar_t* kPicture = L"photoTextureFromHell";
constexpr const wchar_t* kStage = L"hellQuestStage";
constexpr const wchar_t* kEntry = L"hellSpecial";
constexpr int32_t        kStageDone = 2;

constexpr const wchar_t kDigits[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

coop::net::Session* g_session = nullptr;
bool                g_looked = false;  // CLIENT: this session's look is done
bool                g_off = false;     // [dev]

bool IsClient() {
    return g_session && g_session->running() && g_session->connected() && g_session->role() == coop::net::Role::Client;
}

bool Read(const wchar_t* id, PP::Value& out) {
    std::vector<PP::Value> all;
    PP::ReadAll(all);
    const auto it = std::find_if(all.begin(), all.end(), [id](const PP::Value& v) { return v.id == id; });
    if (it == all.end()) return false;
    out = std::move(*it);
    return true;
}

// The host this client plays with, as a name no save has. Empty when its key is not known.
std::wstring HostMark() {
    const std::string key = coop::content_policy::HostKey();
    return key.empty() ? std::wstring() : L"multivoid " + std::wstring(key.begin(), key.end());
}

std::vector<uint8_t> FromText(const std::wstring& s) {
    std::vector<uint8_t> out;
    uint32_t bits = 0;
    int have = 0;
    for (const wchar_t c : s) {
        const wchar_t* const at = std::find(kDigits, kDigits + 64, c);
        if (at == kDigits + 64) break;
        bits = (bits << 6) | static_cast<uint32_t>(at - kDigits);
        have += 6;
        if (have < 8) continue;
        have -= 8;
        out.push_back(static_cast<uint8_t>(bits >> have));
    }
    return out;
}

void GiveBack() {
    PP::Value from, picture, stage;
    const std::wstring mark = HostMark();
    if (mark.empty() || !Read(kCameFrom, from) || from.text != mark || !Read(kPicture, picture) || picture.text.empty()) return;
    if (!Read(kStage, stage) || stage.number >= kStageDone) return;   // the base has this photograph from somebody
    const std::vector<uint8_t> jpeg = FromText(picture.text);
    const int32_t index = coop::album_sync::AddOwn(jpeg);
    if (index < 0) {
        UE_LOGW("photo_trip: the photograph brought back (%zu bytes) did not go in the album", jpeg.size());
        return;
    }
    PP::NoteAlbumEnd(index);
    const bool noted = PP::NoteSpecialPhoto(kEntry);
    stage.number = kStageDone;
    PP::Write(stage);
    coop::photography_plus_sync::NoteOwnWrite();
    from.text.clear();
    picture.text.clear();
    PP::Write(from);
    PP::Write(picture);
    PP::SaveOwnFile();
    UE_LOGI("photo_trip: a photograph brought back is picture %d (%zu bytes), its entry %s", index, jpeg.size(), noted ? "made" : "NOT made");
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void OnPauseUndone() {
    if (g_off || !PP::Present() || !PP::NotePaused() || !IsClient()) return;
    PP::Value v;
    if (!Read(kLeftBy, v) || v.text.size() < 2) return;   // no trip began, or a repeated one
    const std::wstring mark = HostMark();
    if (mark.empty() || v.text == mark) return;
    v.text = mark;
    if (PP::Write(v) && PP::SaveOwnFile()) UE_LOGI("photo_trip: this player leaves for another level, noted under the host's key");
}

void Tick() {
    if (g_looked || !IsClient() || !coop::photography_plus_sync::Read().whole || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::album_sync::Read().step == 0 || !PA::Ready() || !PP::Present())
        return;
    g_looked = true;
    GiveBack();
}

void OnDisconnect() { g_looked = false; }

std::wstring DevAsText(const std::vector<uint8_t>& bytes) {
    std::wstring out;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const size_t n = std::min<size_t>(3, bytes.size() - i);
        uint32_t v = 0;
        for (size_t k = 0; k < 3; ++k) v = (v << 8) | (k < n ? bytes[i + k] : 0u);
        for (size_t k = 0; k < 4; ++k) out.push_back(k <= n ? kDigits[(v >> (18 - 6 * k)) & 63] : L'=');
    }
    return out;
}

void DevLookAgain() { g_looked = false; }
void DevSetOff(bool off) { g_off = off; }

}  // namespace coop::photo_trip
