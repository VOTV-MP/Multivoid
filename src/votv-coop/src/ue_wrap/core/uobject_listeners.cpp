// ue_wrap/core/uobject_listeners.cpp -- one create and one delete listener on the engine's
// FUObjectArray, and the queue they feed. The list offsets, the lock and the vtable shape are the
// engine's, taken from RE-UE4SS's 4.27 member layout
// (reference/RE-UE4SS/assets/MemberVarLayoutTemplates/MemberVariableLayout_4_27_Template.ini)
// and confirmed against the shipping binary. UE4SS's own registrations on these lists are cited
// in the header.
#include "ue_wrap/core/uobject_listeners.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace ue_wrap::uobject_listeners {
namespace {

namespace O = profile::off;

// The engine's listener interfaces, laid out slot for slot: a deleting destructor the engine never
// calls, the notification, the shutdown call. `this` arrives in rcx as for any member function.
struct CreateListener {
    virtual ~CreateListener() = default;
    virtual void NotifyUObjectCreated(const void* object, int32_t index) = 0;
    virtual void OnUObjectArrayShutdown() = 0;
};
struct DeleteListener {
    virtual ~DeleteListener() = default;
    virtual void NotifyUObjectDeleted(const void* object, int32_t index) = 0;
    virtual void OnUObjectArrayShutdown() = 0;
};

std::atomic<bool>     g_armed{false};
bool                  g_installed = false;  // boot thread, before any reader
std::mutex            g_mu;
std::vector<Event>    g_queue;    // under g_mu
std::vector<Event>    g_scratch;  // the drain's side of the swap; game thread only
size_t                g_highWater = 0;  // under g_mu
std::atomic<uint64_t> g_created{0};
std::atomic<uint64_t> g_deleted{0};
// The RED calibration of the index parity drill: every n-th create notify is dropped so the drill
// can be seen to fail. Read once at Install; 0 in every ordinary run.
uint32_t              g_dropEveryNth = 0;
std::atomic<uint32_t> g_createSeq{0};
// WaitForBirthOf's state. The class being waited for is published after the event exists; the event is made once and never
// closed, so a callback still running when the wait ends signals a live handle.
std::atomic<void*>    g_waitClass{nullptr};
std::atomic<HANDLE>   g_birthEvent{nullptr};  // read by Uninstall on another thread
constexpr DWORD       kWaitHeartbeatMs = 10000;  // the wait's one diagnostic line; never a verdict
constexpr int         kWaitMaxHops = 64;  // SuperStruct hops from a born object's class
constexpr int32_t     kRfClassDefaultObject = 0x10;  // EObjectFlags::RF_ClassDefaultObject, set by the constructor

// An object that counts as the waited-for birth: its class is `want` or derived, and it is not that class's default object
// (a default object is built by PreInit's own pass, in an order that says nothing of the engine's progress).
bool IsWaitedBirth(void* obj, void* want) {
    const int32_t flags = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(obj) + O::UObject_ObjectFlags);
    if (flags & kRfClassDefaultObject) return false;
    return reflection::IsDescendantOfAny(reflection::ClassOf(obj), &want, 1, kWaitMaxHops);
}

// Wakes the waiter: a matching birth, or a shutdown that cuts the wait short (it returns ShutDown).
void WakeWaiter() {
    if (HANDLE ev = g_birthEvent.load(std::memory_order_acquire)) ::SetEvent(ev);
}

void Record(const void* object, int32_t index, bool created) {
    // A birth carries its class, set by the constructor before the slot is taken; a death names
    // only the slot, which the index already knows the class of, so nothing of the dying object is
    // read -- the shape of MTA's destructor handlers (CClientGame::GameObjectDestructHandler in
    // reference/mtasa-blue/Client/mods/deathmatch/logic/CClientGame.cpp), which treat the pointer as
    // an opaque key. MTA needs no birth notification because it spawns every entity itself; this
    // game spawns on its own, so the birth side reads the one field the seam guarantees.
    void* obj = const_cast<void*>(object);
    void* cls = created ? reflection::ClassOf(obj) : nullptr;
    std::lock_guard<std::mutex> lk(g_mu);
    g_queue.push_back(Event{obj, cls, index, created});
    if (g_queue.size() > g_highWater) g_highWater = g_queue.size();
    game_thread::NoteIndexBacklog(1);
}

// TArray<T*> = {T** Data; int32 Num; int32 Max}, addressed by the array's base.
void**&  Data(uintptr_t t) { return *reinterpret_cast<void***>(t + O::TArray_Data); }
int32_t& Num(uintptr_t t)  { return *reinterpret_cast<int32_t*>(t + O::TArray_Num); }
int32_t& Max(uintptr_t t)  { return *reinterpret_cast<int32_t*>(t + O::TArray_Max); }

