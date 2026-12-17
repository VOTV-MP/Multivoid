// coop/dev/voice_engine_drill_camcorder.cpp -- the voice engine drill's camcorder arm: the game's own camcorder records while the speaker's
// tone plays through the engine, and the wav the camcorder's plugin leaves holds the tone. See coop/dev/voice_engine_drill.h.
//
// The camcorder (prop_vidcam_C) records through the gamemode's camera manager (rcm_manager, RCM_cameraManager_C on the MSC_Record plugin), which is
// set to record MasterSubmixDefault (RCM_cameraManager.cpp: SetRecordingSettings' SubmixToRecord): the engine's master mix, the one the engine
// voices play into and the miniaudio path does not. The plugin's merger joins its wav into the mp4 and deletes the wav, so the wav is caught by
// copying it out of the capture folders while it exists. Events: the camera is recording; two speaker spurts open (the first of them whole);
// the export begins and ends.

#include "voice_engine_drill_detail.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr double kRecordingBoundMs = 20000.0;   // the camera must be recording this long after its LMB (INVALID otherwise)
constexpr double kExportBoundMs = 15000.0;      // the export is seen to begin and end within this of the stop (INVALID otherwise)
constexpr double kBlockSec = 0.25;
constexpr double kLoudDb = -50.0;               // the tone's loudest blocks are at least this loud...
constexpr double kAboveQuietDb = 15.0;          // ...and this far above the wav's quietest
constexpr double kPi = 3.14159265358979323846;

enum class Phase { Start, WaitRecording, Record, Export };

struct Wav {
    int rate = 0;
    std::vector<float> mono;   // the channels' mean
};

struct State {
    Phase phase = Phase::Start;
    double phaseMs = 0;
    int opened = 0;
    FILETIME since{};
    bool sawExport = false;
    std::wstring pluginCopy;
    int64_t pluginSize = -1;
    uint32_t dropBase = 0;   // the jam's dropped-frame total when the camera began recording
};
State g;

void* Obj(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(obj) + off) : nullptr;
}

int Bool(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return -1;
    return (static_cast<const uint8_t*>(obj)[off] & mask) ? 1 : 0;
}

std::wstring Str(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? ue_wrap::field_io::ReadFStringAt(obj, off) : std::wstring();
}

void* Manager() {
    void* const m = Obj(ue_wrap::world_singleton::Gamemode(), L"rcm_manager");
    return m && R::IsLive(m) ? m : nullptr;
}

bool CallWithPlayer(void* obj, const wchar_t* fn, void* player) {
    void* const f = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr;
    ue_wrap::ParamFrame p(f);
    if (!p.valid()) return false;
    if (player && R::FindParamOffset(f, L"player") >= 0) p.Set<void*>(L"player", player);
    return ue_wrap::Call(obj, p);
}

std::wstring CopyPath() {
    const std::wstring base = ue_wrap::paths::ModDataDir();
    return base.empty() ? base : base + L"\\voice_engine_drill_camcorder.wav";
}

// The capture folders the plugin writes to: the manager's VideoCapDir and its recording settings' OutputDirectory.
std::vector<std::wstring> CaptureDirs(void* manager) {
    std::vector<std::wstring> dirs;
    for (const wchar_t* name : {L"VideoCapDir", L"OutputDirectory"}) {
        std::wstring d = Str(manager, name);
        while (!d.empty() && (d.back() == L'/' || d.back() == L'\\')) d.pop_back();
        if (!d.empty() && std::find(dirs.begin(), dirs.end(), d) == dirs.end()) dirs.push_back(d);
    }
    return dirs;
}

