// coop/dev/build_state_probe_log.cpp -- the building-state probe's lines, labels and reads: the ordered event line, the
// field readers, and the strings that say a nail, an actor's transform, a wall's crack and a record; see
// coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "ue_wrap/actors/nail.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SR = ue_wrap::save_record;

uint32_t g_seq = 0;
uint32_t g_tick = 0;
uint32_t g_unmeasured = 0;
std::vector<std::pair<void*, std::string>> g_labels;

void Say(bool warn, const char* prefix, const char* fmt, va_list ap) {
    char body[1024];
    std::vsnprintf(body, sizeof(body), fmt, ap);
    if (warn) UE_LOGW("%s: %s%s", kTag, prefix, body);
    else UE_LOGI("%s: %s%s", kTag, prefix, body);
}

bool Plausible(void* p) { return p && SR::PlausibleObjPtr(p) && R::IsLive(p); }

std::string Key(void* obj, const wchar_t* field) {
    const std::wstring k = ReadNameField(obj, field);
    return k.empty() ? std::string("None") : Narrow(k);
}

}  // namespace

void Info(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(false, "", fmt, ap);
    va_end(ap);
}

void Warn(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(true, "", fmt, ap);
    va_end(ap);
}

void Event(const char* fmt, ...) {
    float wt = -1.f;
    E::TryGetWorldTimeSeconds(wt);
    char head[96];
    std::snprintf(head, sizeof(head), "seq=%u tick=%u wt=%.4f ", ++g_seq, g_tick, static_cast<double>(wt));
    va_list ap;
    va_start(ap, fmt);
    Say(false, head, fmt, ap);
    va_end(ap);
}

void Unmeasured(const char* act, const char* fmt, ...) {
    ++g_unmeasured;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    Warn("act %s UNMEASURED: %s", act, buf);
}

uint32_t UnmeasuredCount() { return g_unmeasured; }

void NextTick() { ++g_tick; }
uint32_t PumpTick() { return g_tick; }

void ResetLog() {
    g_seq = g_tick = g_unmeasured = 0;
    g_labels.clear();
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

bool WireableKey(const std::wstring& k) {
    return !k.empty() && k != L"None" && k.find(L' ') == std::wstring::npos;
}

std::string ClassOrNull(void* obj) {
    return Plausible(obj) ? Narrow(R::ClassNameOf(obj)) : std::string("null");
}

void Label(void* actor, const char* name) {
    for (auto& l : g_labels)
        if (l.first == actor) {
            l.second = name;
            return;
        }
    g_labels.emplace_back(actor, name);
}

std::string LabelOf(void* actor) {
    for (const auto& l : g_labels)
        if (l.first == actor) return l.second;
    return "other";
}

namespace {
int32_t OffsetOf(void* obj, const wchar_t* name) {
    return Plausible(obj) ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
}
}  // namespace

bool ReadFloatField(void* obj, const wchar_t* name, float& out) {
    const int32_t off = OffsetOf(obj, name);
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

bool WriteFloatField(void* obj, const wchar_t* name, float value) {
    const int32_t off = OffsetOf(obj, name);
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &value, sizeof(value));
    return true;
}

bool ReadIntField(void* obj, const wchar_t* name, int32_t& out) {
    const int32_t off = OffsetOf(obj, name);
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

bool WriteIntField(void* obj, const wchar_t* name, int32_t value) {
    const int32_t off = OffsetOf(obj, name);
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &value, sizeof(value));
    return true;
}

int ReadBoolField(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!Plausible(obj) || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return -1;
    return (static_cast<const uint8_t*>(obj)[off] & mask) != 0 ? 1 : 0;
}

std::wstring ReadNameField(void* obj, const wchar_t* name) {
    const int32_t off = OffsetOf(obj, name);
    return off < 0 ? std::wstring() : SR::ReadFNameAt(obj, off);
}

void* ReadObjectField(void* obj, const wchar_t* name) {
    const int32_t off = OffsetOf(obj, name);
    if (off < 0) return nullptr;
    void* p = nullptr;
    std::memcpy(&p, static_cast<const uint8_t*>(obj) + off, sizeof(p));
    return Plausible(p) ? p : nullptr;
}

void* FnOf(void* obj, const wchar_t* name) {
    return Plausible(obj) ? R::FindDispatchFunctionCached(R::ClassOf(obj), name) : nullptr;
}

int ConstraintBroken(void* nail) {
    void* c = ReadObjectField(nail, L"PhysicsConstraint");
    void* fn = FnOf(c, L"IsBroken");
    if (!fn) return -1;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(c, f)) return -1;
    return f.Get<bool>(L"ReturnValue") ? 1 : 0;
}

std::string NailState(void* nail) {
    if (!Plausible(nail)) return "gone";
    void* a = nullptr;
    void* b = nullptr;
    ue_wrap::nail::EndActors(nail, a, b);
    const int cb = ConstraintBroken(nail);
    char buf[420];
    std::snprintf(buf, sizeof(buf),
                  "A=%s(%s,%s) B=%s(%s,%s) static=%d nailed=%d broken=%d compA=%d compB=%d constraintBroken=%d",
                  Key(nail, L"actor_A_key").c_str(), ClassOrNull(a).c_str(), LabelOf(a).c_str(),
                  Key(nail, L"actor_B_key").c_str(), ClassOrNull(b).c_str(), LabelOf(b).c_str(),
                  ReadBoolField(nail, L"static"), ReadBoolField(nail, L"nailed"), ReadBoolField(nail, L"broken"),
                  ReadObjectField(nail, L"comp_A") ? 1 : 0, ReadObjectField(nail, L"comb_B") ? 1 : 0, cb);
    return buf;
}