// Append with the store order a lock-free reader tolerates. The engine's create loop compares Num
// before it loads Data on every iteration, so publishing Data (and Max) before Num means a reader
// that sees the new count sees the new buffer. A buffer that had to be replaced is retired, never
// freed, when no lock covers the readers: one that loaded the old pointer an instruction earlier
// is still indexing it, and nothing says when it is done. The engine frees whatever buffer the
// array holds at its own shutdown; ours comes from its heap for exactly that reason.
bool Append(uintptr_t t, void* listener, bool readersLocked) {
    void** data = Data(t);
    const int32_t num = Num(t);
    const int32_t max = Max(t);
    if (num < max) {
        data[num] = listener;
        std::atomic_thread_fence(std::memory_order_release);
        Num(t) = num + 1;
        return true;
    }
    const int32_t grown = num + 8;
    void** fresh = static_cast<void**>(reflection::EngineAlloc(sizeof(void*) * grown));
    if (!fresh) return false;
    if (num > 0) std::memcpy(fresh, data, sizeof(void*) * num);
    fresh[num] = listener;
    std::atomic_thread_fence(std::memory_order_release);
    Data(t) = fresh;
    Max(t) = grown;
    std::atomic_thread_fence(std::memory_order_release);
    Num(t) = num + 1;
    if (data && readersLocked) reflection::EngineFree(data);
    return true;
}

// The engine's own removal: the last entry into the hole, then the count down.
void RemoveAtSwap(uintptr_t t, void* listener) {
    void** data = Data(t);
    const int32_t num = Num(t);
    for (int32_t i = 0; i < num; ++i) {
        if (data[i] != listener) continue;
        data[i] = data[num - 1];
        std::atomic_thread_fence(std::memory_order_release);
        Num(t) = num - 1;
        return;
    }
}

struct OurCreateListener final : CreateListener {
    void NotifyUObjectCreated(const void* object, int32_t index) override {
        if (!g_armed.load(std::memory_order_acquire)) return;
        if (void* want = g_waitClass.load(std::memory_order_seq_cst)) {
            if (IsWaitedBirth(const_cast<void*>(object), want)) WakeWaiter();
        }
        if (g_dropEveryNth != 0 &&
            (g_createSeq.fetch_add(1, std::memory_order_relaxed) % g_dropEveryNth) == 0) return;
        g_created.fetch_add(1, std::memory_order_relaxed);
        Record(object, index, true);
    }
    void OnUObjectArrayShutdown() override {
        // The engine fatal-logs a listener still registered after this call.
        g_armed.store(false, std::memory_order_release);
        WakeWaiter();
        RemoveAtSwap(reflection::ObjectArrayAddress() + O::FUObjectArray_CreateListeners, this);
        UE_LOGI("uobject_listeners: create listener removed at the engine's shutdown");
    }
};

struct OurDeleteListener final : DeleteListener {
    void NotifyUObjectDeleted(const void* object, int32_t index) override {
        if (!g_armed.load(std::memory_order_acquire)) return;
        g_deleted.fetch_add(1, std::memory_order_relaxed);
        Record(object, index, false);
    }
    void OnUObjectArrayShutdown() override {
        // Called under the engine's lock, which is recursive, so the removal may take it again.
        g_armed.store(false, std::memory_order_release);
        WakeWaiter();
        RemoveAtSwap(reflection::ObjectArrayAddress() + O::FUObjectArray_DeleteListeners, this);
        UE_LOGI("uobject_listeners: delete listener removed at the engine's shutdown");
    }
};

OurCreateListener g_createListener;
OurDeleteListener g_deleteListener;

// The layout check before the first write: both lists must read as small, consistent TArrays and
// the lock as a critical section nobody holds. A profile that no longer matches the engine fails
// here, disarmed and logged, rather than by writing a pointer into whatever now lives there.
bool LayoutLooksRight(uintptr_t arr) {
    for (size_t list : {O::FUObjectArray_CreateListeners, O::FUObjectArray_DeleteListeners}) {
        const uintptr_t t = arr + list;
        const int32_t num = Num(t), max = Max(t);
        const bool sane = num >= 0 && max >= num && max <= 256 && ((max == 0) == (Data(t) == nullptr));
        if (!sane) {
            UE_LOGE("uobject_listeners: listener list at +0x%zX does not read as a TArray (num=%d max=%d data=%p)",
                    list, num, max, static_cast<void*>(Data(t)));
            return false;
        }
    }
    const auto* lock = reinterpret_cast<const CRITICAL_SECTION*>(arr + O::FUObjectArray_DeleteListenersCritical);
    if (lock->RecursionCount < 0 || lock->RecursionCount > 64) {
        UE_LOGE("uobject_listeners: the delete-list lock does not read as a critical section (recursion=%ld)",
                lock->RecursionCount);
        return false;
    }
    return true;
}

}  // namespace

