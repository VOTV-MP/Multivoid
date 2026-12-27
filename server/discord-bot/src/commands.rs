//! The commands the bot has, and what each gets back. Pure: it is told who asked for what and
//! answers with what to do, with no connection to anything.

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
    pub description: &'static Pair,
    /// The one text the command requires.
    pub input: Option<Input>,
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

pub const COMMANDS: &[Command] = &[
    Command {
        name: GAMES,
        description: &texts::GAMES_COMMAND,
        input: None,
    },
    Command {
        name: CODE,
        description: &texts::CODE_COMMAND,
        input: Some(Input {
            name: TYPED,
            description: &texts::CODE_COMMAND,
            longest: 12,
        }),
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
        Ask {
            guild: interaction.guild_id.map(|id| id.get()),
            person: interaction.author_id().map(|id| id.get()),
            command: data.map(|data| data.name.as_str()),
            locale: interaction.locale.as_deref(),
            typed,
        }
    }
}

#[derive(Debug, PartialEq)]
pub enum Action {
    Ignore,
    Say(String),
    NeedList(Lang),
}

pub struct Commands {
    guilds: Vec<u64>,
    table: Arc<CodeTable>,
    limits: Limits,
    asked: u64,
}

impl Commands {
    pub fn new(guilds: Vec<u64>, table: Arc<CodeTable>) -> Self {
        Commands {
            guilds,
            table,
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
        let run: fn(&Self, &Ask, Lang) -> Action = match name {
            GAMES => Self::games,
            CODE => Self::code,
            _ => return Action::Ignore,
        };
        if !self.guilds.contains(&guild) {
            return Action::Ignore;
        }
        self.asked += 1;
        let lang = Lang::from_locale(ask.locale);
        if !self.limits.allow(person, now) {
            return Action::Say(texts::SLOW.get(lang).to_string());
        }
        run(self, ask, lang)
    }

    fn games(&self, _: &Ask, lang: Lang) -> Action {
        Action::NeedList(lang)
    }

    fn code(&self, ask: &Ask, lang: Lang) -> Action {
        let typed = ask.typed.unwrap_or_default().trim();
        let mut codes = find(typed, &self.table).codes;
        if codes.is_empty() {
            // `T01` alone: asked here, it can mean nothing else.
            codes = find(&format!("MV-{typed}"), &self.table).codes;
        }
        Action::Say(if codes.is_empty() {
            texts::NO_CODE.get(lang).to_string()
        } else {
            lines(&codes, lang)
        })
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
    use super::{later, say, Action, Ask, Commands};
    use crate::code_table::CodeTable;
    use crate::texts::{self, Lang};
    use std::sync::Arc;
    use std::time::Instant;
    use twilight_model::application::interaction::Interaction;

    const HOME: u64 = 11;

    fn commands() -> Commands {
        Commands::new(vec![HOME], Arc::new(CodeTable::built_in().unwrap()))
    }

    fn ask<'a>(guild: Option<u64>, locale: Option<&'a str>) -> Ask<'a> {
        Ask {
            guild,
            person: Some(5),
            command: Some("games"),
            locale,
            typed: None,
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
