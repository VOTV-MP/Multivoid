// coop/object_content/kinds/paper_drawable_index.cpp -- the drawable papers of this world by their key (see paper_drawable.h).
//
// The lane names a paper by the hash of its prop's key, which the prop writes in its own init after the object is listed, and a
// hash cannot be turned back into the key's string; so the index keeps every listed paper and reads its key once it is there.
// Nothing here is read off the game thread (the kind's facts are a constant), so there is no published snapshot.
//
// A paper is READY, and only then resolves, when its render target exists: the paper's own BeginPlay makes it three latent resumes
// after the birth and then redraws the saved picture over it, so a copy applied earlier is overwritten by the older one. A paper
// that has none after kBirthFrames frames never gets one from its BeginPlay (it began with no index), and resolves anyway: the
// apply makes `rt` itself, through the paper's own setRt. A copy held for want of a paper is woken from here, by OnObjectKnown.

#include "coop/object_content/kinds/paper_drawable.h"
#include "paper_drawable_detail.h"

#include "coop/object_content/content.h"  // OnObjectKnown: a held copy's wake
#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/device_screen.h"

#include <algorithm>
#include <cwchar>
#include <vector>

// WHY THIS READS, AND WHAT BOUNDS IT: the readiness is signalled by the paper's own setRt (the script gate sees that Blueprint call,
// as it sees ui_paperDraw_C::quit), but a watch on it needs a reference row in the fingerprint table, taken from a rig capture; and
// a paper born with no index never calls setRt from its BeginPlay, so nothing at all signals that its target will not come. The
// frame count is that case's only bound. The reads end for each paper the tick it is known (IndexTick skips known entries, so a
// world of known papers reads nothing), and a paper of a key another paper already holds is left unknown and re-read, a scan of a
// few entries, until its twin is gone.
namespace coop::object_content::paper_drawable::impl {
namespace {

namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
namespace N  = ue_wrap::notebook;

struct Paper {
    void*                 rawProp = nullptr;   // as the listener named it, until it is held by a CachedObjRef
    ue_wrap::CachedObjRef prop;
    bool                  held = false;        // `prop` is set
    Key                   key = 0;             // 0: the prop has no key yet
    int32_t               index = -1;          // the object's slot in the object array, kept to tell its death from a successor's
    uint64_t              bornFrame = 0;
    bool                  known = false;       // key read and ready: the wake went
    bool                  dupSaid = false;     // another paper holds this key: said once
};

std::vector<Paper> g_papers;   // a few: the base's papers and what a player carries
std::vector<Key>   g_gone;     // keys of papers that died, for the lane
uint64_t           g_frame = 0;
bool               g_listening = false;
bool               g_seeded = false;
void*              g_cls = nullptr;
uint64_t           g_clsVersion = ~0ull;

void RefreshClass() {
    const uint64_t v = OI::ClassSetVersion();
    if (v == g_clsVersion && g_cls) return;
    g_clsVersion = v;
    g_cls = OI::ClassByName(L"prop_paper_drawable_C");
}

Paper* ByRaw(void* prop) {
    for (Paper& p : g_papers)
        if (p.rawProp == prop) return &p;
    return nullptr;
}

void Remove(size_t i) {
    if (g_papers[i].known) g_gone.push_back(g_papers[i].key);
    g_papers.erase(g_papers.begin() + static_cast<std::ptrdiff_t>(i));
}

void AddProp(void* prop, int32_t index) {
    if (!prop) return;
    if (Paper* const old = ByRaw(prop)) {
        // The same address and slot: the same object. Another slot, or a held object that is gone, is a successor the engine put at
        // the address of a death the drain has not reported yet: the old entry is that death's.
        if (old->index == index && !(old->held && !old->prop.Get())) return;
        Remove(static_cast<size_t>(old - g_papers.data()));
    }
    Paper p;
    p.rawProp = prop;
    p.index = index;
    p.bornFrame = g_frame;
    g_papers.push_back(std::move(p));
}

void OnCreated(void*, void* obj, void* cls, int32_t index) {
    if (cls && cls == g_cls) AddProp(obj, index);
}

void OnDeleted(void*, void* obj, void* cls, int32_t index) {
    // A death's object may be freed: the entry is found by its pointer and slot, and the death counts only when the slot no longer
    // holds that object (object_index.h, IsDeadTenant).
    for (size_t i = 0; i < g_papers.size(); ++i) {
        if (g_papers[i].rawProp != obj || g_papers[i].index != index) continue;
        if (OI::IsDeadTenant(obj, index, cls)) Remove(i);
        return;
    }
}

void SeedOne(void*, void* obj, int32_t index) { AddProp(obj, index); }

// Reads the paper's key and whether it is ready. True when it is known (key read, ready).
bool Read(Paper& p) {
    if (!p.held) {
        if (!R::IsLive(p.rawProp)) return false;
        p.prop.Set(p.rawProp);
        p.held = true;
    }
    void* const prop = p.prop.Get();
    if (!prop) return false;
    if (p.key == 0) {
        const std::wstring claim = ue_wrap::device_screen::PropKey(L"draw_", prop);
        Key k = 0;
        if (!claim.empty() && ParseClaimKey(claim.c_str(), k)) p.key = k;
    }
    if (p.key == 0) return false;
    if (!N::PaperRt(prop) && g_frame - p.bornFrame < kBirthFrames) return false;
    if (!p.known) {
        for (const Paper& o : g_papers)
            if (&o != &p && o.known && o.key == p.key) {
                if (!p.dupSaid) {
                    UE_LOGW("object_content: two drawable papers hold the key %016llx -- the second is not synced",
                            static_cast<unsigned long long>(p.key));
                    p.dupSaid = true;
                }
                return false;
            }
        p.known = true;
        p.dupSaid = false;   // its twin is gone: it is a paper of its own now
        UE_LOGI("object_content: paper %016llx known", static_cast<unsigned long long>(p.key));
        coop::object_content::OnObjectKnown(kKind, p.key);   // a copy held for want of this paper lands next tick
    }
    return true;
}

}  // namespace

bool ClaimKeyOf(Key key, wchar_t* out, size_t cap) {
    return out && cap >= kClaimKeyCap && swprintf_s(out, cap, L"draw_%016llx", static_cast<unsigned long long>(key)) > 0;
}

bool ParseClaimKey(const wchar_t* claimKey, Key& key) {
    if (!claimKey || claimKey[0] != L'd' || claimKey[1] != L'r' || claimKey[2] != L'a' || claimKey[3] != L'w' ||
        claimKey[4] != L'_')
        return false;
    Key v = 0;
    for (int i = 5; i < 21; ++i) {
        const wchar_t c = claimKey[i];
        const int d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : -1;
        if (d < 0) return false;
        v = (v << 4) | static_cast<Key>(d);
    }
    if (claimKey[21] != L'\0') return false;
    key = v;
    return true;
}

void IndexTick() {
    ++g_frame;
    RefreshClass();
    if (!g_listening) {
        OI::AddListener(OI::Listener{nullptr, &OnCreated, &OnDeleted});
        g_listening = true;
    }
    // The listener hears births from its registration on; papers listed before it are read once, when the class is there.
    if (g_listening && !g_seeded && g_cls) {
        OI::ForEachInstance(g_cls, &SeedOne, nullptr);
        g_seeded = true;
    }
    // A paper not known yet is read each tick until it is (its key is written by its own init, its render target by its
    // BeginPlay a few frames later): a handful of papers, for a few frames each. Nothing is read once all are known.
    for (size_t i = 0; i < g_papers.size();) {
        Paper& p = g_papers[i];
        if (p.known) {
            ++i;
            continue;
        }
        if (!p.held && !R::IsLive(p.rawProp)) {
            g_papers.erase(g_papers.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        Read(p);
        ++i;
    }
}

void* PaperOfKey(Key key) {
    for (Paper& p : g_papers) {
        if (p.key != key || key == 0) continue;
        if (!p.known && !Read(p)) continue;
        void* const prop = p.prop.Get();
        return prop && N::IsDrawablePaper(prop) ? prop : nullptr;
    }
    // A key asked for may belong to a paper this peer has not read yet.
    for (Paper& p : g_papers) {
        if (p.known || !Read(p) || p.key != key) continue;
        void* const prop = p.prop.Get();
        return prop && N::IsDrawablePaper(prop) ? prop : nullptr;
    }
    return nullptr;
}

bool KeyOfPaper(void* paper, Key& out) {
    for (Paper& p : g_papers) {
        if (p.rawProp != paper && p.prop.Raw() != paper) continue;
        if (p.key == 0) Read(p);
        if (p.key == 0 || p.dupSaid) return false;   // a second paper of a key is not synced: it has no key of its own to send under
        out = p.key;
        return true;
    }
    return false;
}

bool OwnsClass(void* cls) {
    RefreshClass();
    return cls && cls == g_cls;
}

bool TakeGone(Key& out) {
    if (g_gone.empty()) return false;
    out = g_gone.back();
    g_gone.pop_back();
    return true;
}

void ForgetPapers() {
    g_gone.clear();
    g_papers.clear();
    g_seeded = false;   // the next world's listed papers are read again (a birth the listener heard is added at once)
}

}  // namespace coop::object_content::paper_drawable::impl
