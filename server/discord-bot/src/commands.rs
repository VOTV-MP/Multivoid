//! The commands the bot has, and what each gets back. Pure: it is told who asked for what and
//! answers with what to do, with no connection to anything.

use crate::bug_pointer::{may_write, BugPointer, Tapped};
use crate::code_answer::lines;
use crate::code_finder::find;
use crate::code_table::CodeTable;
use crate::limits::Limits;
use crate::texts::{self, Lang, Pair};
use std::sync::Arc;
use std::time::Instant;
use twilight_model::application::interaction::application_command::CommandOptionValue;
use twilight_model::application::interaction::{Interaction, InteractionData};
use twilight_model::channel::message::{AllowedMentions, MessageFlags};
use twilight_model::http::interaction::{
    InteractionResponse, InteractionResponseData, InteractionResponseType,
};

pub struct Command {
    pub name: &'static str,
    pub shape: Shape,
}

pub enum Shape {
    /// `/name`: what it says of itself, and the one text it requires.
    Slash {
        description: &'static Pair,
        input: Option<Input>,
    },
    /// An entry in a message's Apps menu: its name is all a person sees, so it has two.
    Apps { name: &'static Pair },
}

pub struct Input {
    pub name: &'static str,
    pub description: &'static Pair,
    pub longest: u16,
}

const GAMES: &str = "games";
const CODE: &str = "code";
/// Also the name of what `/code` takes.
const TYPED: &str = "code";
const BUGS: &str = texts::BUGS_COMMAND.en;

pub const COMMANDS: &[Command] = &[
    Command {
        name: GAMES,
        shape: Shape::Slash {
            description: &texts::GAMES_COMMAND,
            input: None,
        },
    },
    Command {
        name: CODE,
        shape: Shape::Slash {
            description: &texts::CODE_COMMAND,
            input: Some(Input {
                name: TYPED,
                description: &texts::CODE_COMMAND,
                longest: 12,
            }),
        },
    },
    Command {
        name: BUGS,
        shape: Shape::Apps {
            name: &texts::BUGS_COMMAND,
        },
    },
];

/// What the bot reads of an interaction.
pub struct Ask<'a> {
    pub guild: Option<u64>,
    pub person: Option<u64>,
    pub command: Option<&'a str>,
    pub locale: Option<&'a str>,
    /// What was typed for the command.
    pub typed: Option<&'a str>,
    /// The message whose Apps menu was used.
    pub tapped: Option<Tapped<'a>>,
}

impl<'a> Ask<'a> {
    pub fn of(interaction: &'a Interaction) -> Self {
        let data = match &interaction.data {
            Some(InteractionData::ApplicationCommand(data)) => Some(data),
            _ => None,
        };
        let typed = data.and_then(|data| {
            data.options.iter().find_map(|option| match &option.value {
                CommandOptionValue::String(text) if option.name == TYPED => Some(text.as_str()),
                _ => None,
            })
        });
        let tapped = data.and_then(|data| {
            let messages = &data.resolved.as_ref()?.messages;
            let message = messages.get(&data.target_id?.cast())?;
            Some(Tapped::of(message, may_write(interaction)))
        });
        Ask {
            guild: interaction.guild_id.map(|id| id.get()),
            person: interaction.author_id().map(|id| id.get()),
            command: data.map(|data| data.name.as_str()),
            locale: interaction.locale.as_deref(),
            typed,
            tapped,
        }
    }
}

/// What goes under a tapped message, and whom to tell.
#[derive(Debug, PartialEq)]
pub struct Pointing {
    pub room: u64,
    pub message: u64,
    pub text: &'static str,
    /// The language of the one who tapped.
    pub lang: Lang,
}

#[derive(Debug, PartialEq)]
pub enum Action {
    Ignore,
    Say(String),
    NeedList(Lang),
    /// Post under the tapped message, then tell the one who tapped how it went.
    Point(Pointing),
}

/// Who asked, in which language and when.
struct Turn {
    person: u64,
    lang: Lang,
    now: Instant,
}

