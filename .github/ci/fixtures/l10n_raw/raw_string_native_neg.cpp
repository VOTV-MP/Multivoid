// fixture-path: src/votv-coop/src/ui/native_fixture.cpp
// Looked-up text, reflection names, a field VALUE, a one-letter glyph, an empty string and a variable are no raw string.
void Build(void* panel, void* donor, void* switcher) {
    NS::AddText(panel, coop::text::FromUtf8Lossy(l10n::T("Password")).c_str(), 16, kAccent, NS::kJustLeft, 0.f);
    NS::BuildButton(footRow, donor, HR::Wide(l10n::Tc("browser", "Back")).c_str(), NS::kFooterBtnPx);
    SetStatus(Widen(std::string(l10n::T("Busy"))), kBad);
    SetText(g_recap, L"" + Widen(g_master), kDim);
    NS::AddText(panel, L"", 16, kText, NS::kJustLeft, 0.f);
    NS::AddText(panel, L"x", 16, kText, NS::kJustLeft, 0.f);
    void* saveSlots = NS::SwitcherChild(switcher, L"ui_saveSlots_C");
    void* box = NS::Spawn(L"HorizontalBox", panel);
    TF::SetText(g_pwField, "hunter2");
    SetText(g_status, status, kText);
}
// Table and local literals that are not text: a class name, a path, a template call's property name, a separator.
const wchar_t* kClass = L"ui_saveSlots_C";
const std::wstring kArgs = L"/select,\"" + zipPath + L"\"";
void Read(Fn& f) { void* v = f.Get<void*>(L"ReturnValue"); path = dir + slot + L".sav"; sep = L", "; }
