// coop/config/config_registry_rows_dev_chat.inc -- the [dev] rows of the chat and interface-language drills: the chat drill, the
// l10n drill, the chat drill's red arms and the chat channels' selftest red, in their order. Included by
// config_registry_rows_dev.inc where they stood, so each row keeps its place in every expansion of the list. The entry
// forms are config_registry_rows.inc's.

CFG_ENUM(chat_drill, "chat_drill", "dev", "off", "off|history|seed|i18n|span|complete|rich|bubble|native|circle|words|tabs", "VOTVCOOP_CHAT_DRILL",
    "Developer: chat checks judged in memory -- history (the host), seed (the second joiner), i18n "
    "(every peer), span (every peer: a mid-line nick's span through the feed), complete (every peer types "
    "a two-candidate prefix and Tabs twice, then a /help prefix and Tab, into the chat bar and submits it), "
    "rich (the host and client 1: a [shake] line and :smile: parsed as the chat parses them, the parser's cap on "
    "a long line, the emoji table loaded once, the animation budget), bubble (the host and client 1: with client 1's plate on the "
    "host's screen the host says go, client 1 says one line with emotes and a [shake] run, and the host judges from its "
    "own bubble cache that the bubble drew an emote and an animated run, `rig: VERDICT chat-bubble`), native (the "
    "host and client 1, with drill_cursor=1: the chat's own surfaces by posted keys and clicks, then red arms, "
    "`rig: VERDICT chat_native`), circle (the host, client 1 and client 2, which leaves and rejoins: who hears a "
    "nearby line, what a joiner's history holds, and a channel the host has changed, `rig: VERDICT chat-circle`), "
    "words (the host and client 1: what the typing bar says before the field, a signed line, and a table changed under a "
    "typed line, `rig: VERDICT chat-words`), tabs (the host and client 1: the tabs over the chat, their unread counts "
    "and what each keeps through a changed table, `rig: VERDICT chat-tabs`); the others print [CHAT-DRILL] PASS, FAIL "
    "or ABORT.")
CFG_FLAG(voice_nomic_drill, "voice_nomic_drill", "dev", false, "VOTVCOOP_VOICE_NOMIC_DRILL",
    "Developer: the voice devices start as on a machine with no microphone.")
CFG_ENUM(l10n_drill, "l10n_drill", "dev", "off", "off|translated|english", "VOTVCOOP_L10N_DRILL",
    "Developer: the interface-language drill on each peer -- opens the Tools window, waits for the join line, "
    "then expects them translated or English; prints [L10N-DRILL] DONE or FAIL.")
CFG_FLAG(chat_span_prefix, "chat_span_prefix", "dev", false, "VOTVCOOP_CHAT_SPAN_PREFIX",
    "Developer: keep a peer action's nick as a prefix wherever its sentence put it (the chat drill's span red).")
CFG_FLAG(chat_drill_bad_nick, "chat_drill_bad_nick", "dev", false, "VOTVCOOP_CHAT_DRILL_BAD_NICK",
    "Developer: the chat drill announces a wrong nickname (the i18n red).")
CFG_FLAG(chat_no_retain, "chat_no_retain", "dev", false, "VOTVCOOP_CHAT_NO_RETAIN",
    "Developer: never keep a chat line in history (the chat drill's history red).")
CFG_FLAG(chat_seed_suppress, "chat_seed_suppress", "dev", false, "VOTVCOOP_CHAT_SEED_SUPPRESS",
    "Developer: send a joiner no chat history (the seed red).")
CFG_FLAG(chat_repeat_filter_off, "chat_repeat_filter_off", "dev", false, "VOTVCOOP_CHAT_REPEAT_FILTER_OFF",
    "Developer: no line counts as already shown, so a client shows one again each time it arrives. The seed arm's second "
    "red and the red of the chat-seen selftest.")
CFG_FLAG(chat_complete_break, "chat_complete_break", "dev", false, "VOTVCOOP_CHAT_COMPLETE_BREAK",
    "Developer: the chat bar's command completion finds nothing (the chat drill's complete red).")
CFG_FLAG(chat_rich_nocap, "chat_rich_nocap", "dev", false, "VOTVCOOP_CHAT_RICH_NOCAP",
    "Developer: the chat parser reads tags and emotes to the end of a line, whatever its length (the chat drill's rich red).")
CFG_FLAG(chat_line_nobudget, "chat_line_nobudget", "dev", false, "VOTVCOOP_CHAT_LINE_NOBUDGET",
    "Developer: no animation budget: a chat line and an overhead bubble animate their [shake] and [rainbow] characters past the step's budget (the chat drill's rich red).")
CFG_FLAG(chat_bubble_rich_off, "chat_bubble_rich_off", "dev", false, "VOTVCOOP_CHAT_BUBBLE_RICH_OFF",
    "Developer: an overhead chat bubble draws its line as plain text, no emotes and no [shake] or [rainbow] runs (the chat drill's bubble red).")
CFG_FLAG(chat_circle_off, "chat_circle_off", "dev", false, "VOTVCOOP_CHAT_CIRCLE_OFF",
    "Developer: every seated player hears a nearby line, whatever the distance (the chat drill's first circle red).")
CFG_FLAG(chat_confirm_off, "chat_confirm_off", "dev", false, "VOTVCOOP_CHAT_CONFIRM_OFF",
    "Developer: a changed channel table never leaves the typing bar unconfirmed, so the first Enter sends (the chat drill's "
    "words red).")
CFG_FLAG(chat_cap_all, "chat_cap_all", "dev", false, "VOTVCOOP_CHAT_CAP_ALL",
    "Developer: one history cap for all the chat's tabs, so talk in one tab takes another's lines (the chat drill's tabs "
    "red).")
CFG_FLAG(chat_record_nearby, "chat_record_nearby", "dev", false, "VOTVCOOP_CHAT_RECORD_NEARBY",
    "Developer: a nearby line is put in the lobby's record too, so a joiner is seeded with it (the chat drill's "
    "second circle red).")
CFG_FLAG(selftest_break_chat_channels, "selftest_break_chat_channels", "dev", false, "VOTVCOOP_SELFTEST_BREAK_CHAT_CHANNELS",
    "Red arm of the chat channels' selftests: the table check answers yes to every table, so each of the three must fail.")