// The largest wav the capture folders gained since the drill began is copied out whenever it has grown, since the plugin's merger deletes it.
void CatchPluginWav(void* manager) {
    for (const std::wstring& dir : CaptureDirs(manager)) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = ::FindFirstFileW((dir + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (::CompareFileTime(&fd.ftLastWriteTime, &g.since) < 0) continue;
            const std::wstring path = dir + L"\\" + fd.cFileName;
            const int64_t size = (static_cast<int64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            const std::wstring ext = path.size() > 4 ? path.substr(path.size() - 4) : std::wstring();
            if ((ext == L".wav" || ext == L".WAV") && size > g.pluginSize && ::CopyFileW(path.c_str(), CopyPath().c_str(), FALSE)) {
                g.pluginSize = size;
                g.pluginCopy = path;
            }
        } while (::FindNextFileW(h, &fd));
        ::FindClose(h);
    }
}

uint32_t U32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

// A wav's frames as mono floats (16-bit PCM or 32-bit float); false when it is not one or holds no frame.
bool ReadWav(const std::wstring& path, Wav& out) {
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    std::vector<uint8_t> bytes;
    if (::GetFileSizeEx(h, &size) && size.QuadPart > 44 && size.QuadPart < (1ll << 30)) {
        bytes.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        if (!::ReadFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr)) got = 0;
        bytes.resize(got);
    }
    ::CloseHandle(h);
    if (bytes.size() < 44 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) return false;
    uint16_t tag = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    size_t dataAt = 0, dataLen = 0;
    for (size_t at = 12; at + 8 <= bytes.size();) {
        const uint32_t len = U32(&bytes[at + 4]);
        if (std::memcmp(&bytes[at], "fmt ", 4) == 0 && at + 8 + 16 <= bytes.size()) {
            tag = U16(&bytes[at + 8]);
            channels = U16(&bytes[at + 10]);
            rate = U32(&bytes[at + 12]);
            bits = U16(&bytes[at + 22]);
        } else if (std::memcmp(&bytes[at], "data", 4) == 0) {
            dataAt = at + 8;
            dataLen = (std::min<size_t>)(len, bytes.size() - dataAt);   // a wav still being written names a longer data chunk
            break;
        }
        at += 8 + len + (len & 1u);
    }
    const bool pcm16 = tag == 1 && bits == 16, f32 = tag == 3 && bits == 32;
    if (!(pcm16 || f32) || channels == 0 || rate == 0 || dataAt == 0) return false;
    const size_t frameBytes = static_cast<size_t>(channels) * (bits / 8);
    const size_t frames = dataLen / frameBytes;
    if (frames == 0) return false;
    out.rate = static_cast<int>(rate);
    out.mono.assign(frames, 0.f);
    for (size_t i = 0; i < frames; ++i) {
        double sum = 0;
        for (int c = 0; c < channels; ++c) {
            const uint8_t* p = &bytes[dataAt + i * frameBytes + static_cast<size_t>(c) * (bits / 8)];
            float v;
            if (pcm16) v = static_cast<float>(static_cast<int16_t>(U16(p)) / 32768.0);
            else std::memcpy(&v, p, 4);
            sum += v;
        }
        out.mono[i] = static_cast<float>(sum / channels);
    }
    return true;
}

// The level, dBFS, of a sine at `hz` in x[0..n): twice the Goertzel magnitude over n; -120 is silence.
double ToneDb(const float* x, size_t n, double hz, double rate) {
    if (n == 0) return -120.0;
    const double w = 2.0 * kPi * hz / rate;
    const double coeff = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double s0 = x[i] + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
    const double amplitude = 2.0 * std::sqrt(power > 0.0 ? power : 0.0) / static_cast<double>(n);
    return amplitude > 1e-6 ? 20.0 * std::log10(amplitude) : -120.0;
}

// The verdict: the tone's loudest blocks (90th percentile) are audible and well above the wav's quietest (10th percentile).
void Judge() {
    Wav w;
    if (g.pluginSize < 0 || !ReadWav(CopyPath(), w)) {
        Invalid("the camcorder's own wav was not caught or did not read as a wav");
        return;
    }
    const size_t block = static_cast<size_t>(kBlockSec * w.rate);
    std::vector<double> db;
    for (size_t at = 0; block > 0 && at + block <= w.mono.size(); at += block) db.push_back(ToneDb(&w.mono[at], block, ToneHz(), w.rate));
    if (db.size() < 4) {
        Invalid("the camcorder's wav holds %zu blocks of %.2f s: too short to judge", db.size(), kBlockSec);
        return;
    }
    std::sort(db.begin(), db.end());
    const double quiet = db[db.size() / 10], loud = db[db.size() * 9 / 10];
    if (loud >= kLoudDb && loud - quiet >= kAboveQuietDb)
        Pass("the camcorder's wav holds the %.0f Hz tone: loudest blocks %.1f dBFS, quietest %.1f (%zu blocks of %.2f s)", ToneHz(), loud, quiet,
             db.size(), kBlockSec);
    else
        Fail("the camcorder's wav does not hold the %.0f Hz tone: loudest blocks %.1f dBFS, quietest %.1f (%zu blocks of %.2f s)", ToneHz(), loud,
             quiet, db.size(), kBlockSec);
}

}  // namespace

