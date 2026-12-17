// expect: raw-string 4
// fixture-path: src/votv-coop/src/coop/feed_fixture.cpp
void Say() {
    coop::chat_feed::Push(L"The host has not allowed this.", coop::chat_feed::Keep::Transient);
    coop::chat_feed::Push(std::string("Nothing happened."), coop::chat_feed::Keep::Transient);
    coop::chat_feed::PushDelayed("Welcome back", 5000, coop::chat_feed::Keep::History);
    coop::chat_feed::PushAction("took the key", 0, 0, 0);
}
