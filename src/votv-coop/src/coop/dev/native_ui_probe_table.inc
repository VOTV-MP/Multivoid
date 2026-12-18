// coop/dev/native_ui_probe_table.inc -- the probe's census tables, included by native_ui_probe.cpp
// inside its anonymous namespace after `struct FnRow`. Data only, so a recook diff is a table diff.

constexpr FnRow kFnTable[] = {
    // The panel API: one resolve on UPanelWidget serves every panel type, and UWidgetSwitcher has
    // no typed add of its own.
    {L"PanelWidget",        L"AddChild"},
    {L"PanelWidget",        L"RemoveChild"},
    {L"PanelWidget",        L"GetChildrenCount"},
    {L"PanelWidget",        L"GetChildAt"},
    {L"PanelWidget",        L"GetChildIndex"},
    // The switcher itself (placement).
    {L"WidgetSwitcher",     L"SetActiveWidgetIndex"},
    {L"WidgetSwitcher",     L"GetActiveWidgetIndex"},
    {L"WidgetSwitcher",     L"GetNumWidgets"},
    // Typed adds (each panel type has its own; cheaper than AddChild where it exists).
    {L"Overlay",            L"AddChildToOverlay"},
    {L"HorizontalBox",      L"AddChildToHorizontalBox"},
    {L"CanvasPanel",        L"AddChildToCanvas"},
    // The row's own widgets.
    {L"Image",              L"SetBrushFromMaterial"},
    {L"Image",              L"SetBrushFromTexture"},
    {L"Image",              L"SetBrushTintColor"},
    {L"Image",              L"SetBrushSize"},
    {L"SizeBox",            L"SetHeightOverride"},
    {L"SizeBox",            L"SetWidthOverride"},
    // Chrome.
    {L"EditableTextBox",    L"SetText"},
    {L"EditableTextBox",    L"GetText"},
    {L"TextBlock",          L"GetText"},
    {L"ScrollBox",          L"SetScrollOffset"},
    {L"ScrollBox",          L"GetScrollOffset"},
    {L"ScrollBox",          L"ScrollToEnd"},
    // Slot setters (alignment-driven layout, no offset math).
    {L"OverlaySlot",        L"SetHorizontalAlignment"},
    {L"OverlaySlot",        L"SetVerticalAlignment"},
    {L"OverlaySlot",        L"SetPadding"},
    {L"HorizontalBoxSlot",  L"SetSize"},
    {L"HorizontalBoxSlot",  L"SetPadding"},
    {L"HorizontalBoxSlot",  L"SetHorizontalAlignment"},
    {L"WidgetSwitcherSlot", L"SetHorizontalAlignment"},
    // UWidget reads the hover and geometry path needs.
    {L"Widget",             L"IsHovered"},
    {L"Widget",             L"GetDesiredSize"},
    {L"Widget",             L"GetCachedGeometry"},
    {L"Widget",             L"SetVisibility"},
};

// Classes only instantiated (no function of their own to resolve).
constexpr const wchar_t* kClassOnly[] = {
    L"ScrollBox", L"Overlay", L"SizeBox", L"Image", L"HorizontalBox", L"EditableTextBox",
    L"CanvasPanel", L"WidgetSwitcher", L"UserWidget", L"WidgetTree", L"TextBlock",
};