bool CamcorderStep(void* player, bool spurtOpened, uint32_t jamDropped) {
    const double now = NowMs();
    void* const manager = Manager();
    switch (g.phase) {
    case Phase::Start: {
        if (!manager) {
            Invalid("the gamemode has no camera manager (rcm_manager) to record with");
            return true;
        }
        ::GetSystemTimeAsFileTime(&g.since);
        void* cls = ue_wrap::object_index::ClassByName(L"prop_vidcam_C");
        if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_vidcam.prop_vidcam_C");
        ue_wrap::FVector at{};
        const ue_wrap::FVector f = E::GetActorForwardVector(player);
        void* const cam = cls && E::TryGetActorLocation(player, at) ? E::SpawnActor(cls, {at.X + f.X * 80.f, at.Y + f.Y * 80.f, at.Z}) : nullptr;
        bool collected = false;
        const bool held = cam && E::CallMainPlayerHoldObject(player, cam, collected);
        void* const hand = Obj(player, L"holding_actor");
        if (!held || !hand) {
            Invalid("the camcorder could not be taken into the hand");
            return true;
        }
        // The manager's battery is filled (a spawned camcorder holds none), then the camcorder's own LMB begins the recording.
        const int32_t battery = R::FindPropertyOffset(R::ClassOf(manager), L"batteryPower");
        if (battery >= 0) *reinterpret_cast<float*>(static_cast<char*>(manager) + battery) = 100.f;
        Info("camcorder: LMB pressed (ran=%d)", CallWithPlayer(hand, L"playerHandUse_LMB", player) ? 1 : 0);
        g.phaseMs = now;
        g.phase = Phase::WaitRecording;
        return false;
    }
    case Phase::WaitRecording:
        if (manager && Bool(manager, L"bIsRecording") == 1) {
            Info("the camcorder is recording: waiting for two speaker spurts to open (the first is recorded whole)");
            g.opened = 0;
            g.dropBase = jamDropped;
            g.phaseMs = now;
            g.phase = Phase::Record;
        } else if (now - g.phaseMs > kRecordingBoundMs) {
            Invalid("the camcorder was not recording %.0f s after its LMB (bIsRecording=%d)", kRecordingBoundMs / 1000.0,
                    manager ? Bool(manager, L"bIsRecording") : -1);
            return true;
        }
        return false;
    case Phase::Record:
        // The recording's own end (the game stopped it, or the manager went) ends the wait: the spurts that were to open inside it did not.
        if (!manager || Bool(manager, L"bIsRecording") != 1) {
            Invalid("the camcorder stopped with %d of 2 spurts", g.opened + (spurtOpened ? 1 : 0));
            return true;
        }
        // The recording itself jams the radios: a radio frame of the speaker dropped now means its spurts are radio and none will open.
        if (jamDropped != g.dropBase) {
            Invalid("the jam dropped %u radio frames of the speaker; the camcorder arm needs voice_radio_hold off", jamDropped - g.dropBase);
            return true;
        }
        if (spurtOpened && ++g.opened == 2) {
            void* const fn = manager ? R::FindDispatchFunctionCached(R::ClassOf(manager), L"stopRecord") : nullptr;
            Info("the manager's stopRecord ran=%d", fn && R::CallFunction(manager, fn, nullptr) ? 1 : 0);
            g.phaseMs = now;
            g.phase = Phase::Export;
        }
        return false;
    case Phase::Export: {
        if (manager) CatchPluginWav(manager);
        // The event that ends the plugin's side: its export, seen to begin and then to finish (its merger has taken or deleted the wav).
        const int exporting = manager ? Bool(manager, L"bIsExporting") : -1;
        if (exporting == 1) g.sawExport = true;
        if (g.sawExport && exporting == 0) {
            Judge();
            return true;
        }
        if (now - g.phaseMs > kExportBoundMs) {
            Invalid("the camcorder's export was not seen to begin and end within %.0f s of its stop (export seen=%d)", kExportBoundMs / 1000.0,
                    g.sawExport ? 1 : 0);
            return true;
        }
        return false;
    }
    }
    return true;
}

void CamcorderReset() { g = State{}; }

}  // namespace coop::dev::voice_engine_drill::detail
