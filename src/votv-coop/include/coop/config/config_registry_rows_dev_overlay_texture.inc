// coop/config/config_registry_rows_dev_overlay_texture.inc -- the [dev] row of the overlay texture probe
// (ui/overlay_texture_probe.h). Included by config_registry_rows_dev_siblings.inc at its end, as _dev_vulkan.inc
// is, so the row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(overlay_texture_probe, "overlay_texture_probe", "dev", "off", "off|upload|leak", "VOTVCOOP_OVERLAY_TEXTURE_PROBE",
    "Dev probe (any RHI; add -dx12 or -vulkan to the game for the others): upload decides the verdict once, from "
    "events -- an 8x8 BGRA block is uploaded through overlay_backend::CreateTextureFromBgra, drawn and released in "
    "the same frame, and the line reads uploaded 8x8 on <RHI>, drawn, released once the BACKEND's own count of "
    "textures is back to where it began (the device object freed), after the refusals (an upload or a release "
    "from another thread, a short buffer, an oversize side) were checked. A second line then reads stale "
    "handle released again after its slot was reused: the new texture stayed live, once the first handle "
    "was released twice more and a new texture took its slot. leak is its red control: the release "
    "is skipped, so the backend's count stays up with nothing releasing and the line reads FAIL.")
