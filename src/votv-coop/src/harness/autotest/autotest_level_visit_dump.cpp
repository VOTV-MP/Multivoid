// harness/autotest/autotest_level_visit_dump.cpp -- TEST-ONLY: see level_visit_dump.h.

#include "level_visit_dump.h"

#include "disc_drills.h"  // co-located private header: OnGameThread

#include "coop/player/level_visit.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_fingerprint.h"

#include <fstream>
#include <map>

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

}  // namespace harness::autotest
