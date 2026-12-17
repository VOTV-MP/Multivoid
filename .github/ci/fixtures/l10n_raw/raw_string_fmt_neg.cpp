// fixture-path: src/votv-coop/src/coop/fmt_fixture.cpp
// A looked-up format, and a literal given as an ARGUMENT (the data a conversion prints), are no raw string.
void Say(char* buf, size_t n, int day) {
    l10n::Fmt(buf, n, l10n::T("Day %d of the run"), day);
    l10n::FmtSpan(buf, n, &span, l10n::T("%1$s joined the game"), "nick");
    l10n::Fmt(buf, n, l10n::Tc("ctx", "%s"), "Kerfur");
    snprintf(buf, n, "Day %d of the run", day);
}
