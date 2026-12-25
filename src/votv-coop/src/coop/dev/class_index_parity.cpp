// coop/dev/class_index_parity.cpp -- [dev] the object index's answers to the finders against one walk of
// the object array. See the header.
#include "coop/dev/class_index_parity.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/rig_ready.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::dev::class_index_parity {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

constexpr int       kAbsentNames = 20;
constexpr int       kPasses = 2;           // the timed ones
constexpr size_t    kLoadBirths = 500;     // unapplied births that mark a level load
constexpr ULONGLONG kFirstAfterReadyMs = 20000;
constexpr ULONGLONG kSecondAfterFirstMs = 60000;

std::atomic<bool>      g_armed{false};
std::atomic<ULONGLONG> g_readyAtMs{0};  // the first world-ready milestone, said on any thread

// Game thread only.
int       g_passesDone = 0;
ULONGLONG g_dueMs = 0;  // when the pass after the first may start
bool      g_loadPassDone = false;
std::unordered_set<uint64_t> g_sharedSaid;  // the shared names a summary line has listed

void OnMilestone(const char* milestone) {
    if (!milestone || (std::strcmp(milestone, "hosting") != 0 && std::strcmp(milestone, "world-ready") != 0 &&
                       std::strcmp(milestone, "solo-world") != 0))
        return;
    ULONGLONG none = 0;
    g_readyAtMs.compare_exchange_strong(none, ::GetTickCount64(), std::memory_order_acq_rel);
}

uint64_t NameKey(const R::FName& name) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(name.ComparisonIndex)) << 32) |
           static_cast<uint32_t>(name.Number);
}

std::wstring Lowered(std::wstring text) {
    for (wchar_t& c : text) c = static_cast<wchar_t>(std::towlower(c));
    return text;
}

// What one walk in slot order finds, unreachable objects left out.
struct Walked {
    std::unordered_map<void*, std::vector<void*>>    instances;  // by class object, default objects apart
    std::unordered_map<uint64_t, std::vector<void*>> classes;    // class objects by their own name
    std::unordered_map<std::wstring, void*>          defaults;   // the first Default__<name>, by <name> lowered
    std::vector<void*>                               live;       // all InstancesWhere may hand out
};

Walked WalkOnce() {
    static constexpr wchar_t kDefault[] = L"Default__";
    Walked out;
    std::unordered_map<void*, bool> isMeta;  // whether objects of this class are classes themselves
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* const obj = R::ObjectAt(i);
        if (!obj || (R::SlotFlags(i) & R::slot_flags::Unreachable)) continue;
        void* const cls = R::ClassOf(obj);
        if (!cls) continue;
        const R::FName name = R::NameOf(obj);
        // The default objects are found by name here, which checks the pointer a finder reads from the class.
        if (R::NameStartsWith(name, kDefault))
            out.defaults.try_emplace(Lowered(R::ToString(name).substr(std::wcslen(kDefault))), obj);
        if (!R::IsDefaultObject(obj)) {
            out.instances[cls].push_back(obj);
            if (!(R::SlotFlags(i) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable))) out.live.push_back(obj);
        }
        if (R::IsDefaultObject(obj)) continue;  // a meta-class's own default object is no class
        const auto [meta, fresh] = isMeta.try_emplace(cls, false);
        if (fresh) meta->second = R::IsClassObject(obj);
        if (meta->second) out.classes[NameKey(name)].push_back(obj);
    }
    return out;
}

// The class a finder by name means: the first of the name, in slot order, that has finished loading.
void* ReadableClass(const std::vector<void*>& named) {
    for (void* cls : named)
        if (!(R::SlotFlags(R::InternalIndexOf(cls)) & R::slot_flags::NotYetReadable)) return cls;
    return nullptr;
}

std::wstring PathOf(void* obj) {
    std::wstring path;
    for (int hops = 0; obj && hops < 16; ++hops, obj = R::OuterOf(obj)) {
        const std::wstring name = R::ToString(R::NameOf(obj));
        path = path.empty() ? name : name + L"." + path;
    }
    return path;
}

struct Pass {
    Walked         walked;
    const wchar_t* which = L"";  // the pass's name in its lines
    int            classes = 0;
    int            differ = 0;
    int            namesake = 0;  // of `differ`, those a shared name explains
};

