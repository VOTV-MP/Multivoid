// coop/dev/photo_trip_drill.cpp -- see coop/dev/photo_trip_drill.h.

#include "coop/dev/photo_trip_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/photo/album_sync.h"
#include "coop/photo/photo_trip.h"
#include "coop/photo/photography_plus_sync.h"
#include "coop/session/net_pump.h"
#include "coop/session/pause_guard.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/photo_album.h"
#include "ue_wrap/devices/photography_plus.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

namespace coop::dev::photo_trip_drill {
namespace {

namespace F  = ue_wrap::field_io;
namespace PA = ue_wrap::photo_album;
namespace PP = ue_wrap::photography_plus;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char*    kTag = "photo_trip";
constexpr const wchar_t* kWayOut = L"skullzone_C";
constexpr const wchar_t* kOpen = L"hellCameraLinked";
constexpr const wchar_t* kStage = L"hellQuestStage";
constexpr const wchar_t* kLeftBy = L"saveFileToHell";
constexpr const wchar_t* kCameFrom = L"saveFileFromHell";
constexpr const wchar_t* kPicture = L"photoTextureFromHell";
constexpr const wchar_t* kList = L"photoIndexesEntitySpooky";
constexpr uint8_t        kTripShade = 11, kDreamShade = 12;
constexpr ULONGLONG      kBoundMs = 180000;  // INVALID past it

enum class Step { Wait, Trip, Judge, Done };
Step      g_step = Step::Wait;
ULONGLONG g_start = 0;
size_t    g_entries = 0;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::photo_trip_drill);
    return mode;
}

void Say(RV::Outcome o, const std::string& why) {
    RV::Say(kTag, o, "%s", why.c_str());
    g_step = Step::Done;
}

bool Read(const wchar_t* id, PP::Value& out) {
    std::vector<PP::Value> all;
    PP::ReadAll(all);
    for (PP::Value& v : all)
        if (v.id == id) {
            out = std::move(v);
            return true;
        }
    return false;
}

size_t Entries() {
    PP::Value v;
    return Read(kList, v) ? static_cast<size_t>(std::count(v.text.begin(), v.text.end(), L'|')) : 0;
}

// A flat baseline JPEG of the camera's size (coop/dev/photo_drill's): one one-bit code a table, the scan all zero bits.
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

int32_t Find(uint8_t shade) {
    const std::vector<uint8_t> made = MadePicture(shade);
    std::vector<uint8_t> b;
    for (int32_t i = PA::Count() - 1; i >= 0; --i)
        if (PA::Bytes(i, b) && b == made) return i;
    return -1;
}

// The game pauses with the way out open, and the guard undoes it, in one call: what the mod noted, or `why`.
std::wstring Leave(std::string& why) {
    void* const way = ue_wrap::world_singleton::Find(kWayOut);
    const int32_t al = way ? R::FindPropertyOffset(R::ClassOf(way), L"al") : -1;
    if (al < 0 || !F::WriteBoolProperty(way, L"active", true)) {
        why = "the level's way out is not here";
        return {};
    }
    float& at = *reinterpret_cast<float*>(static_cast<uint8_t*>(way) + al);
    const float was = at;
    at = 2.f;
    const bool paused = ue_wrap::engine::SetGamePaused(true) && ue_wrap::engine::IsGamePaused();
    coop::pause_guard::Tick(true);
    const bool undone = !ue_wrap::engine::IsGamePaused();
    at = was;
    F::WriteBoolProperty(way, L"active", false);
    if (!paused || !undone) why = paused ? "the pause was not undone" : "the game did not pause";
    PP::Value v;
    Read(kLeftBy, v);
    return v.text;
}

bool Left(bool host) {
    std::string why;
    const std::wstring noted = Leave(why);
    if (!why.empty()) return Say(RV::Outcome::Invalid, why), false;
    const std::wstring slot = ue_wrap::save_slots_screen::ReadPlayState().slotName;
    const bool ok = host ? !noted.empty() && noted == slot : noted.rfind(L"multivoid ", 0) == 0;
    UE_LOGI("photo-trip-drill: the %s's trip is noted '%ls' (its save '%ls')", host ? "host" : "client", noted.c_str(), slot.c_str());
    if (!ok) Say(RV::Outcome::Fail, std::string("the ") + (host ? "host" : "client") + "'s trip was not noted");
    return ok;
}