pub struct Commands {
    guilds: Vec<u64>,
    table: Arc<CodeTable>,
    pointer: BugPointer,
    limits: Limits,
    asked: u64,
}

impl Commands {
    pub fn new(guilds: Vec<u64>, table: Arc<CodeTable>, pointer: BugPointer) -> Self {
        Commands {
            guilds,
            table,
            pointer,
            limits: Limits::default(),
            asked: 0,
        }
    }

    /// A direct message, a server that is not on the list and a command the bot does not have
    /// get nothing at all.
    pub fn answer(&mut self, ask: &Ask, now: Instant) -> Action {
        let (Some(guild), Some(person), Some(name)) = (ask.guild, ask.person, ask.command) else {
            return Action::Ignore;
        };
        let run: fn(&mut Self, &Ask, &Turn) -> Action = match name {
            GAMES => Self::games,
            CODE => Self::code,
            BUGS => Self::point,
            _ => return Action::Ignore,
        };
        if !self.guilds.contains(&guild) {
            return Action::Ignore;
        }
        self.asked += 1;
        let turn = Turn {
            person,
            lang: Lang::from_locale(ask.locale),
            now,
        };
        if !self.limits.room_for(person, now) {
            return Action::Say(texts::SLOW.get(turn.lang).to_string());
        }
        let action = run(self, ask, &turn);
        // A tap the pointer turns down costs no command.
        if name != BUGS || matches!(action, Action::Point(_)) {
            self.limits.allow(person, now);
        }
        action
    }

    fn games(&mut self, _: &Ask, turn: &Turn) -> Action {
        Action::NeedList(turn.lang)
    }

    fn code(&mut self, ask: &Ask, turn: &Turn) -> Action {
        let typed = ask.typed.unwrap_or_default().trim();
        let mut codes = find(typed, &self.table).codes;
        if codes.is_empty() {
            // `T01` alone: asked here, it can mean nothing else.
            codes = find(&format!("MV-{typed}"), &self.table).codes;
        }
        Action::Say(if codes.is_empty() {
            texts::NO_CODE.get(turn.lang).to_string()
        } else {
            lines(&codes, turn.lang)
        })
    }

    fn point(&mut self, ask: &Ask, turn: &Turn) -> Action {
        let Some(tapped) = &ask.tapped else {
            return Action::Ignore;
        };
        match self.pointer.on_tap(turn.person, tapped, turn.now) {
            Ok(text) => Action::Point(Pointing {
                room: tapped.room,
                message: tapped.id,
                text,
                lang: turn.lang,
            }),
            Err(refusal) => Action::Say(refusal.get(turn.lang).to_string()),
        }
    }

    /// The commands asked for since the last call.
    pub fn take_asked(&mut self) -> u64 {
        std::mem::take(&mut self.asked)
    }
}

/// Seen by the asker alone, with no link preview.
fn flags() -> MessageFlags {
    MessageFlags::EPHEMERAL | MessageFlags::SUPPRESS_EMBEDS
}

fn response(kind: InteractionResponseType, content: Option<String>) -> InteractionResponse {
    InteractionResponse {
        kind,
        data: Some(InteractionResponseData {
            // No kind of mention is parsed, whatever the text holds.
            allowed_mentions: Some(AllowedMentions::default()),
            content,
            flags: Some(flags()),
            ..InteractionResponseData::default()
        }),
    }
}

/// An answer given at once.
pub fn say(text: &str) -> InteractionResponse {
    response(
        InteractionResponseType::ChannelMessageWithSource,
        Some(text.to_string()),
    )
}

/// "Thinking": Discord waits three seconds for this and then fifteen minutes for the text.
pub fn later() -> InteractionResponse {
    response(
        InteractionResponseType::DeferredChannelMessageWithSource,
        None,
    )
}

#[cfg(test)]
mod tests {
    use super::{later, say, Action, Ask, Commands, Pointing};
    use crate::bug_pointer::{BugPointer, Tapped};
    use crate::code_answer::Rooms;
    use crate::code_table::CodeTable;
    use crate::texts::{self, Lang};
    use std::sync::Arc;
    use std::time::Instant;
    use twilight_model::application::interaction::Interaction;
    use twilight_model::util::Timestamp;

