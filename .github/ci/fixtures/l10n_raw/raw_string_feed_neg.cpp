// fixture-path: src/votv-coop/src/coop/feed_fixture.cpp
// A looked-up line, a composed variable, the chat's own wire text and a literal with no letters are no raw string.
void Say(const std::string& line, char* buf) {
    coop::chat_feed::Push(std::string(l10n::T("No safe place to land there.")), coop::chat_feed::Keep::Transient);
    coop::chat_feed::Push(std::string(buf), coop::chat_feed::Keep::Transient);
    coop::chat_feed::Push(line, coop::chat_feed::Keep::History);
    coop::chat_feed::Push(L"--", coop::chat_feed::Keep::Transient);
    coop::chat_feed::PushWireChat("nick: hello", 4, 0, 1, false);
    Log("Pushing a line", line);
}
