// ue_wrap/actors/prop_keys.cpp -- the keys of the keyed interactables: a prop's is a direct field, a trash
// pile's is the actor_save key field, and a chip pile's or clump's comes from the GetKey blueprint function
// through ProcessEvent, cached per class; a building piece's is the actor_save key as well. See
// ue_wrap/actors/prop.h.

#include "ue_wrap/actors/prop.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"   // IsDefinitelyOffGameThread: where a root may resolve
#include "ue_wrap/core/object_index.h"  // ClassByName, the trash base in one lookup
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace ue_wrap::prop {
namespace {

namespace P = profile;
namespace R = reflection;

template <typename T>
inline T ReadField(void* base, size_t off) {
    return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(base) + off);
}

constexpr size_t kAactorSaveKeyOff = 0x0230;

// The actor_save base that owns the key field GetActorSaveKeyString reads, resolved on demand
// and cached; null means not resolvable yet, never no key.
std::atomic<void*> g_actorSaveCls{nullptr};
inline void* ActorSaveCls() {
    void* c = g_actorSaveCls.load(std::memory_order_acquire);
    if (!c) {
        c = R::FindClass(L"actor_save_C");
        if (c) g_actorSaveCls.store(c, std::memory_order_release);
    }
    return c;
}

// The seven building-piece roots, each a one-name class_ready group made on the game thread at the first ask: a group's
// ready publishes the root and its gone withdraws it, so a root that is not loaded yet is published when it loads and a class
// the index unlists, which may come back at the same address, is never read freed ("not a piece" until published again).
// Another thread reads the published pointers only.
constexpr const wchar_t* kPieceRootNames[] = {L"nail_C", L"customWall_C", L"customWall_unfinished_C", L"poster_C",
                                              L"rug_C", L"candle_C", L"ceilingstars_C"};
constexpr int kPieceRootCount = static_cast<int>(sizeof(kPieceRootNames) / sizeof(kPieceRootNames[0]));
std::atomic<void*> g_pieceRoot[kPieceRootCount];
std::atomic<bool>  g_pieceKeyRead{true};
std::atomic<uint64_t> g_pieceRootsEpoch{0};  // moves at each root publication (PieceRootsEpoch)
class_ready::Group* g_pieceGroup[kPieceRootCount];  // game thread only
std::atomic<bool> g_pieceRootsWatched{false};        // every group is made (set on the game thread, read by any)

bool OnPieceRootReady(void* ctx, void* const* classes) {
    g_pieceRoot[reinterpret_cast<intptr_t>(ctx)].store(classes[0], std::memory_order_release);
    g_pieceRootsEpoch.fetch_add(1, std::memory_order_release);
    return true;
}

void OnPieceRootGone(void* ctx) { g_pieceRoot[reinterpret_cast<intptr_t>(ctx)].store(nullptr, std::memory_order_release); }

// The first ask on the game thread makes the groups (a ready for a class listed now runs inside the call); a group the index
// refused, as it does inside its own drain, is made again at the next ask.
void WatchPieceRoots() {
    // The class index is the game thread's: an off-thread ask only reads the latch.
    if (g_pieceRootsWatched.load(std::memory_order_acquire) || game_thread::IsDefinitelyOffGameThread()) return;
    bool all = true;
    for (int i = 0; i < kPieceRootCount; ++i) {
        if (!g_pieceGroup[i])
            g_pieceGroup[i] = class_ready::Watch(&kPieceRootNames[i], 1, &OnPieceRootReady, &OnPieceRootGone,
                                                 reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        all = all && g_pieceGroup[i] != nullptr;
    }
    g_pieceRootsWatched.store(all, std::memory_order_release);
}

// The per-class GetKey cache, under a mutex: any thread may ask for a key, and lookups are per spawn
// or destroy.
std::mutex g_getKeyFnMutex;
struct ClassFn { R::SlotId slot; void* fn; };  // the class's SlotId: one loaded at a freed address is asked anew
std::unordered_map<void*, ClassFn> g_getKeyFnByClass;  // UClass* -> UFunction*

void* ResolveGetKeyFn(void* cls) {
    if (!cls) return nullptr;
    std::lock_guard<std::mutex> lk(g_getKeyFnMutex);
    auto it = g_getKeyFnByClass.find(cls);
    if (it != g_getKeyFnByClass.end() && R::IsSlotStill(cls, it->second.slot)) return it->second.fn;
    void* fn = R::FindFunction(cls, L"GetKey");
    g_getKeyFnByClass[cls] = {R::SlotOf(cls), fn};  // cache even null so we don't re-walk
    return fn;
}

R::FName CallGetKeyUFunction(void* obj) {
    void* cls = R::ClassOf(obj);
    void* fn = ResolveGetKeyFn(cls);
    if (!fn) return R::FName{0, 0};
    ue_wrap::ParamFrame f(fn);
    if (!ue_wrap::Call(obj, f)) return R::FName{0, 0};
    return f.Get<R::FName>(L"Key");
}
}  // namespace

bool IsClassBuildPiece(void* cls) {
    if (!cls) return false;
    WatchPieceRoots();
    for (int i = 0; i < kPieceRootCount; ++i)
        if (WalksToBase(cls, g_pieceRoot[i].load(std::memory_order_acquire))) return true;
    return false;
}

uint64_t PieceRootsEpoch() { return g_pieceRootsEpoch.load(std::memory_order_acquire); }

void SetBuildPieceKeyRead(bool on) { g_pieceKeyRead.store(on, std::memory_order_release); }

R::FName GetInteractableKey(void* obj) {
    if (!obj) return R::FName{0, 0};
    if (IsDescendantOfProp(obj)) {
        return ReadField<R::FName>(obj, P::off::Aprop_Key);
    }
    // The trash pile: a direct field.
    void* cls = R::ClassOf(obj);
    if (WalksToBase(cls, TrashBitsPileClass())) {
        return ReadField<R::FName>(obj, kAactorSaveKeyOff);
    }
    // A building piece: the same actor_save field.
    if (IsClassBuildPiece(cls))
        return g_pieceKeyRead.load(std::memory_order_acquire) ? ReadField<R::FName>(obj, kAactorSaveKeyOff)
                                                              : R::FName{0, 0};
    // The chip pile and the clump: the blueprint function.
    if (WalksToBase(cls, GarbageClumpClass()) || WalksToBase(cls, ChipPileClass())) {
        return CallGetKeyUFunction(obj);
    }
    return R::FName{0, 0};
}

std::wstring GetActorSaveKeyString(void* obj) {
    if (!obj) return {};
    void* base = ActorSaveCls();
    if (!base) return {};
    if (!WalksToBase(R::ClassOf(obj), base)) return {};   // NOT an actor_save: the offset is not its key
    return R::ToString(ReadActorSaveKey(obj));
}

R::FName ReadActorSaveKey(void* obj) {
    return obj ? ReadField<R::FName>(obj, kAactorSaveKeyOff) : R::FName{0, 0};
}

std::wstring GetInteractableKeyString(void* obj) {
    if (!obj) return {};
    const R::FName key = GetInteractableKey(obj);
    return R::ToString(key);
}

KeyField KeyFieldOf(void* cls) {
    if (!cls) return KeyField::None;
    // Both bases asked of the object index, which answers a class that is not loaded in one lookup, once per class
    // asked.
    void* prop = object_index::ClassByName(P::name::PropClass);
    if (prop && WalksToBase(cls, prop)) return KeyField::Prop;
    void* bits = object_index::ClassByName(L"trashBitsPile_C");
    return (bits && WalksToBase(cls, bits)) ? KeyField::ActorSave : KeyField::None;
}

R::FName ReadKeyField(void* obj, KeyField where) {
    if (!obj) return R::FName{0, 0};
    switch (where) {
        case KeyField::Prop:      return ReadField<R::FName>(obj, P::off::Aprop_Key);
        case KeyField::ActorSave: return ReadField<R::FName>(obj, kAactorSaveKeyOff);
        default:                  return R::FName{0, 0};
    }
}

R::FName GetKey(void* prop) {
    if (!prop) return R::FName{0, 0};
    return ReadField<R::FName>(prop, P::off::Aprop_Key);
}

std::wstring GetKeyString(void* prop) {
    if (!prop) return {};
    const R::FName key = GetKey(prop);
    return R::ToString(key);
}

}  // namespace ue_wrap::prop
