// harness/autotest/autotest_level_visit_dump.cpp -- TEST-ONLY: see level_visit_dump.h.

#include "level_visit_dump.h"

#include "disc_drills.h"  // co-located private header: OnGameThread

#include "coop/element/registry.h"
#include "coop/player/level_visit.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_fingerprint.h"
#include "ue_wrap/engine/engine.h"

#include <fstream>
#include <map>
#include <vector>

namespace harness::autotest {

namespace LV = coop::level_visit;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
using disc_drill::OnGameThread;

void DumpLevelClasses(const std::string& dir) {
    OnGameThread([&dir] {
        void* level = LV::CurrentLevel();
        if (!level) return;
        struct Ctx { void* level; std::map<std::wstring, void*> cls; } c{level, {}};
        OI::ForEachClass([](void* ctx, void* cls, void*) {
            OI::ForEachInstance(cls, [](void* ctx2, void* o, int32_t) {
                auto* k = static_cast<Ctx*>(ctx2);
                if (R::IsLive(o) && R::OuterOf(o) == k->level) k->cls[R::ClassNameOf(o)] = R::ClassOf(o);
            }, ctx);
        }, &c);
        std::wstring names;
        for (auto& [n, cls] : c.cls) {
            names += L" " + n;
            if (n.size() < 3 || n.substr(n.size() - 2) != L"_C") continue;
            const std::string file = dir + "/" + std::string(n.begin(), n.end()) + "_script.txt";
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            for (const R::ObjectRef& o : R::ChildObjectsOf(cls)) {
                if (o.className != L"Function") continue;
                out << "=== " << std::string(o.name.begin(), o.name.end()) << '\n'
                    << ue_wrap::script_fingerprint::Of(o.object).text << '\n';
            }
        }
        UE_LOGI("level-visit: the map's classes:%ls", names.c_str());
    });
}

void LogVisitedMapCopies() {
    OnGameThread([] {
        namespace EL = coop::element;
        struct Tally {
            std::map<std::wstring, int> byClass;
            int total = 0;
            void Count(void* actor) {
                ue_wrap::FVector at{};
                if (!ue_wrap::engine::TryGetActorLocation(actor, at) || at.Z >= LV::kVisitFloorZ) return;
                ++byClass[R::ClassNameOf(actor)];
                ++total;
            }
            std::wstring Text() const {
                std::wstring s;
                for (const auto& [cls, n] : byClass) s += L" " + cls + L"=" + std::to_wstring(n);
                return s;
            }
        } npcs, props;
        std::vector<EL::Registry::ActorIdPair> pairs;
        EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Npc, pairs);
        for (const auto& p : pairs)
            if (p.mirror && R::IsLiveByIndex(p.actor, p.internalIdx)) npcs.Count(p.actor);
        OI::ForEachClass([](void* ctx, void* cls, void*) {
            OI::ForEachInstance(cls, [](void* ctx2, void* o, int32_t) {
                if (!R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") ||
                    !ue_wrap::prop::IsDescendantOfProp(o) || ue_wrap::prop::GetInteractableKeyString(o).empty())
                    return;
                static_cast<Tally*>(ctx2)->Count(o);
            }, ctx);
        }, &props);
        UE_LOGI("level-visit: MEASURE this joiner holds %d NPC mirror(s) inside the visited map:%ls", npcs.total,
                npcs.Text().c_str());
        UE_LOGI("level-visit: MEASURE this joiner holds %d keyed prop(s) inside the visited map:%ls", props.total,
                props.Text().c_str());
    });
}

}  // namespace harness::autotest
