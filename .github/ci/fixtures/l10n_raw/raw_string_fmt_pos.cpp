// expect: raw-string 2
// fixture-path: src/votv-coop/src/coop/fmt_fixture.cpp
void Say(char* buf, size_t n, int day) {
    l10n::Fmt(buf, n, "Day %d of the run", day);
    l10n::FmtSpan(buf, n, &span, "%1$s joined the game", name);
}