std::string TransformOf(void* actor) {
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    const bool okL = E::TryGetActorLocation(actor, loc);
    const bool okR = E::TryGetActorRotation(actor, rot);
    const ue_wrap::FVector s = E::GetActorScale3D(actor);
    char buf[240];
    std::snprintf(buf, sizeof(buf), "loc=(%.1f,%.1f,%.1f)%s rot=(%.2f,%.2f,%.2f)%s scale=(%.3f,%.3f,%.3f)",
                  static_cast<double>(loc.X), static_cast<double>(loc.Y), static_cast<double>(loc.Z), okL ? "" : "?",
                  static_cast<double>(rot.Pitch), static_cast<double>(rot.Yaw), static_cast<double>(rot.Roll),
                  okR ? "" : "?", static_cast<double>(s.X), static_cast<double>(s.Y), static_cast<double>(s.Z));
    return buf;
}

std::string CrackOf(void* wall) {
    void* mesh = ReadObjectField(wall, L"mesh");
    void* getMat = FnOf(mesh, L"GetMaterial");
    if (!getMat) return "crack=unread(no mesh or GetMaterial)";
    ue_wrap::ParamFrame g(getMat);
    if (!g.valid()) return "crack=unread(GetMaterial frame)";
    g.Set<int32_t>(L"ElementIndex", 0);
    if (!ue_wrap::Call(mesh, g)) return "crack=unread(GetMaterial failed)";
    void* mat = g.Get<void*>(L"ReturnValue");
    if (!Plausible(mat)) return "crack=unread(no material 0)";
    void* getScalar = FnOf(mat, L"K2_GetScalarParameterValue");
    if (!getScalar) return "crack=unread(material " + ClassOrNull(mat) + " has no K2_GetScalarParameterValue)";
    ue_wrap::ParamFrame f(getScalar);
    const R::FName name = ue_wrap::fname_utils::StringToFName(L"crack");
    if (!f.valid() || !f.SetRaw(L"ParameterName", &name, sizeof(name)) || !ue_wrap::Call(mat, f))
        return "crack=unread(K2_GetScalarParameterValue failed on " + ClassOrNull(mat) + ")";
    char buf[120];
    std::snprintf(buf, sizeof(buf), "crack=%.4f material=", static_cast<double>(f.Get<float>(L"ReturnValue")));
    return buf + ClassOrNull(mat);
}

namespace {

template <class T, class Fmt>
std::string Rows(const std::vector<std::vector<T>>& g, Fmt fmt) {
    std::string out;
    for (size_t i = 0; i < g.size(); ++i) {
        out += i ? " | [" : "[";
        for (size_t j = 0; j < g[i].size(); ++j) out += (j ? ", " : "") + fmt(g[i][j]);
        out += "]";
    }
    return out;
}

std::string Num(double v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.4g", v);
    return b;
}

std::string Triple(const std::array<float, 3>& v) {
    return "(" + Num(static_cast<double>(v[0])) + "," + Num(static_cast<double>(v[1])) + "," +
           Num(static_cast<double>(v[2])) + ")";
}

}  // namespace

void SayRecord(const char* label, const SR::SaveRecord& r) {
    const auto& x = r.xform;
    Info("record %s: class=%s key=%s xform quat=(%.4f,%.4f,%.4f,%.4f) loc=(%.1f,%.1f,%.1f) scale=(%.3f,%.3f,%.3f)", label,
         Narrow(r.className).c_str(), Narrow(r.key).c_str(), static_cast<double>(x[0]), static_cast<double>(x[1]),
         static_cast<double>(x[2]), static_cast<double>(x[3]), static_cast<double>(x[4]), static_cast<double>(x[5]),
         static_cast<double>(x[6]), static_cast<double>(x[7]), static_cast<double>(x[8]), static_cast<double>(x[9]));
    auto say = [&](const char* group, const std::string& text) {
        if (!text.empty()) Info("record %s: %s = %s", label, group, text.c_str());
    };
    say("bools", Rows(r.bools, [](uint8_t v) { return std::string(v ? "1" : "0"); }));
    say("floats", Rows(r.floats, [](float v) { return Num(static_cast<double>(v)); }));
    say("ints", Rows(r.ints, [](int32_t v) { return std::to_string(v); }));
    say("strings", Rows(r.strings, [](const std::wstring& v) { return "\"" + Narrow(v) + "\""; }));
    say("names", Rows(r.names, [](const std::wstring& v) { return Narrow(v); }));
    say("classes", Rows(r.classes, [](const std::wstring& v) { return Narrow(v); }));
    say("vectors", Rows(r.vectors, [](const std::array<float, 3>& v) { return Triple(v); }));
    say("rotators", Rows(r.rotators, [](const std::array<float, 3>& v) { return Triple(v); }));
    if (!r.transforms.empty() || !r.bytes.empty() || !r.signals.empty())
        Info("record %s: transforms=%zu bytes=%zu signals=%zu", label, r.transforms.size(), r.bytes.size(),
             r.signals.size());
}

}  // namespace coop::dev::build_state_probe::detail
