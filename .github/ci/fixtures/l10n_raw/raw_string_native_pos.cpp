// expect: raw-string 13
// fixture-path: src/votv-coop/src/ui/native_fixture.cpp
// Three strings no call names (a table, a local) and ten strings that flow into a sink.
const wchar_t* kTitle = L"A local the screen reads later";
inline constexpr HC::Answer kWho[1] = {
    {L"Anyone can join", L"Your session is open to everyone."},
};
void Build(void* panel, void* col, void* shell, void* footRow, void* donor) {
    NS::AddText(panel, L"Password", 16, kAccent, NS::kJustLeft, 0.f);
    NS::BuildButton(footRow, donor, L"Back", NS::kFooterBtnPx);
    SetStatus(L"Busy -- another host or join is already starting.", kBad);
    SetText(g_recap, L"Master server: " + Widen(g_master), kDim);
    SectionBody(col, L"Your session:");
    TF::Create(row, L"server name", 24, kFieldW);
    NS::BuildWindowShell(shell, 600.f, 400.f, L"Session settings", out);
    SetStatus(Widen(std::string("Host failed: ") + info.text), kBad);
    E::InjectCanvasButton(buttonStart, L"Multiplayer", &btn);
    coop::host_notice::Say("Hosting started", coop::host_state::HostStatusKind::Info);
}
