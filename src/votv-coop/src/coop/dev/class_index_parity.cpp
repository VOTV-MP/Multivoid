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
constexpr int       kNamedDifferences = 10;
constexpr int       kNamedPairs = 10;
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
    Walked walked;
    int    classes = 0;
    int    differ = 0;
    int    namesake = 0;  // of `differ`, on a name two classes share
    std::unordered_set<uint64_t> pairs;  // the shared names already said
    std::wstring differences;
    std::wstring paths;
};

// `named` is every class object of `name`; more than one makes the difference a namesake's.
void Differs(Pass& pass, const wchar_t* finder, const std::wstring& name, const std::vector<void*>& named,
             size_t walk, size_t index) {
    const bool shared = named.size() >= 2;
    if (shared) ++pass.namesake;
    if (shared && static_cast<int>(pass.pairs.size()) < kNamedPairs &&
        pass.pairs.insert(NameKey(R::NameOf(named.front()))).second) {
        pass.paths += L"; " + name + L" is";
        for (void* cls : named) pass.paths += L" " + PathOf(cls);
    }
    if (pass.differ++ >= kNamedDifferences) return;
    wchar_t line[256];
    std::swprintf(line, 256, L"; %ls %ls walk=%zx index=%zx", finder, name.c_str(), walk, index);
    pass.differences += line;
}

void CompareOne(Pass& pass, const wchar_t* finder, const std::wstring& name, const std::vector<void*>& named,
                void* walk, void* index) {
    if (walk != index)
        Differs(pass, finder, name, named, reinterpret_cast<size_t>(walk), reinterpret_cast<size_t>(index));
}

// The finders for `name` against what the walk found; `named` is empty for a name no class has.
void Compare(Pass& pass, const std::wstring& name, const std::vector<void*>& named) {
    static const std::vector<void*> kNone;
    void* const readable = ReadableClass(named);
    CompareOne(pass, L"FindClass", name, named, readable, R::FindClass(name.c_str()));
    // The finders of instances take a class still loading where no loaded one of the name stands.
    void* const cls = readable || named.empty() ? readable : named.front();
    const auto found = pass.walked.instances.find(cls);
    const std::vector<void*>& walkAll = found != pass.walked.instances.end() ? found->second : kNone;
    const std::vector<void*> indexAll = R::FindObjectsByClass(name.c_str());
    if (walkAll != indexAll)
        Differs(pass, L"FindObjectsByClass(count)", name, named, walkAll.size(), indexAll.size());
    const size_t count = static_cast<size_t>(R::CountObjectsByClass(name.c_str()));
    if (count != walkAll.size()) Differs(pass, L"CountObjectsByClass", name, named, walkAll.size(), count);
    CompareOne(pass, L"FindObjectByClass", name, named, walkAll.empty() ? nullptr : walkAll.front(),
               R::FindObjectByClass(name.c_str()));
    if (!walkAll.empty()) {
        const std::wstring first = R::ToString(R::NameOf(walkAll.front()));
        CompareOne(pass, L"FindObject", name, named, walkAll.front(), R::FindObject(first.c_str(), name.c_str()));
    }
    const auto def = pass.walked.defaults.find(Lowered(name));
    CompareOne(pass, L"FindClassDefaultObject", name, named,
               def != pass.walked.defaults.end() ? def->second : nullptr, R::FindClassDefaultObject(name.c_str()));
}

bool TakeEveryClass(void*, void*) { return true; }

// One whole pass in this frame, so that nothing the game thread does comes between the walk and the answers.
// `pass_` names it in its line, and `tail` ends the line.
void RunPass(const wchar_t* pass_, const std::wstring& tail) {
    const auto t0 = std::chrono::steady_clock::now();
    Pass pass;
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
        Differs(pass, L"InstancesWhere(count)", L"of every class", kNone, pass.walked.live.size(), all.size());

    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    // A difference on a shared name is expected: the index answers with the newer class, a walk with the
    // lower slot.
    if (pass.differ == pass.namesake)
        UE_LOGI("class_index parity: classes=%d differ=%d namesake=%d ms=%.1f pass=%ls%ls%ls%ls", pass.classes,
                pass.differ, pass.namesake, ms, pass_, tail.c_str(), pass.differences.c_str(), pass.paths.c_str());
    else
        UE_LOGW("class_index parity: classes=%d differ=%d namesake=%d ms=%.1f pass=%ls%ls%ls%ls", pass.classes,
                pass.differ, pass.namesake, ms, pass_, tail.c_str(), pass.differences.c_str(), pass.paths.c_str());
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
    // A level load leaves births no drain has applied, which the finders must count as a walk does.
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