    const HOME: u64 = 11;

    fn commands() -> Commands {
        let rooms = Rooms {
            guilds: vec![HOME],
            trial_webhook: None,
            quiet: Vec::new(),
            quiet_roles: Vec::new(),
            russian: Vec::new(),
        };
        let table = Arc::new(CodeTable::built_in().unwrap());
        let pointer = BugPointer::new(&rooms, table.clone());
        Commands::new(rooms.guilds, table, pointer)
    }

    fn ask<'a>(guild: Option<u64>, locale: Option<&'a str>) -> Ask<'a> {
        Ask {
            guild,
            person: Some(5),
            command: Some("games"),
            locale,
            typed: None,
            tapped: None,
        }
    }

    #[test]
    fn a_foreign_guild_a_dm_and_an_unknown_command_get_nothing() {
        let mut commands = commands();
        let now = Instant::now();
        assert_eq!(commands.answer(&ask(Some(12), None), now), Action::Ignore);
        assert_eq!(commands.answer(&ask(None, None), now), Action::Ignore);
        let other = Ask {
            command: Some("other"),
            ..ask(Some(HOME), None)
        };
        assert_eq!(commands.answer(&other, now), Action::Ignore);
        assert_eq!(commands.take_asked(), 0);
    }

    #[test]
    fn the_askers_language_then_slow_down() {
        let mut commands = commands();
        let now = Instant::now();
        for (locale, lang) in [
            (Some("ru"), Lang::Ru),
            (Some("en-US"), Lang::En),
            (Some("xx"), Lang::En),
        ] {
            assert_eq!(
                commands.answer(&ask(Some(HOME), locale), now),
                Action::NeedList(lang)
            );
        }
        commands.answer(&ask(Some(HOME), None), now);
        commands.answer(&ask(Some(HOME), None), now);
        assert_eq!(
            commands.answer(&ask(Some(HOME), Some("ru")), now),
            Action::Say(texts::SLOW.ru.to_string())
        );
        assert_eq!(commands.take_asked(), 6);
        assert_eq!(commands.take_asked(), 0);
    }

    fn code_said(typed: &str, locale: &str) -> String {
        let ask = Ask {
            command: Some("code"),
            typed: Some(typed),
            ..ask(Some(HOME), Some(locale))
        };
        match commands().answer(&ask, Instant::now()) {
            Action::Say(text) => text,
            other => panic!("{other:?}"),
        }
    }

    #[test]
    fn a_code_typed_whole_or_bare_is_explained_and_another_is_not() {
        let table = CodeTable::built_in().unwrap();
        let row = table.get("MV-T01").unwrap();
        for typed in ["MV-T01", "mv t01", "T01", " t01 "] {
            assert_eq!(
                code_said(typed, "en-US"),
                format!("`MV-T01` {}", row.text.en)
            );
        }
        assert_eq!(code_said("T01", "ru"), format!("`MV-T01` {}", row.text.ru));
        for typed in ["T99", "MV-T99", "", "hello"] {
            assert_eq!(code_said(typed, "ru"), texts::NO_CODE.ru, "{typed:?}");
        }
    }

    // The shape Discord sends, with invented ids.
    #[test]
    fn what_is_read_of_an_interaction() {
        let json = r#"{"id":"1","application_id":"2","type":2,"token":"t","version":1,
            "attachment_size_limit":1,"authorizing_integration_owners":{},"entitlements":[],
            "guild_id":"11","locale":"ru",
            "member":{"roles":[],"joined_at":null,"deaf":false,"mute":false,"flags":0,
                      "user":{"id":"5","username":"u","discriminator":"0","avatar":null}},
            "data":{"id":"3","name":"code","type":1,
                    "options":[{"name":"code","type":3,"value":"T01"}]}}"#;
        let interaction: Interaction = serde_json::from_str(json).unwrap();
        let ask = Ask::of(&interaction);
        assert_eq!((ask.guild, ask.person), (Some(11), Some(5)));
        assert_eq!((ask.command, ask.locale), (Some("code"), Some("ru")));
        assert_eq!(ask.typed, Some("T01"));
        assert!(ask.tapped.is_none());
    }

    #[test]
    fn what_is_read_of_a_tapped_message() {
        let epoch = Timestamp::from_secs(0).unwrap().iso_8601().to_string();
        let json = r#"{"id":"1","application_id":"2","type":2,"token":"t","version":1,
            "attachment_size_limit":1,"authorizing_integration_owners":{},"entitlements":[],
            "guild_id":"11","locale":"en-US",
            "member":{"roles":[],"joined_at":null,"deaf":false,"mute":false,"flags":0,
                      "user":{"id":"5","username":"u","discriminator":"0","avatar":null}},
            "data":{"id":"3","name":"Where bugs go","type":3,"target_id":"30","resolved":
              {"messages":{"30":{"id":"30","channel_id":"20","type":0,"content":"it crashed",
                "author":{"id":"6","username":"v","discriminator":"0","avatar":null},
                "attachments":[],"embeds":[],"mentions":[],"mention_roles":[],
                "mention_everyone":false,"pinned":false,"tts":false,
                "timestamp":"SENT","edited_timestamp":null}}}}}"#
            .replace("SENT", &epoch);
        let interaction: Interaction = serde_json::from_str(&json).unwrap();
        let ask = Ask::of(&interaction);
        assert_eq!(ask.command, Some("Where bugs go"));
        let tapped = ask.tapped.unwrap();
        assert_eq!((tapped.room, tapped.id, tapped.machine), (20, 30, false));
        assert_eq!(tapped.text, "it crashed");
    }

    #[test]
    fn a_tap_posts_the_pointer_once_and_answers_the_one_who_tapped() {
        let mut commands = commands();
        let now = Instant::now();
        let tap = |person| Ask {
            person: Some(person),
            command: Some("Where bugs go"),
            tapped: Some(Tapped {
                room: 20,
                id: 30,
                machine: false,
                may_write: true,
                text: "it crashed",
            }),
            ..ask(Some(HOME), Some("ru"))
        };
        let posted = Action::Point(Pointing {
            room: 20,
            message: 30,
            text: texts::BUGS.en,
            lang: Lang::Ru,
        });
        assert_eq!(commands.answer(&tap(5), now), posted);
        let again = Action::Say(texts::ALREADY.ru.to_string());
        assert_eq!(commands.answer(&tap(6), now), again);
    }

    #[test]
    fn a_tap_turned_down_costs_no_command() {
        let mut commands = commands();
        let now = Instant::now();
        let tap = |machine| Ask {
            command: Some("Where bugs go"),
            tapped: Some(Tapped {
                room: 20,
                id: 30,
                machine,
                may_write: true,
                text: "it crashed",
            }),
            ..ask(Some(HOME), None)
        };
        // One post counts; "already", "not here" and the pointer's own "slow down" do not.
        assert!(matches!(
            commands.answer(&tap(false), now),
            Action::Point(_)
        ));
        for _ in 0..10 {
            commands.answer(&tap(false), now);
            commands.answer(&tap(true), now);
        }
        for _ in 0..4 {
            let games = commands.answer(&ask(Some(HOME), None), now);
            assert_eq!(games, Action::NeedList(Lang::En));
        }
        let last = commands.answer(&ask(Some(HOME), None), now);
        assert_eq!(last, Action::Say(texts::SLOW.en.to_string()));
    }

    #[test]
    fn every_answer_is_private_and_mentions_nobody() {
        for (response, kind) in [(say("@everyone"), 4), (later(), 5)] {
            let sent = serde_json::to_value(&response).unwrap();
            assert_eq!(sent["type"], kind);
            assert_eq!(sent["data"]["flags"], 64 | 4);
            assert_eq!(
                sent["data"]["allowed_mentions"],
                serde_json::json!({"parse": []})
            );
        }
    }
}
