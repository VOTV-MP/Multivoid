// ue_wrap/core/object_index_selftest.cpp -- the boot check of the class listing, the listener list and the dead-tenant
// rules, on fake class objects and fake listeners (no engine). See object_index.h RunSelftest.
#include "ue_wrap/core/object_index.h"

#include "object_index_detail.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace ue_wrap::object_index {

using namespace detail;

bool RunSelftest() {
    int checks = 0, failed = 0;
    auto ok = [&](bool cond, const char* what) {
        ++checks;
        if (!cond) {
            ++failed;
            UE_LOGE("object_index selftest FAIL: %s", what);
        }
    };

    // Two fake class objects, never read through, in slots far past the object array and under one fake name.
    static char fakeA, fakeB;
    void* const a = &fakeA;
    void* const b = &fakeB;
    constexpr int32_t kSlotA = 0x7FFF0001, kSlotA2 = 0x7FFF0002, kSlotB = 0x7FFF0003;
    const std::wstring name = L"__object_index_selftest_class";
    const size_t logBefore = g_classLog.size();
    const size_t waitingBefore = g_loadWaiting.size();

    ok(ClassListingId(a) == 0 && ClassListingId(b) == 0 && ClassListingId(nullptr) == 0, "unlisted answers 0");
    ok(!ClassHasName(a, name.c_str()), "an unlisted class has no name");
    ListClassNamed(kSlotA, a, name);
    const uint64_t first = ClassListingId(a);
    ok(first != 0, "a listed class answers a non-zero id");
    ok(ClassHasName(a, L"__OBJECT_index_selftest_CLASS") && !ClassHasName(a, L"__other") && !ClassHasName(b, name.c_str()),
       "a listed class has its own name, compared without case, and another address has none");
    ok(g_loadWaiting.size() == waitingBefore + 1 && g_loadWaiting.back() == logBefore, "a listing waits to be announced loaded");
    ok(ClassListingId(b) == 0, "another address still answers 0");

    const uint64_t unlistedAt = ClassUnlistVersion();
    UnlistClassName(kSlotA);
    ok(ClassListingId(a) == 0, "an unlisted class answers 0");
    ok(ClassUnlistVersion() == unlistedAt + 1, "an unlisting moves the unlist number once");

    ListClassNamed(kSlotA, a, name);
    const uint64_t second = ClassListingId(a);
    ok(second != 0 && second != first, "listed again at the same address answers a new non-zero id");

    ListClassNamed(kSlotB, b, name);
    const uint64_t other = ClassListingId(b);
    ok(other != 0 && other != second, "a second class answers an id of its own");
    UnlistClassName(kSlotB);
    ok(ClassListingId(b) == 0 && ClassListingId(a) == second, "another class unlisting leaves the first's id");

    // An address listed under a second slot before the first slot's unlisting (a lost death event): the first
    // slot's unlisting leaves the newer listing's by-address entry alone.
    ListClassNamed(kSlotA2, a, name);
    const uint64_t newer = ClassListingId(a);
    ok(newer != 0 && newer != second, "the same address listed under a second slot answers its newer id");
    UnlistClassName(kSlotA);
    ok(ClassListingId(a) == newer, "unlisting the older slot leaves the newer listing's id");
    UnlistClassName(kSlotA2);
    ok(ClassListingId(a) == 0, "unlisting the newer slot leaves the address unlisted");

    // A delete event's object is the dead tenant unless the slot still holds it, reachable, and it is of the named class.
    static char fakeOther;
    ok(!GoneFromSlot(a, false, a), "a slot that still holds the object, reachable, is a successor's: not dead");
    ok(GoneFromSlot(a, true, a), "a slot that holds the object unreachable is dying: dead");
    ok(GoneFromSlot(&fakeOther, false, a) && GoneFromSlot(nullptr, false, a), "a slot another object or none holds: dead");
    ok(LiveTenant(a, a) == Tenant::Named, "a live tenant of the named class is the named one: a successor of the same class is alive");
    ok(LiveTenant(b, a) == Tenant::Recycled, "another class in the same slot at the same address is not the named tenant: dead");
    ok(IsDeadTenant(&fakeOther, kSlotA, a), "a slot the array does not hold is dead, through the real read");

    // The listener list, with fake listeners and no engine: class callbacks reach every listener in registration order,
    // a duplicate add is a no-op, a remove takes its own listener alone, and a drain refuses a change. A birth and the
    // add-time replay need the object array, so the fan-out is driven through the two notify functions every path calls,
    // and the replay is left to the rig (a listener added before the seed hears nothing at its add).
    {
        static int appearedA = 0, appearedB = 0, goneA = 0, goneB = 0, orderN = 0;
        static char order[8] = {};
        struct Fake {
            static void AppearedA(void*, void*, void*) { ++appearedA; if (orderN < 8) order[orderN++] = 'A'; }
            static void AppearedB(void*, void*, void*) { ++appearedB; if (orderN < 8) order[orderN++] = 'B'; }
            static void GoneA(void*, void*) { ++goneA; }
            static void GoneB(void*, void*) { ++goneB; }
            static void Created(void*, void*, void*, int32_t) {}
        };
        static char ctxA, ctxB;
        const Listener la{&ctxA, nullptr, nullptr, &Fake::AppearedA, &Fake::GoneA};
        const Listener lb{&ctxB, nullptr, nullptr, &Fake::AppearedB, &Fake::GoneB};
        const Listener la2{&ctxA, nullptr, nullptr, &Fake::AppearedB, &Fake::GoneA};  // la's ctx and old three, other class callback
        const Listener plain{&ctxA, &Fake::Created, nullptr};
        const size_t listenersBefore = g_listeners.size();

        ok(!AddListener(Listener{&ctxA, nullptr, nullptr}), "a listener with no callback is refused");
        ok(AddListener(la) && AddListener(la), "a listener with class callbacks is added, and a repeat add answers true");
        ok(g_listeners.size() == listenersBefore + 1, "a repeat add of the same fields adds no entry");
        ok(AddListener(lb) && AddListener(plain) && AddListener(la2), "a second listener, a birth-only listener and a differing one are added");
        ok(g_listeners.size() == listenersBefore + 4, "a listener differing in a class callback only is its own entry");
        ok(RemoveListener(la2) && !RemoveListener(la2), "a listener is removed once, by all its fields");
        ok(g_seeded || (appearedA == 0 && appearedB == 0), "an add with no seed behind it replays nothing");

        NotifyClassAppeared(a, b);
        ok(appearedA == 1 && appearedB == 1, "both listeners hear a class appearance");
        ok(orderN == 2 && order[0] == 'A' && order[1] == 'B', "they hear it in registration order");
        NotifyClassGone(a);
        ok(goneA == 1 && goneB == 1, "both listeners hear a class's departure");

        g_draining = true;
        ok(!AddListener(la2) && !RemoveListener(lb), "inside a drain an add and a remove are refused");
        g_draining = false;

        ok(RemoveListener(la), "the first listener is removed");
        NotifyClassAppeared(a, b);
        NotifyClassGone(a);
        ok(appearedA == 1 && goneA == 1 && appearedB == 2 && goneB == 2,
           "after one is removed the other still hears both calls");
        ok(RemoveListener(lb) && RemoveListener(plain) && g_listeners.size() == listenersBefore,
           "the test leaves no listener behind");
    }

    // Nothing of the fakes stays: the log is append-only for every other reader, and nothing has read the
    // entries added here, so they are cut off again. The unlist number stays moved, as after any unlisting.
    g_classLog.resize(logBefore);
    g_loadWaiting.resize(waitingBefore);
    ok(g_classSlotsByName.find(std::wstring_view(name)) == g_classSlotsByName.end() &&
           g_classNameBySlot.count(kSlotA) == 0 && g_classNameBySlot.count(kSlotA2) == 0 &&
           g_classNameBySlot.count(kSlotB) == 0 && g_classLogPosBySlot.count(kSlotA) == 0 &&
           g_classLogPosBySlot.count(kSlotA2) == 0 && g_classLogPosBySlot.count(kSlotB) == 0 &&
           g_classLogPosByObj.count(a) == 0 && g_classLogPosByObj.count(b) == 0 &&
           g_classLog.size() == logBefore,
       "the test leaves no fake entry behind");

    if (failed == 0) UE_LOGI("object_index selftest ALL PASS (%d checks)", checks);
    else             UE_LOGE("object_index selftest: %d/%d FAILED", failed, checks);
    return failed == 0;
}

}  // namespace ue_wrap::object_index
