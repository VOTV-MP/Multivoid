// coop/dev/custompic_measure_apply.cpp -- the custom-picture measure drill's M3: the client's apply, tried on the host.
//
// The 1024 px bytes M1 captured are decoded with LowEntry's BytesToImage (the whiteboard's decode), the texture's Filter is set
// to Nearest as importAssets does, and the texture and the name `mv_measure0` are appended to the gamemode's `posters` and
// `filenames_posters`. A custom poster (poster_c_C) is spawned, its `filename` written and its own setPoster called, and its
// dynamic material's "tex" parameter is read back through MaterialInstanceDynamic::K2_GetTextureParameterValue. Then the
// gamemode's importAssets is called (the settings' refresh button's call): the name's presence in the list, and what the
// poster's material still holds without a repaint, are read after kSettleFrames drill ticks; the entry is re-appended, the
// poster repainted and read again. The decoded texture is pinned for the drill's life: the lists hold the only other reference.
// Seams: ue_wrap/actors/whiteboard (DecodeImage), ue_wrap/core/field_io (the array append), fname_utils, reflection, asset_load.

#include "custompic_measure_detail.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace coop::dev::custompic_measure::detail {
namespace {

namespace WB = ue_wrap::whiteboard_draw;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace FIO = ue_wrap::field_io;

constexpr float kDegToRad = 3.14159265358979f / 180.f;
constexpr float kAheadCm = 200.f;                 // the poster stands this far in front of the camera
constexpr const wchar_t* kPosterName = L"mv_measure0";

// The facts M3 owes, in the order they are said: an abort says `skipped` for each one not yet said.
constexpr const char* kOwed[] = {"cp.S1024.texbytes", "cp.apply.tex", "cp.refresh.kept", "cp.refresh.restored"};
constexpr int kOwedCount = static_cast<int>(sizeof(kOwed) / sizeof(kOwed[0]));

enum class Ph : uint8_t { Decode, Spawn, WaitMat, Apply, Refresh, Settle, Restore, Gate, Done };

Ph g_ph = Ph::Decode;
int g_owed = 0;                 // the first owed fact not yet said
int g_wait = 0;
uint64_t g_since = 0;
ue_wrap::GcPin g_pin;           // the decoded texture
ue_wrap::CachedObjRef g_poster;
ue_wrap::CachedObjRef g_gm;
R::FName g_name{};
int32_t g_offPosters = -1, g_offNames = -1, g_offFilename = -1, g_offDynmat = -1;

uint64_t Now() { return ::GetTickCount64(); }

void Said(int owed) { g_owed = owed + 1; }

// The drill's own end for M3: every owed fact not yet said says why, the poster goes, the step is over.
int Abort(const char* why) {
    for (int i = g_owed; i < kOwedCount; ++i) Skipped(kOwed[i], why);
    g_owed = kOwedCount;
    if (g_ph != Ph::Gate) SkipGate(why);
    if (g_poster.Alive()) E::DestroyActor(g_poster.Get());
    g_poster.Reset();
    g_ph = Ph::Done;
    return 1;
}

const char* Classify(void* tex) { return !tex ? "null" : tex == g_pin.Raw() ? "appended" : "other"; }

void* Material() {
    void* const poster = g_poster.Get();
    void* mat = nullptr;
    if (!poster || g_offDynmat < 0) return nullptr;
    std::memcpy(&mat, static_cast<const uint8_t*>(poster) + g_offDynmat, sizeof(mat));
    return mat && R::IsLive(mat) ? mat : nullptr;
}

// The material's "tex" texture parameter. False when the engine call did not run.
bool ReadTex(void* mat, void*& out) {
    out = nullptr;
    void* const cls = R::FindClass(L"MaterialInstanceDynamic");
    void* const fn = cls ? R::FindFunction(cls, L"K2_GetTextureParameterValue") : nullptr;
    if (!fn || !mat || !ue_wrap::fname_utils::Resolved()) return false;
    const std::vector<R::ParamInfo> ps = R::FunctionParams(fn);
    const R::FName tex = ue_wrap::fname_utils::StringToFName(L"tex");
    ue_wrap::ParamFrame f(fn);
    if (ps.empty() || !f.valid() || !f.data() || ps[0].offset < 0 || ps[0].offset + static_cast<int32_t>(sizeof(tex)) > f.FrameSize())
        return false;
    std::memcpy(static_cast<uint8_t*>(f.data()) + ps[0].offset, &tex, sizeof(tex));
    if (!ue_wrap::Call(mat, f)) return false;
    out = f.Get<void*>(L"ReturnValue");
    return true;
}

void SayTex(const char* fact, void* mat) {
    void* tex = nullptr;
    if (ReadTex(mat, tex)) Fact(fact, "%s", Classify(tex));
    else Fact(fact, "UNMEASURABLE (K2_GetTextureParameterValue did not run)");
}

// poster_C::setPoster by the dispatch an instance of its class would make (poster_c_C declares none of its own).
bool Paint() {
    void* const poster = g_poster.Get();
    void* const fn = poster ? R::FindDispatchFunction(R::ClassOf(poster), L"setPoster", nullptr) : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(poster, f);
}

// The name and then the texture onto the end of the gamemode's two lists, so the index the game finds the name at is the index
// of the texture.
bool AppendBoth(void* gm) {
    void* const tex = g_pin.Raw();
    return FIO::AppendToArrayField(gm, g_offNames, &g_name, static_cast<int32_t>(sizeof(g_name))) &&
           FIO::AppendToArrayField(gm, g_offPosters, &tex, static_cast<int32_t>(sizeof(tex)));
}

void ListCounts(void* gm, int32_t& posters, int32_t& names) {
    const FIO::TArrayView* const p = reinterpret_cast<const FIO::TArrayView*>(static_cast<const uint8_t*>(gm) + g_offPosters);
    const FIO::TArrayView* const n = reinterpret_cast<const FIO::TArrayView*>(static_cast<const uint8_t*>(gm) + g_offNames);
    posters = p->num;
    names = n->num;
}

// ---- the phases ----------------------------------------------------------------------------------------------------------

int Decode(const Capture& s1024) {
    if (!s1024.ok) return Abort("no 1024 px bytes: M1 did not capture them");
    void* const tex = WB::DecodeImage(s1024.png.data(), s1024.png.size());
    if (!tex) return Abort("LowEntry's BytesToImage returned no texture");
    if (!g_pin.Pin(tex)) return Abort("the decoded texture could not be pinned");
    int32_t w = s1024.w, h = s1024.h;
    std::string how;
    if (!TextureSize(tex, w, h, how)) how = "the PNG's own size (no size accessor resolved)";
    else how += " on the decoded texture";
    int32_t filterOff = R::FindPropertyOffset(R::ClassOf(tex), L"Filter");
    if (filterOff >= 0) {
        uint8_t before = 0, nearest = 0;
        std::memcpy(&before, static_cast<const uint8_t*>(tex) + filterOff, 1);
        std::memcpy(static_cast<uint8_t*>(tex) + filterOff, &nearest, 1);
        Fact("cp.decode.filter", "was %u, set to 0 (TF_Nearest, as importAssets does)", before);
    } else {
        Skipped("cp.decode.filter", "the decoded texture has no Filter property");
    }
    void* const texCls = R::FindClass(L"Texture");
    void* const update = texCls ? R::FindFunction(texCls, L"UpdateResource") : nullptr;
    if (!update) {
        Skipped("cp.decode.update_resource", "UTexture has no reflected UpdateResource");
    } else {
        ue_wrap::ParamFrame f(update);
        Fact("cp.decode.update_resource", "%s", f.valid() && ue_wrap::Call(tex, f) ? "ran" : "did not run");
    }
    Fact("cp.S1024.texbytes", "%lld (%dx%d x 4: BGRA8 and no mips assumed, not read; the size from %s)",
         static_cast<long long>(w) * h * 4, w, h, how.c_str());
    Said(0);
    g_ph = Ph::Spawn;
    return 0;
}

int Spawn() {
    void* cls = R::FindClass(L"poster_c_C");
    const char* how = "the class was loaded";
    if (!cls) {
        void* const loaded = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/poster_c.poster_c_C");
        if (loaded && R::IsLive(loaded)) cls = loaded;
        how = "the class was loaded by its /Game path";
    }
    if (!cls) return Abort("poster_c_C is not loaded and its /Game path did not load");
    const ue_wrap::FVector cam = E::GetCameraLocation();
    const ue_wrap::FRotator rot = E::GetCameraRotation();
    const float yaw = rot.Yaw * kDegToRad, pitch = rot.Pitch * kDegToRad;
    const ue_wrap::FVector at{cam.X + std::cos(yaw) * std::cos(pitch) * kAheadCm, cam.Y + std::sin(yaw) * std::cos(pitch) * kAheadCm,
                              cam.Z + std::sin(pitch) * kAheadCm};
    void* const poster = E::SpawnActor(cls, at);
    if (!poster) return Abort("SpawnActor of poster_c_C returned no actor");
    g_poster.Set(poster);
    g_offDynmat = R::FindPropertyOffset(R::ClassOf(poster), L"dynmat");
    g_offFilename = R::FindPropertyOffset(R::ClassOf(poster), L"filename");
    Fact("cp.apply.poster", "poster_c_C spawned %.0f uu in front of the camera (%s)", kAheadCm, how);
    if (g_offDynmat < 0 || g_offFilename < 0) return Abort("poster_C has no dynmat or filename property");
    g_since = Now();
    g_ph = Ph::WaitMat;
    return 0;
}

int WaitMat() {
    if (!g_poster.Alive()) return Abort("the spawned poster is gone");
    if (Material()) {
        g_ph = Ph::Apply;
        return 0;
    }
    if (Now() - g_since > kWaitMs) return Abort("the poster's own BeginPlay made no material within 30 s");
    return 0;
}

bool FindGamemode(void*& gm) {
    gm = g_gm.Get();
    if (gm && g_gm.Alive()) return true;
    gm = R::FindObjectByClass(L"mainGamemode_C");
    if (!gm || !R::IsLive(gm)) return false;
    g_gm.Set(gm);
    void* const cls = R::ClassOf(gm);
    g_offPosters = R::FindPropertyOffset(cls, L"posters");
    g_offNames = R::FindPropertyOffset(cls, L"filenames_posters");
    return g_offPosters >= 0 && g_offNames >= 0;
}

int Apply() {
    void* gm = nullptr;
    if (!FindGamemode(gm)) return Abort("no mainGamemode_C with `posters` and `filenames_posters`");
    if (!ue_wrap::fname_utils::Resolved()) return Abort("the string library's Conv_StringToName is not resolved");
    g_name = ue_wrap::fname_utils::StringToFName(kPosterName);
    if (g_name.ComparisonIndex == 0) return Abort("the name mv_measure0 could not be made an FName");
    int32_t np = 0, nn = 0;
    ListCounts(gm, np, nn);
    Fact("cp.apply.lists", "posters %d, filenames_posters %d before the append%s", np, nn, np == nn ? "" : " (NOT aligned)");
    void* const mat = Material();
    SayTex("cp.apply.tex_before", mat);
    if (!AppendBoth(gm)) return Abort("the append to the gamemode's lists failed");
    std::memcpy(static_cast<uint8_t*>(g_poster.Get()) + g_offFilename, &g_name, sizeof(g_name));
    const bool painted = Paint();
    Fact("cp.apply.painted", "%s", painted ? "setPoster ran" : "setPoster did not run");
    if (painted) SayTex("cp.apply.tex", mat);
    else Skipped("cp.apply.tex", "setPoster did not run");
    Said(1);
    g_ph = Ph::Refresh;
    return 0;
}

int Refresh() {
    void* gm = nullptr;
    if (!FindGamemode(gm)) return Abort("the gamemode is gone");
    void* const fn = R::FindDispatchFunction(R::ClassOf(gm), L"importAssets", nullptr);
    ue_wrap::ParamFrame f(fn);
    const bool ran = fn && f.valid() && ue_wrap::Call(gm, f);
    Fact("cp.refresh.called", "%s", ran ? "yes" : "no (not resolved, or the ProcessEvent firewall absorbed it)");
    if (!ran) return Abort("importAssets did not run");
    Note("refresh: importAssets returned; the lists are read after %d drill ticks", kSettleFrames);
    g_wait = 0;
    g_ph = Ph::Settle;
    return 0;
}

int Settle() {
    if (++g_wait <= kSettleFrames) return 0;
    void* gm = nullptr;
    if (!FindGamemode(gm)) return Abort("the gamemode is gone");
    int32_t np = 0, nn = 0;
    ListCounts(gm, np, nn);
    const int32_t at = FIO::FindInArrayField(gm, g_offNames, &g_name, static_cast<int32_t>(sizeof(g_name)));
    Fact("cp.refresh.kept", "%s", at >= 0 ? "yes" : "no");
    Said(2);
    Fact("cp.refresh.lists", "posters %d, filenames_posters %d after the refresh", np, nn);
    SayTex("cp.refresh.tex_unrepainted", Material());
    g_ph = Ph::Restore;
    return 0;
}

int Restore() {
    void* gm = nullptr;
    if (!FindGamemode(gm)) return Abort("the gamemode is gone");
    if (FIO::FindInArrayField(gm, g_offNames, &g_name, static_cast<int32_t>(sizeof(g_name))) < 0) {
        if (!AppendBoth(gm)) return Abort("the re-append to the gamemode's lists failed");
    } else {
        Note("restore: the name survived the refresh, nothing to re-append");
    }
    if (!Paint()) return Abort("setPoster did not run after the refresh");
    SayTex("cp.refresh.restored", Material());
    Said(3);
    g_ph = Ph::Gate;
    return 0;
}

// The paint gate's legs, on this poster; the poster goes when they are said.
int Gate() {
    if (!g_poster.Alive()) {
        SkipGate("the spawned poster is gone");
        g_ph = Ph::Done;
        return 1;
    }
    if (StepGate() == 0) return 0;
    if (g_poster.Alive()) E::DestroyActor(g_poster.Get());
    g_poster.Reset();
    g_ph = Ph::Done;
    return 1;
}

}  // namespace