void HostTick() {
    if (g_step == Step::Wait) {
        PP::Value open, stage;
        if (!Read(kOpen, open) || !Read(kStage, stage)) return;
        open.flag = true;
        stage.number = 0;
        PP::Write(open);
        PP::Write(stage);
        coop::photography_plus_sync::NoteOwnWrite();
        g_entries = Entries();
        g_step = Step::Judge;
        Left(true);
        return;
    }
    PP::Value stage;
    if (!Read(kStage, stage) || stage.number != 2 || Find(kTripShade) < 0 || Find(kDreamShade) < 0 || Entries() < g_entries + 2) return;
    Say(RV::Outcome::Pass, "both trips noted; the client's photograph from another level and its dream's are in the album with " +
                               std::to_string(Entries() - g_entries) + " entries, the quest's step done");
}

bool DreamPhoto() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* mod = nullptr;
    for (void* const m : ue_wrap::object_index::InstancesWhere([](void* cls, void*) {
             const wchar_t* const n = ue_wrap::object_index::ClassListedName(cls);
             return n && std::wstring(n) == L"ModActor_C";
         }))
        if (R::IsLive(m) && PP::IsModActor(m)) mod = m;
    void* const fn = mod ? R::FindFunction(R::ClassOf(mod), L"Handle Photo") : nullptr;
    const int32_t index = fn && gm ? coop::album_sync::AddOwn(MadePicture(kDreamShade)) : -1;
    if (index < 0) return false;
    PP::NoteAlbumEnd(index);
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !F::WriteBoolProperty(gm, L"dreaming", true)) return false;
    const bool ran = ue_wrap::Call(mod, f);
    F::WriteBoolProperty(gm, L"dreaming", false);
    coop::photography_plus_sync::NoteOwnWrite();
    UE_LOGI("photo-trip-drill: the client's dream photograph is picture %d", index);
    return ran;
}

void ClientTick() {
    PP::Value stage, open, from, picture;
    if (!Read(kStage, stage) || !Read(kOpen, open)) return;
    if (g_step == Step::Wait) {
        if (stage.number != 0 || !open.flag || !Left(false)) return;   // the host's stage is not here yet, or it is a verdict
        if (!Read(kCameFrom, from) || !Read(kPicture, picture)) return Say(RV::Outcome::Invalid, "the mod lacks a value the drill writes");
        PP::Value left;
        Read(kLeftBy, left);
        from.text = left.text;
        picture.text = coop::photo_trip::DevAsText(MadePicture(kTripShade));
        PP::Write(from);
        PP::Write(picture);
        coop::photo_trip::DevLookAgain();
        g_step = Step::Trip;
        return;
    }
    if (g_step == Step::Trip && Find(kTripShade) >= 0) {
        g_step = Step::Judge;
        if (!DreamPhoto()) Say(RV::Outcome::Invalid, "the dream photograph was not taken");
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (Mode() == "off" || !session || g_step == Step::Done || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (host ? !session->AnyWorldReadyPeer() : !(coop::net_pump::HasAnnouncedWorldReady() && coop::photography_plus_sync::Read().whole)) return;
    if (!PP::Present() || !PA::Ready() || coop::album_sync::Read().step == 0) return;
    if (g_start == 0) g_start = ::GetTickCount64();
    if (::GetTickCount64() - g_start > kBoundMs) return Say(RV::Outcome::Invalid, "a step never came");
    coop::photo_trip::DevSetOff(Mode() == "red");
    if (host) HostTick();
    else ClientTick();
}

void OnDisconnect() {
    if (Mode() == "off") return;
    coop::photo_trip::DevSetOff(false);
    g_step = Step::Wait;
    g_start = 0;
}

}  // namespace coop::dev::photo_trip_drill
