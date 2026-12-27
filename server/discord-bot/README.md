# coop-discord-bot

The Discord bot of the project. It has one command, `/games`: how many games are open, how
many people play, and up to 15 of the games, answered to the asker alone in Russian for a
Russian Discord and in English for every other.

- It reads the public list the game's own browser reads, when somebody asks, and keeps one
  answer for ten seconds. Of each game it reads the name, the seats and the lock, nothing else.
- A lobby's name is a stranger's text: it is cut to one short plain line with no markup, no
  link and no mention, and every answer has mentions switched off.
- Five commands a minute for one person, sixty in all. Nothing is stored about anybody.
- It asks for no intent: it reads no message. It connects out only and opens no port.
- At the start it writes its commands where Discord holds different ones, and says one line in
  the moderators' room, at most once in ten minutes.

A server that is not listed in `BOT_GUILDS`, and a direct message, get no answer. The bot
being down changes nothing for a player: neither the mod nor the list server knows of it.

## Environment

| Variable | Meaning |
|---|---|
| `BOT_TOKEN_FILE` | the file with the token; default `$CREDENTIALS_DIRECTORY/token` |
| `BOT_GUILDS` | ids of the servers it answers, comma separated; required |
| `BOT_LIST_URL` | the list's address, https only; default the official master's `/v1/lobbies` |
| `BOT_NOTICE_ROOM` | id of the room for the start line; optional |
| `STATE_DIRECTORY` | where the time of the last start line is kept |

A missing or malformed value, a refused token and a fatal close of the gateway end the program
with status 78, on which the service manager does not start it again.

## Build and test

```sh
cargo test --locked --manifest-path server/discord-bot/Cargo.toml
cargo run --release --manifest-path server/discord-bot/Cargo.toml -- --print-list en
```

`--print-list en|ru` fetches the list once and prints the answer the bot would give; it needs
no token and no Discord.

## Running it

A systemd unit runs it as a throwaway user with a read-only file system, the token handed over
as a credential, and ceilings of 64 MiB of memory and a fifth of a CPU. The unit cannot reach
the box's own services over loopback or a private address. The Linux binary is built by hand
by the `discord-bot` workflow, which prints its sha256.