PosterInfo ThePoster() {
    PosterInfo p;
    p.actor = g_poster.Alive() ? g_poster.Get() : nullptr;
    p.offFilename = g_offFilename;
    p.appended = g_pin.Raw();
    p.name = g_name;
    return p;
}

bool PosterPaint() { return Paint(); }

bool PosterTex(void*& tex) { return ReadTex(Material(), tex); }

bool PosterClearTex() {
    void* const mat = Material();
    void* const cls = R::FindClass(L"MaterialInstanceDynamic");
    void* const fn = cls ? R::FindFunction(cls, L"SetTextureParameterValue") : nullptr;
    if (!fn || !mat || !ue_wrap::fname_utils::Resolved()) return false;
    const std::vector<R::ParamInfo> ps = R::FunctionParams(fn);
    const R::FName tex = ue_wrap::fname_utils::StringToFName(L"tex");
    ue_wrap::ParamFrame f(fn);
    if (ps.empty() || !f.valid() || !f.data() || ps[0].offset < 0 || ps[0].offset + static_cast<int32_t>(sizeof(tex)) > f.FrameSize())
        return false;
    std::memcpy(static_cast<uint8_t*>(f.data()) + ps[0].offset, &tex, sizeof(tex));   // the value parameter stays null
    return ue_wrap::Call(mat, f);
}

const char* TexClass(void* tex) { return Classify(tex); }

int StepApply(void* world, const Capture& s1024) {
    (void)world;
    switch (g_ph) {
    case Ph::Decode: return Decode(s1024);
    case Ph::Spawn: return Spawn();
    case Ph::WaitMat: return WaitMat();
    case Ph::Apply: return Apply();
    case Ph::Refresh: return Refresh();
    case Ph::Settle: return Settle();
    case Ph::Restore: return Restore();
    case Ph::Gate: return Gate();
    case Ph::Done: return 1;
    }
    return 1;
}

}  // namespace coop::dev::custompic_measure::detail
