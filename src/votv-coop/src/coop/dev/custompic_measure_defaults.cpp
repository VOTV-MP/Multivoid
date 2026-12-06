// coop/dev/custompic_measure_defaults.cpp -- the custom-picture measure drill's default-picture leg: what each picture piece
// shows when it holds no host picture, and whether writing that back hides a host picture (the content policy's hide).
//
// For each piece class a spawned instance's dynamic material ("dynmat") is asked for its PARENT, and a fresh dynamic material
// made from that parent (it carries no override of its own) is asked for the texture parameter "tex": the parent's default,
// said as `cp.default.<class> = <texture name>|null|unreadable`. The poster of M3, painted from `mv_measure0`, then has that
// default written back (`cp.default.hide = base|other|null`: what "tex" reads after) and a null written (`cp.default.null =`
// what "tex" reads after). The poster is repainted from `mv_measure0` before the leg ends, so the gate's legs find it as M3
// left it. Seams: ue_wrap/core/reflection, class_resolve, engine (spawn, texture parameter), call.

#include "custompic_measure_detail.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::custompic_measure::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace CR = ue_wrap::class_resolve;

constexpr float kDegToRad = 3.14159265358979f / 180.f;
constexpr float kAheadCm = 450.f;
constexpr float kSideCm = 90.f;

struct Item {
    const wchar_t* cls;
    const char* fact;
    ue_wrap::CachedObjRef actor;
    bool said = false;
};

Item g_items[] = {
    {L"prop_poster_C", "cp.default.prop_poster_C", {}, false},
    {L"rug_C", "cp.default.rug_C", {}, false},
    {L"prop_rug_c_C", "cp.default.prop_rug_c_C", {}, false},
    {L"prop_flag_C", "cp.default.prop_flag_C", {}, false},
    {L"prop_picture_h_C", "cp.default.prop_picture_h_C", {}, false},
};
constexpr int kItems = static_cast<int>(sizeof(g_items) / sizeof(g_items[0]));

// The facts the poster owes beyond the items, in the order they are said.
constexpr const char* kPosterFacts[] = {"cp.default.poster_C", "cp.default.hide", "cp.default.null"};
bool g_posterSaid[3] = {false, false, false};

enum class Ph : uint8_t { Spawn, Wait, Read, Done };
Ph g_ph = Ph::Spawn;
uint64_t g_since = 0;

std::string Narrow(const std::wstring& w) {
    std::string out;
    for (const wchar_t c : w) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
}

std::string NameOfObj(void* obj) { return obj ? Narrow(R::ToString(R::NameOf(obj))) : std::string("null"); }

void* Field(void* obj, const wchar_t* name) {
    if (!obj) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    void* p = nullptr;
    if (off < 0) return nullptr;
    std::memcpy(&p, static_cast<const uint8_t*>(obj) + off, sizeof(p));
    return p && R::IsLive(p) ? p : nullptr;
}

// The parent's default of "tex": a fresh dynamic material made from `mat`'s parent, read through K2_GetTextureParameterValue.
// `parent` is filled with what the parent is. False when a step did not run.
bool DefaultOf(void* world, void* mat, void*& tex, std::string& parent) {
    tex = nullptr;
    void* const par = Field(mat, L"Parent");
    if (!par) {
        parent = "no Parent";
        return false;
    }
    parent = Narrow(R::ClassNameOf(par)) + " " + NameOfObj(par);
    void* const lib = R::FindClassDefaultObject(L"KismetMaterialLibrary");
    void* const cls = R::FindClass(L"KismetMaterialLibrary");
    void* const fn = cls ? R::FindFunction(cls, L"CreateDynamicMaterialInstance") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!lib || !fn || !f.valid() || f.ParamOffset(L"Parent") < 0 || f.ParamOffset(L"ReturnValue") < 0) {
        parent += " (CreateDynamicMaterialInstance not resolved)";
        return false;
    }
    if (f.ParamOffset(L"WorldContextObject") >= 0) f.Set<void*>(L"WorldContextObject", world);
    f.Set<void*>(L"Parent", par);
    if (!ue_wrap::Call(lib, f)) {
        parent += " (CreateDynamicMaterialInstance did not run)";
        return false;
    }
    void* const fresh = f.Get<void*>(L"ReturnValue");
    return fresh && MaterialTex(fresh, tex);
}

void Say(const char* fact, const char* value) { Fact(fact, "%s", value); }

void SaidPoster(int i, const char* value) {
    Say(kPosterFacts[i], value);
    g_posterSaid[i] = true;
}

// Every fact not yet said says why.
void SkipRest(const char* why) {
    for (Item& it : g_items) {
        if (!it.said) Skipped(it.fact, why);
        it.said = true;
    }
    for (int i = 0; i < 3; ++i) {
        if (!g_posterSaid[i]) Skipped(kPosterFacts[i], why);
        g_posterSaid[i] = true;
    }
}

void DestroyAll() {
    for (Item& it : g_items) {
        if (it.actor.Alive()) E::DestroyActor(it.actor.Get());
        it.actor.Reset();
    }
}

int Finish(const char* why) {
    if (why) SkipRest(why);
    DestroyAll();
    g_ph = Ph::Done;
    return 1;
}