bool Install() {
    if (g_installed) return true;
    const uintptr_t arr = reflection::ObjectArrayAddress();
    if (!arr) return false;
    if (!LayoutLooksRight(arr)) return false;
    {
        char v[16] = {};
        if (::GetEnvironmentVariableA("VOTVCOOP_LISTENER_DROP_CREATES", v, sizeof(v)) > 0)
            g_dropEveryNth = static_cast<uint32_t>(std::strtoul(v, nullptr, 10));
        if (g_dropEveryNth != 0)
            UE_LOGW("uobject_listeners: [drill] dropping every %u-th create notify (RED calibration)",
                    g_dropEveryNth);
    }
    g_queue.reserve(1 << 16);
    g_scratch.reserve(1 << 16);
    auto* lock = reinterpret_cast<CRITICAL_SECTION*>(arr + O::FUObjectArray_DeleteListenersCritical);
    ::EnterCriticalSection(lock);
    const bool deleteOk = Append(arr + O::FUObjectArray_DeleteListeners, &g_deleteListener, true);
    ::LeaveCriticalSection(lock);
    if (!deleteOk) {
        UE_LOGE("uobject_listeners: could not append the delete listener (engine heap unresolved?)");
        return false;
    }
    if (!Append(arr + O::FUObjectArray_CreateListeners, &g_createListener, false)) {
        UE_LOGE("uobject_listeners: could not append the create listener; the delete one stays "
                "registered and disarmed");
        return false;
    }
    g_armed.store(true, std::memory_order_release);
    g_installed = true;
    UE_LOGI("uobject_listeners: registered with the engine (create list %d/%d, delete list %d/%d)",
            Num(arr + O::FUObjectArray_CreateListeners), Max(arr + O::FUObjectArray_CreateListeners),
            Num(arr + O::FUObjectArray_DeleteListeners), Max(arr + O::FUObjectArray_DeleteListeners));
    return true;
}

BirthWait WaitForBirthOf(void* cls) {
    if (!cls || !g_installed) return BirthWait::NotArmed;
    if (!g_armed.load(std::memory_order_acquire)) return BirthWait::ShutDown;  // registered once, disarmed since
    HANDLE ev = g_birthEvent.load(std::memory_order_acquire);
    if (!ev) {
        ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);  // manual reset: a set event stays set
        if (!ev) return BirthWait::NotArmed;
        g_birthEvent.store(ev, std::memory_order_release);
    }
    ::ResetEvent(ev);
    // The slot first, then the scan: a birth after the slot is set signals the event, and one before it is in the array.
    // Sequentially consistent on both sides of the pairing (the callback loads the slot the same way), so the boot thread and
    // the creating thread cannot each miss the other.
    g_waitClass.store(cls, std::memory_order_seq_cst);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    bool exists = false;
    const int32_t n = reflection::NumObjects();
    for (int32_t i = 0; i < n && !exists; ++i) {
        void* obj = reflection::ObjectAt(i);
        exists = obj && IsWaitedBirth(obj, cls);
    }
    // A shutdown before the slot was set woke nobody; one after it sets the event, which the reset above precedes.
    if (!exists && g_armed.load(std::memory_order_acquire)) {
        if (::WaitForSingleObject(ev, kWaitHeartbeatMs) == WAIT_TIMEOUT) {
            UE_LOGI("boot: still waiting for the engine object after %lu s", kWaitHeartbeatMs / 1000);
            ::WaitForSingleObject(ev, INFINITE);
        }
    }
    g_waitClass.store(nullptr, std::memory_order_seq_cst);
    if (exists) return BirthWait::Born;
    return g_armed.load(std::memory_order_acquire) ? BirthWait::Born : BirthWait::ShutDown;
}

void Uninstall() {
    g_armed.store(false, std::memory_order_release);
    WakeWaiter();
    std::lock_guard<std::mutex> lk(g_mu);
    g_queue.clear();
}

size_t Drain(std::vector<Event>& out) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_queue.empty()) return 0;
        g_queue.swap(g_scratch);
    }
    const size_t n = g_scratch.size();
    out.insert(out.end(), g_scratch.begin(), g_scratch.end());
    g_scratch.clear();
    return n;
}

Stats GetStats() {
    Stats s{};
    s.created = g_created.load(std::memory_order_relaxed);
    s.deleted = g_deleted.load(std::memory_order_relaxed);
    std::lock_guard<std::mutex> lk(g_mu);
    s.highWater = g_highWater;
    return s;
}

}  // namespace ue_wrap::uobject_listeners