const std::vector<void*>& InstancesOf(const Pass& pass, void* cls) {
    static const std::vector<void*> kNone;
    const auto found = pass.walked.instances.find(cls);
    return found != pass.walked.instances.end() ? found->second : kNone;
}

// Whether `cls`, the class the index answered with or from, is another than `walked`, the walk's, and one of the loaded
// classes of a name two or more share: there the index takes the newest and a walk the lowest slot.
bool OfNamesake(const std::vector<void*>& named, void* cls, void* walked) {
    return named.size() >= 2 && cls && cls != walked && std::find(named.begin(), named.end(), cls) != named.end() &&
           !(R::SlotFlags(R::InternalIndexOf(cls)) & R::slot_flags::NotYetReadable);
}

void Differs(Pass& pass, const wchar_t* finder, const std::wstring& name, size_t walk, size_t index, bool namesake) {
    ++pass.differ;
    if (namesake) {
        ++pass.namesake;
        return;
    }
    UE_LOGW("class_index parity FAIL: %ls %ls walk=%zx index=%zx pass=%ls", finder, name.c_str(), walk, index,
            pass.which);
}

// One object or class from each side. `from` is the class the index's answer is or belongs to, `walked` the walk's;
// `noneThere` excuses an empty answer.
void CompareOne(Pass& pass, const wchar_t* finder, const std::wstring& name, const std::vector<void*>& named,
                void* walk, void* index, void* from, void* walked, bool noneThere) {
    if (walk != index)
        Differs(pass, finder, name, reinterpret_cast<size_t>(walk), reinterpret_cast<size_t>(index),
                index ? OfNamesake(named, from, walked) : noneThere);
}

// The finders for `name` against what the walk found; `named` is empty for a name no class has.
void Compare(Pass& pass, const std::wstring& name, const std::vector<void*>& named) {
    void* const readable = ReadableClass(named);
    void* const answered = R::FindClass(name.c_str());
    CompareOne(pass, L"FindClass", name, named, readable, answered, answered, readable, false);
    // The finders of instances take a class still loading where no loaded one of the name stands.
    void* const cls = readable || named.empty() ? readable : named.front();
    const std::vector<void*>& walkAll = InstancesOf(pass, cls);
    // The index's class of a shared name has no instance: its finders of instances answer nothing.
    const bool noneThere = OfNamesake(named, answered, cls) && InstancesOf(pass, answered).empty();
    const std::vector<void*> indexAll = R::FindObjectsByClass(name.c_str());
    if (walkAll != indexAll) {
        // A shared name explains a whole other list only: every instance of one loaded class of the name.
        void* const from = indexAll.empty() ? nullptr : R::ClassOf(indexAll.front());
        Differs(pass, L"FindObjectsByClass(count)", name, walkAll.size(), indexAll.size(),
                indexAll.empty() ? noneThere : OfNamesake(named, from, cls) && indexAll == InstancesOf(pass, from));
    }
    const size_t count = static_cast<size_t>(R::CountObjectsByClass(name.c_str()));
    if (count != walkAll.size()) {
        bool other = count == 0 && noneThere;  // else: the count is that of another loaded class of the name
        for (void* c : named)
            other = other || (count != 0 && OfNamesake(named, c, cls) && InstancesOf(pass, c).size() == count);
        Differs(pass, L"CountObjectsByClass", name, walkAll.size(), count, other);
    }
    void* const one = R::FindObjectByClass(name.c_str());
    CompareOne(pass, L"FindObjectByClass", name, named, walkAll.empty() ? nullptr : walkAll.front(), one,
               one ? R::ClassOf(one) : nullptr, cls, noneThere);
    if (!walkAll.empty()) {
        const std::wstring first = R::ToString(R::NameOf(walkAll.front()));
        void* const byName = R::FindObject(first.c_str(), name.c_str());
        CompareOne(pass, L"FindObject", name, named, walkAll.front(), byName, byName ? R::ClassOf(byName) : nullptr, cls,
                   noneThere);
    }
    const auto def = pass.walked.defaults.find(Lowered(name));
    void* const indexDef = R::FindClassDefaultObject(name.c_str());
    void* const walkDef = def != pass.walked.defaults.end() ? def->second : nullptr;
    CompareOne(pass, L"FindClassDefaultObject", name, named, walkDef, indexDef,
               indexDef ? R::ClassOf(indexDef) : nullptr, walkDef ? R::ClassOf(walkDef) : nullptr, false);
}

