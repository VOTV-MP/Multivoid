// coop/props/named_child.cpp -- see coop/props/named_child.h.

#include "coop/props/named_child.h"

#include "coop/config/config.h"  // [dev] the drill's red arm
#include "coop/config/config_registry.h"
#include "coop/element/portable_identity.h"
#include "coop/props/prop_synth_key.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/engine/engine.h"  // IsChildActor

#include <cwchar>
#include <iterator>

namespace coop::named_child {
namespace {

namespace L = ue_wrap::laptop;
namespace R = ue_wrap::reflection;

// Ours alone: a `mv_` key is the container lane's (remote_prop_drive), `rk_` and `cs_` are prop_synth_key's.
constexpr wchar_t kPrefix[] = L"nc_";
constexpr size_t  kPrefixLen = std::size(kPrefix) - 1;
constexpr size_t  kHexDigits = 16;  // the identity's 64-bit hash, as Name prints it

ue_wrap::CachedObjRef g_named[L::kPartCount];  // the parts last named in this world, for ForEachNamed

bool HasOurKey(void* actor) {
    if (!ue_wrap::prop::IsDescendantOfProp(actor)) return false;
    const R::FName key = ue_wrap::prop::GetKey(actor);
    return R::NameStartsWith(key, kPrefix) && IsNamedKey(R::ToString(key));
}

// Each part that could not be named is said once.
void WarnUnnamed(int i, const wchar_t* why) {
    static bool said[L::kPartCount] = {};
    if (said[i]) return;
    said[i] = true;
    UE_LOGW("named_child: %ls of the base computer is not named (%ls) -- on a host its guests' own goes at their join",
            L::PartComponent(i), why);
}

// True when part `i` holds our key, written here unless it held one already.
bool Name(void* part, int i) {
    if (HasOurKey(part)) return true;
    const std::wstring identity = coop::element::PortableIdentity(part);
    if (identity.empty()) {
        WarnUnnamed(i, L"it has no portable name");
        return false;
    }
    wchar_t key[24];
    swprintf(key, 24, L"%ls%016llx", kPrefix,
             static_cast<unsigned long long>(coop::element::IdentityHash(identity)));
    if (!coop::prop_synth_key::SetKey(part, key)) {
        WarnUnnamed(i, L"its setKey did not take");
        return false;
    }
    UE_LOGI("named_child: %ls of the base computer takes key '%ls' (%ls)", L::PartComponent(i), key, identity.c_str());
    return true;
}

// Names the parts of the world's computer, but for the component `skip` when one is given, and hands each named one
// to `each`.
template <class Each>
void NameParts(const wchar_t* skip, Each&& each) {
    void* const computer = L::EnsureResolved() ? L::Instance() : nullptr;
    if (!computer) {
        static bool said = false;
        if (!said) UE_LOGW("named_child: there is no base computer here -- its parts stay each machine's own");
        said = true;
        return;
    }
    for (int i = 0; i < L::kPartCount; ++i) {
        if (skip && std::wcscmp(L::PartComponent(i), skip) == 0) continue;
        void* const part = L::PartOf(computer, i);
        if (!part) {
            WarnUnnamed(i, L"its component holds no actor");
            continue;
        }
        if (!Name(part, i)) continue;
        g_named[i].Set(part);
        each(part);
    }
}

}  // namespace

bool Red(const char* arm) {
    static const std::string s = coop::config::ResolveString(::coop::config_registry::rows::pc_parts_red);
    return s == arm;
}

bool IsNamedKey(const std::wstring& key) {
    // The whole shape, not the prefix alone: a key of the game's own, 22 characters, may begin with it.
    if (key.size() != kPrefixLen + kHexDigits || key.compare(0, kPrefixLen, kPrefix) != 0) return false;
    for (size_t i = kPrefixLen; i < key.size(); ++i)
        if (!((key[i] >= L'0' && key[i] <= L'9') || (key[i] >= L'a' && key[i] <= L'f'))) return false;
    return true;
}

bool Excluded(void* actor) { return ue_wrap::engine::IsChildActor(actor) && !HasOurKey(actor); }

void ForEachNamed(void (*each)(void* part)) {
    for (const ue_wrap::CachedObjRef& named : g_named)
        if (void* const part = named.Get()) each(part);
}

void NameForSession(void (*enrol)(void* part)) {
    if (Red("noname")) return;  // [dev] the host names nothing, so no row names a part
    NameParts(nullptr, enrol);
}

void NameLocal(void (*track)(void* part)) {
    // [dev] miss: this joiner never names the speaker. untracked: the sweep does not know the parts.
    NameParts(Red("miss") ? L"pcpart_speakerR" : nullptr, [track](void* part) { if (!Red("untracked")) track(part); });
}

}  // namespace coop::named_child
