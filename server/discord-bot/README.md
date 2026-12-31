# coop-discord-bot

The Discord bot of the project. It answers in Russian or in English.

- `/games`: how many games are open, how many people play, and up to 15 of the games, to the
  asker alone, in the language of the asker's Discord.
- `/code`: what an error code of the mod means (`MV-T01`, or `T01` alone), to the asker alone.
- A code written in a message gets a reply with its line, at most three codes, with no ping. A
  code explained in a room is not explained there again for ten minutes. The reply is Russian if
  the message has Russian letters; with no letters at all, the room decides.
- A question the FAQ answers gets a link to the answer and its first line. The bot has no
  answers of its own: it finds each one by its heading in the FAQ rooms, when it connects and after
  every change there, so what is edited in the room is edited in the reply. Only in the rooms
  listed for it, never under a reply to somebody; two questions a message, the same one once an
  hour in a room, two replies a minute to one person, twenty in all.
- A message about AI and the mod gets one reply that says how it is made, with a picture: a
  question or a statement that it is made with AI, and any word of slop or vibecoding. "Is this
  vibecoded" gets one short line instead. Once an hour in a room, one a minute to one person,
  five in all. The AI of the game's creatures gets none. A code in the same message goes first.
- "Where bugs go" (right click a message, Apps): a reply under that message asks to try without
  other mods, on GitHub. Once a message; never under a bot, nor where the asker may not write.

The texts of the codes are in `codes.tsv`; a test holds them to the codes the mod can show. The
words that make a question are in `questions.tsv`, the headings in `src/faq_page.rs`: a heading
renamed in the FAQ is renamed there too, and the log names every one the bot does not find.

A message those words say nothing of, of 30 words at most and with no other game or program named,
goes to `src/faq_guess.rs`. It adds up numbers from
`faq_guess.bin` for the pieces of the words and names a question, or a trouble the FAQ
answers, only when it is sure. The numbers
were learnt outside the bot, from phrases written for it and from messages of our server; the file
holds numbers alone, and the messages are not published.

- It reads the public list the game's own browser reads, when somebody asks, and keeps one
  answer for ten seconds. Of each game it reads the name, the seats and the lock, nothing else.
- A lobby's name is a stranger's text: it is cut to one short plain line with no markup, no
  link and no mention, and every answer has mentions switched off.
- It reads messages only to find codes and those questions: nothing of a message is kept or
  logged. Nothing is read from a link or a quoted line. Bots and webhooks get no reply.
- Five commands a minute for one person, sixty in all; three replies to one person, thirty in
  all; two bug replies a minute for one person. It connects out only and opens no port.
- At the start it writes its commands where Discord holds different ones, and says one line in
  the moderators' room, at most once in ten minutes.
- A call Discord calls too many is not repeated; only the start tries again, a minute on.

A server that is not listed in `BOT_GUILDS`, and a direct message, get no answer. The bot
being down changes nothing for a player: neither the mod nor the list server knows of it.

The application needs the Message Content intent switched on (Developer Portal, its Bot page);
without it Discord closes the connection and the bot stops.

## Environment

| Variable | Meaning |
|---|---|
| `BOT_TOKEN_FILE` | the file with the token; default `$CREDENTIALS_DIRECTORY/token` |
| `BOT_GUILDS` | ids of the servers it answers, comma separated; required |
| `BOT_LIST_URL` | the list's address, https only; default the official master's `/v1/lobbies` |
| `BOT_NOTICE_ROOM` | id of the room for the start line; optional |
| `BOT_QUIET_ROOMS` | ids of rooms where it posts no reply; comma separated |
| `BOT_QUIET_ROLES` | ids of roles whose holders' messages are not replied to |
| `BOT_RU_ROOMS` | ids of rooms answered in Russian when a message has no words |
| `BOT_FAQ_ROOMS` | ids of the rooms that hold the FAQ, in any language; comma separated |
| `BOT_QUESTION_ROOMS` | ids of the only rooms where questions of the FAQ are answered |
| `BOT_AI_PICTURES` | picture files, 1 MiB each at most, sent in turn with the reply about AI; comma separated |
| `BOT_TRIAL_WEBHOOK` | one webhook id replied to like a person; for a demo server only |
| `STATE_DIRECTORY` | where the time of the last start line is kept |

A missing or malformed value, a refused token and a fatal close of the gateway end the program
with status 78, on which the service manager does not start it again.

## Build and test

```sh
cargo test --locked --manifest-path server/discord-bot/Cargo.toml
cargo run --release --manifest-path server/discord-bot/Cargo.toml -- --print-list en
```

The tests run the whole bot against a false Discord and a false list server on 127.0.0.1; no
token and no network is needed. Where Discord is cannot be changed by any setting.

`--print-list en|ru` fetches the list once and prints the answer the bot would give; it needs
no token and no Discord.

## Running it

A systemd unit runs it as a throwaway user with a read-only file system, the token handed over
as a credential, and ceilings of 64 MiB of memory and a fifth of a CPU. The unit cannot reach
the box's own services over loopback or a private address. The Linux binary is built by hand
by the `discord-bot` workflow, which prints its sha256.