bool TakeEveryClass(void*, void*) { return true; }

// Every name two or more classes share that no earlier line has listed, each with its classes' paths.
std::wstring NewSharedNames(const Walked& walked) {
    std::wstring out;
    for (const auto& [key, named] : walked.classes) {
        if (named.size() < 2 || !g_sharedSaid.insert(key).second) continue;
        out += L"; " + R::ToString(R::NameOf(named.front())) + L" is";
        for (void* cls : named) out += L" " + PathOf(cls);
    }
    return out;
}

// One whole pass in this frame, so that nothing the game thread does comes between the walk and the answers.
// `pass_` names it in its line, and `tail` ends the line.
void RunPass(const wchar_t* pass_, const std::wstring& tail) {
    const auto t0 = std::chrono::steady_clock::now();
    Pass pass;
    pass.which = pass_;
    pass.walked = WalkOnce();
    static const std::vector<void*> kNone;
    for (const auto& [key, named] : pass.walked.classes) {
        Compare(pass, R::ToString(R::NameOf(named.front())), named);
        ++pass.classes;
    }
    for (int i = 0; i < kAbsentNames; ++i)
        Compare(pass, L"ClassIndexParityAbsent" + std::to_wstring(i) + L"_C", kNone);
    const std::vector<void*> all = OI::InstancesWhere(&TakeEveryClass);
    if (all != pass.walked.live)
        Differs(pass, L"InstancesWhere(count)", L"of every class", pass.walked.live.size(), all.size(), false);

    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const std::wstring shared = NewSharedNames(pass.walked);
    if (pass.differ == pass.namesake)
        UE_LOGI("class_index parity: classes=%d differ=%d namesake=%d ms=%.1f pass=%ls%ls%ls", pass.classes,
                pass.differ, pass.namesake, ms, pass_, tail.c_str(), shared.c_str());
    else
        UE_LOGW("class_index parity: classes=%d differ=%d namesake=%d ms=%.1f pass=%ls%ls%ls", pass.classes,
                pass.differ, pass.namesake, ms, pass_, tail.c_str(), shared.c_str());
}

}  // namespace

void OnBoot() {
    if (!coop::config::ResolveFlag(::coop::config_registry::rows::class_index_parity)) return;
    coop::rig_ready::milestones.Add(&OnMilestone);
    g_armed.store(true, std::memory_order_release);
}

void Tick() {
    if (!g_armed.load(std::memory_order_acquire) || g_passesDone >= kPasses) return;
    UE_ASSERT_GAME_THREAD("class_index_parity::Tick");
    // Before the seed the finders walk, and the check would compare a walk with a walk.
    if (!OI::IsSeeded()) return;
    // A level load leaves births no drain has applied, which the finders must count as a walk does. The pass
    // over them is dear: up to four instance finders each pass over every unapplied birth for each class name, in one frame
    // of the load or join it watches. Estimated, not measured: under a second at 16000 births, seconds at 200000.
    if (!g_loadPassDone) {
        const size_t births = OI::UnappliedBirths();
        if (births >= kLoadBirths) {
            g_loadPassDone = true;
            RunPass(L"load", L" births=" + std::to_wstring(births));
            return;
        }
    }
    const ULONGLONG ready = g_readyAtMs.load(std::memory_order_acquire);
    if (ready == 0) return;
    if (::GetTickCount64() < (g_passesDone == 0 ? ready + kFirstAfterReadyMs : g_dueMs)) return;
    ++g_passesDone;
    g_dueMs = ::GetTickCount64() + kSecondAfterFirstMs;
    std::wstring tail;
    // The last line says whether the load pass ran, so that its absence is not read as a pass.
    if (g_passesDone == kPasses)
        tail = g_loadPassDone ? L" load-pass=ran" : L" load-pass=not-run (no frame held 500 unapplied births)";
    RunPass(g_passesDone == 1 ? L"1/2" : L"2/2", tail);
}

}  // namespace coop::dev::class_index_parity
