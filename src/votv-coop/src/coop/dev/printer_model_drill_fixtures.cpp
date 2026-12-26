// coop/dev/printer_model_drill_fixtures.cpp -- what the printer model drill's host writes: its models in the rig's printer
// folder, with the model import probe's writers, and one picture on a frame, with the picture drill's. Each file is an
// ordinary one a player could have made: an obj with an mtl of two materials, RGB pictures with a pHYs chunk and a lamp cfg
// with a filter. See coop/dev/printer_model_drill.h.

#include "printer_model_drill_detail.h"

#include "model_import_fixtures.h"
#include "picture_drill_detail.h"

#include "coop/dev/rig_asset_folder.h"
#include "coop/net/crc32.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/actors/main_gamemode_pictures.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <vector>

namespace coop::dev::printer_model_drill::detail {

namespace FX  = coop::dev::model_import_probe::fixtures;
namespace PIC = coop::dev::picture_drill::detail;
namespace PF  = coop::dev::picture_drill::detail::fixture;
namespace E   = ue_wrap::engine;
namespace fs  = std::filesystem;

namespace {

constexpr auto kList = ue_wrap::main_gamemode_pictures::List::PicsH;  // a frame of size 0 reads it
constexpr int kTextureSide = 64;
constexpr size_t kPhysAt = 33;                                        // behind the signature and the IHDR chunk

int g_picture = 0;                 // HangPicture's step
uint32_t g_posts = 0;
ue_wrap::CachedObjRef g_piece;

std::wstring Folder(const std::wstring& root, const char* key) {
    return root + L"\\meshes\\printer\\" + ModelName(key);
}

// `png` with a pHYs chunk (72 dpi) after its header, as a painting program leaves one.
std::string WithPhys(std::string png) {
    if (png.size() < kPhysAt) return png;
    std::string chunk("\0\0\0\x09pHYs\0\0\x0b\x13\0\0\x0b\x13\x01", 17);
    const uint32_t crc = coop::net::Crc32(reinterpret_cast<const uint8_t*>(chunk.data()) + 4, chunk.size() - 4);
    for (int shift = 24; shift >= 0; shift -= 8) chunk += static_cast<char>((crc >> shift) & 0xFF);
    png.insert(kPhysAt, chunk);
    return png;
}

std::string Cfg(int lamp, const std::string& model) {
    return "filter_diffuse_mB=1\nfilter_diffuse_" + model +
           "=1\nphysical_material=8\nemissive_strength=0\nis_lamp=1\nlamp_color=(R=1,G=0,B=0)\nlamp_offset=(X=0,Y=0,Z=0)\n"
           "lamp_intensity=" + std::to_string(lamp) +
           "\nlamp_attenuation=2500\nlamp_shadows=0\nhealth=0\nimpact_resistance=0\ndamage_resistance=0\nlight_toggle=1\n";
}

bool Put(const std::wstring& path, const std::string& bytes) {
    unsigned long error = 0;
    if (!bytes.empty() && FX::Put(path, bytes, &error)) return true;
    Invalid("a model file could not be written (Win32 %lu)", error);
    return false;
}

}  // namespace

std::wstring ModelName(const char* key) {
    return L"pmd" + std::to_wstring(::GetCurrentProcessId()) + coop::text::FromUtf8Lossy(key, std::strlen(key));
}

bool RigFolder(std::wstring& root) {
    std::string dir, why;
    if (!coop::dev::rig_asset_folder::Check(&dir, &why)) {
        Invalid("%s", why.c_str());
        return false;
    }
    root = coop::text::FromUtf8Lossy(dir.data(), dir.size());
    std::replace(root.begin(), root.end(), L'/', L'\\');
    return true;
}

void SweepModels(const std::wstring& rigRoot) {
    std::error_code ec;
    size_t gone = 0;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(fs::path(rigRoot) / L"meshes" / L"printer", ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring leaf = it->path().filename().wstring();
        if (it->is_directory(ec) && leaf.size() > 3 && leaf.compare(0, 3, L"pmd") == 0 && leaf[3] >= L'0' && leaf[3] <= L'9')
            old.push_back(it->path());
    }
    for (const fs::path& p : old)
        if (fs::remove_all(p, ec) != static_cast<std::uintmax_t>(-1)) ++gone;
    if (gone) Fact("removed %zu model folder(s) a killed run left", gone);
}

bool WriteModel(const std::wstring& rigRoot, const char* key, int lamp, float halfCm) {
    const std::wstring dir = Folder(rigRoot, key);
    const std::string name = coop::text::ToUtf8(ModelName(key));
    // A seed of the run and the model, so no two runs' files are the same bytes and none is already kept by a guest.
    const uint32_t seed = static_cast<uint32_t>(::GetCurrentProcessId()) * 31u + static_cast<uint32_t>(std::strlen(key)) * 7u +
                          static_cast<uint32_t>(static_cast<unsigned char>(key[0])) +
                          static_cast<uint32_t>(static_cast<unsigned char>(key[std::strlen(key) - 1])) * 131u;
    return Put(dir + L"\\" + ModelName(key) + L".obj", FX::CubeObj(halfCm, "mtllib a.mtl\n", "usemtl mA\n", "usemtl mB\n")) &&
           Put(dir + L"\\a.mtl", "newmtl mA\nKd 1 0 0\nnewmtl mB\nKd 0 1 0\n") &&
           Put(dir + L"\\diffuse_mB.png", WithPhys(FX::Png(kTextureSide, seed))) &&
           Put(dir + L"\\diffuse_" + ModelName(key) + L".png", WithPhys(FX::Png(kTextureSide, seed + 1))) &&
           Put(dir + L"\\properties.cfg", Cfg(lamp, name));
}

bool WriteLamp(const std::wstring& rigRoot, const char* key, int lamp) {
    return Put(Folder(rigRoot, key) + L"\\properties.cfg", Cfg(lamp, coop::text::ToUtf8(ModelName(key))));
}

int HangPicture(const std::wstring& rigRoot) {
    switch (g_picture) {
    case 0:
        PF::ArmWatch();
        g_picture = 1;
        return 0;
    case 1:
        if (!PF::WatchReady()) return 0;
        if (!PF::Write(rigRoot, {kList})) {
            Invalid("the picture files could not be written");
            return -1;
        }
        g_posts = PF::Posts();
        if (!PF::Import()) {
            Invalid("the game's importAssets did not run");
            return -1;
        }
        g_picture = 2;
        return 0;
    case 2: {
        if (PF::Posts() == g_posts) return 0;
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!PF::Listed(kList, 0) || !me || !E::TryGetActorLocation(me, at)) {
            Invalid("the game's list does not hold the picture, or the host could not be placed");
            return -1;
        }
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        void* const piece = PIC::SpawnPiece(PIC::FrameKind(0), {at.X - fwd.Y * PIC::kSpawnAheadCm, at.Y + fwd.X * PIC::kSpawnAheadCm, at.Z});
        if (!piece) {
            Invalid("the frame did not spawn");
            return -1;
        }
        g_piece.Set(piece);
        g_picture = 3;
        return 0;
    }
    case 3: {
        void* const piece = g_piece.Get();
        if (!piece) {
            Invalid("the frame is gone");
            return -1;
        }
        if (!PIC::EidOf(piece)) return 0;
        if (!PIC::CallPick(piece, PF::Name(0))) {
            Invalid("the host's pick of the picture did not run");
            return -1;
        }
        g_picture = 4;
        Fact("hung a picture on a frame");
        return 1;
    }
    default:
        return 1;
    }
}

void RemoveFixtures() {
    if (g_picture > 0) {
        if (void* const a = g_piece.Get()) E::DestroyActor(a);
        g_piece.Reset();
        PF::End();
        g_picture = 0;
    }
    size_t left = 0;
    const size_t gone = FX::RemoveAll(&left);
    if (gone || left) Fact("removed %zu model file(s), %zu would not go", gone, left);
}

}  // namespace coop::dev::printer_model_drill::detail
