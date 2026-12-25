// ui/game_icons.cpp -- see ui/game_icons.h.

#include "ui/game_icons.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"

namespace ui::game_icons {
namespace {

struct IconSlot {
    const wchar_t*        path;
    ue_wrap::CachedObjRef ref;
    bool                  failed = false;
};

}  // namespace

// The HUD's textures are resident only while the HUD is, so none is expected to be loaded: each is loaded by its path once,
// held by a slot-validated ref (loaded again if the collector took it). A failure with the loader there is latched and said once
// per path; with no loader it is tried again at the next call.
void* Texture(Icon icon) {
    static IconSlot sSlots[static_cast<int>(Icon::Count)] = {
        {L"/Game/textures/ui/icon_hunger.icon_hunger"},
        {L"/Game/textures/ui/icon_stamina.icon_stamina"},
        {L"/Game/textures/ui/camSound.camSound"},
        {L"/Game/textures/ui/camSoundNo.camSoundNo"},
        {L"/Game/textures/ui/emojiSheet.emojiSheet"},
    };
    IconSlot& s = sSlots[static_cast<int>(icon)];
    if (void* const live = s.ref.Get()) return live;
    if (s.failed || !ue_wrap::asset_load::Available()) return nullptr;
    void* const tex = ue_wrap::asset_load::LoadObjectByPath(s.path);
    if (!tex) {
        s.failed = true;
        UE_LOGW("game_icons: the game's picture '%ls' did not load -- its icon stays blank", s.path);
        return nullptr;
    }
    s.ref.Set(tex);
    return tex;
}

}  // namespace ui::game_icons