int SpawnAll(void* world) {
    const ue_wrap::FVector cam = E::GetCameraLocation();
    const ue_wrap::FRotator rot = E::GetCameraRotation();
    const float yaw = rot.Yaw * kDegToRad;
    int n = 0;
    for (Item& it : g_items) {
        ++n;
        void* const cls = CR::ResolveClass(it.cls, CR::AnyFamily(), CR::Load::Immediate).cls;
        const float side = kSideCm * static_cast<float>(n - 3);
        const ue_wrap::FVector at{cam.X + std::cos(yaw) * kAheadCm - std::sin(yaw) * side,
                                  cam.Y + std::sin(yaw) * kAheadCm + std::cos(yaw) * side, cam.Z};
        void* const actor = cls ? E::SpawnActor(cls, at) : nullptr;
        if (!actor) {
            Skipped(it.fact, cls ? "SpawnActor returned no actor" : "the class is not loaded and did not resolve");
            it.said = true;
            continue;
        }
        it.actor.Set(actor);
    }
    (void)world;
    g_since = ::GetTickCount64();
    g_ph = Ph::Wait;
    return 0;
}

// Every spawned piece has made its dynamic material, or the wait is over.
int WaitAll() {
    bool waiting = false;
    for (Item& it : g_items) {
        if (it.said || !it.actor.Alive()) continue;
        if (!Field(it.actor.Get(), L"dynmat")) waiting = true;
    }
    if (waiting && ::GetTickCount64() - g_since <= kWaitMs) return 0;
    g_ph = Ph::Read;
    return 0;
}

void ReadItems(void* world) {
    for (Item& it : g_items) {
        if (it.said) continue;
        it.said = true;
        void* const piece = it.actor.Alive() ? it.actor.Get() : nullptr;
        void* const mat = Field(piece, L"dynmat");
        if (!mat) {
            Skipped(it.fact, "the piece is gone or made no dynmat within 30 s");
            continue;
        }
        void* tex = nullptr;
        std::string parent;
        if (!DefaultOf(world, mat, tex, parent)) {
            Fact(it.fact, "unreadable (%s)", parent.c_str());
            continue;
        }
        Fact(it.fact, "%s", tex ? NameOfObj(tex).c_str() : "null");
        char key[96];
        std::snprintf(key, sizeof(key), "%s.parent", it.fact);
        Fact(key, "%s", parent.c_str());
    }
}

// The poster of M3: its own default, then the default written back over its host picture, then a null.
void ReadPoster(void* world, const PosterInfo& p) {
    void* const mat = PosterMaterial();
    if (!p.actor || !mat) {
        SkipRest("M3 left no poster with a material");
        return;
    }
    void* def = nullptr;
    std::string parent;
    const bool readable = DefaultOf(world, mat, def, parent);
    if (readable) SaidPoster(0, def ? NameOfObj(def).c_str() : "null");
    else {
        char buf[200];
        std::snprintf(buf, sizeof(buf), "unreadable (%s)", parent.c_str());
        SaidPoster(0, buf);
    }
    Fact("cp.default.poster_C.parent", "%s", parent.c_str());

    void* before = nullptr;
    if (!PosterTex(before) || before != p.appended) {
        Skipped("cp.default.hide", "the poster does not hold the host picture (M3's paint did not stand)");
        g_posterSaid[1] = true;
    } else if (!readable) {
        Skipped("cp.default.hide", "the default is unreadable");
        g_posterSaid[1] = true;
    } else {
        // A null default is written as a null: the engine wrapper refuses a null value.
        const bool wrote = def ? E::SetTextureParameterValue(mat, L"tex", def) : PosterClearTex();
        void* after = nullptr;
        if (!wrote || !PosterTex(after)) SaidPoster(1, "UNMEASURABLE (the write or the read did not run)");
        else SaidPoster(1, !after ? "null" : after == def ? "base" : "other");
    }

    if (!PosterClearTex()) {
        Skipped("cp.default.null", "SetTextureParameterValue did not run");
        g_posterSaid[2] = true;
    } else {
        void* after = nullptr;
        if (!PosterTex(after)) {
            SaidPoster(2, "unreadable (K2_GetTextureParameterValue did not run)");
        } else {
            char buf[200];
            std::snprintf(buf, sizeof(buf), "%s (%s the default)", after ? NameOfObj(after).c_str() : "null",
                          readable && after == def ? "is" : "is not");
            SaidPoster(2, buf);
        }
    }
    PosterPaint();   // the host picture back for the gate's legs
}

}  // namespace

int StepDefaults(void* world) {
    const PosterInfo p = ThePoster();
    switch (g_ph) {
    case Ph::Spawn:
        if (!p.actor) return Finish("the spawned poster is gone");
        return SpawnAll(world);
    case Ph::Wait: return WaitAll();
    case Ph::Read:
        ReadItems(world);
        ReadPoster(world, p);
        return Finish(nullptr);
    case Ph::Done: return 1;
    }
    return 1;
}

void SkipDefaults(const char* why) {
    if (g_ph == Ph::Done) return;
    SkipRest(why);
    DestroyAll();
    g_ph = Ph::Done;
}

}  // namespace coop::dev::custompic_measure::detail
