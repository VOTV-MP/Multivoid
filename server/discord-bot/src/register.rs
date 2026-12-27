//! The commands as Discord holds them for each server, written only when they differ from the
//! bot's table. A command of a server is used in that server only.

use crate::commands::{self, Input, Shape, COMMANDS};
use crate::rest_error::{persist, Failure, Refused};
use crate::texts::Pair;
use std::collections::{BTreeMap, HashMap};
use twilight_http::Client;
use twilight_model::application::command::{
    Command, CommandOption, CommandOptionType, CommandType,
};
use twilight_model::id::marker::GuildMarker;
use twilight_model::id::Id;

fn russian(text: &Pair) -> HashMap<String, String> {
    HashMap::from([("ru".to_string(), text.ru.to_string())])
}

fn option_of(input: &Input) -> CommandOption {
    CommandOption {
        autocomplete: None,
        channel_types: None,
        choices: None,
        description: input.description.en.to_string(),
        description_localizations: Some(russian(input.description)),
        kind: CommandOptionType::String,
        max_length: Some(input.longest),
        max_value: None,
        min_length: None,
        min_value: None,
        name: input.name.to_string(),
        name_localizations: None,
        options: None,
        file_types: None,
        required: Some(true),
    }
}

/// One command of the table as Discord's record.
fn record(command: &commands::Command) -> Command {
    let (kind, description, name_localizations, description_localizations, options) =
        match &command.shape {
            Shape::Slash { description, input } => (
                CommandType::ChatInput,
                description.en.to_string(),
                None,
                Some(russian(description)),
                input.iter().map(option_of).collect(),
            ),
            // Discord gives an entry of a message's menu no description at all.
            Shape::Apps { name } => (
                CommandType::Message,
                String::new(),
                Some(russian(name)),
                None,
                Vec::new(),
            ),
        };
    #[allow(deprecated)]
    Command {
        application_id: None,
        contexts: None,
        default_member_permissions: None,
        description,
        description_localizations,
        dm_permission: None,
        guild_id: None,
        id: None,
        integration_types: None,
        kind,
        name: command.name.to_string(),
        name_localizations,
        nsfw: None,
        options,
        version: Id::new(1),
    }
}

/// The table as Discord's records.
fn ours() -> Vec<Command> {
    COMMANDS.iter().map(record).collect()
}

/// What of a command the bot sets. Discord's ids and versions are its own.
#[derive(Debug, PartialEq, Eq, PartialOrd, Ord)]
struct Set<'a> {
    name: &'a str,
    kind: u8,
    description: &'a str,
    name_words: Words<'a>,
    description_words: Words<'a>,
    options: Vec<OptionSet<'a>>,
}

#[derive(Debug, PartialEq, Eq, PartialOrd, Ord)]
struct OptionSet<'a> {
    name: &'a str,
    kind: &'static str,
    description: &'a str,
    description_words: Words<'a>,
    required: bool,
    longest: Option<u16>,
}

type Words<'a> = BTreeMap<&'a str, &'a str>;

fn words(map: &Option<HashMap<String, String>>) -> Words<'_> {
    map.iter()
        .flatten()
        .map(|(k, v)| (k.as_str(), v.as_str()))
        .collect()
}

fn option_set(option: &CommandOption) -> OptionSet<'_> {
    OptionSet {
        name: &option.name,
        kind: option.kind.kind(),
        description: &option.description,
        description_words: words(&option.description_localizations),
        required: option.required == Some(true),
        longest: option.max_length,
    }
}

fn set_of(commands: &[Command]) -> Vec<Set<'_>> {
    let mut set: Vec<Set> = commands
        .iter()
        .map(|c| Set {
            name: &c.name,
            kind: u8::from(c.kind),
            description: &c.description,
            name_words: words(&c.name_localizations),
            description_words: words(&c.description_localizations),
            options: c.options.iter().map(option_set).collect(),
        })
        .collect();
    set.sort();
    set
}

/// Bring every server's commands to the table.
pub async fn register(http: &Client, guilds: &[Id<GuildMarker>]) -> Result<(), Refused> {
    let application = persist("the application's id", || async {
        let response = http
            .current_user_application()
            .await
            .map_err(|e| Failure::of(&e))?;
        response
            .model()
            .await
            .map(|a| a.id)
            .map_err(|_| Failure::Unread("an unreadable answer"))
    })
    .await?;
    let Some(application) = application else {
        return Ok(());
    };
    let ours = ours();
    for &guild in guilds {
        let held = persist("reading the commands", || async {
            let request = http.interaction(application);
            let response = request
                .guild_commands(guild)
                .with_localizations(true)
                .await
                .map_err(|e| Failure::of(&e))?;
            response
                .models()
                .await
                .map_err(|_| Failure::Unread("an unreadable answer"))
        })
        .await?;
        let Some(held) = held else { continue };
        if set_of(&held) == set_of(&ours) {
            continue;
        }
        let written = persist("writing the commands", || async {
            let request = http.interaction(application);
            request
                .set_guild_commands(guild, &ours)
                .await
                .map_err(|e| Failure::of(&e))?;
            Ok(())
        })
        .await?;
        if written.is_some() {
            eprintln!("PelBot: the commands of a server were written");
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::{ours, set_of};
    use crate::texts::{BUGS_COMMAND, CODE_COMMAND, GAMES_COMMAND};

    #[test]
    fn what_discord_sends_back_for_our_table_is_no_difference() {
        let held = r#"[{"id":"9","application_id":"2","guild_id":"11","version":"42","type":1,
            "name":"code","name_localizations":null,"description":"What an error code means",
            "description_localizations":{"ru":"CODE"},"default_member_permissions":null,
            "nsfw":false,"options":[{"type":3,"name":"code","name_localizations":null,
            "description":"What an error code means","description_localizations":{"ru":"CODE"},
            "required":true,"max_length":12}]},
           {"id":"8","application_id":"2","guild_id":"11","version":"42","type":1,
            "name":"games","name_localizations":null,"description":"Which games are open right now",
            "description_localizations":{"ru":"GAMES"},"default_member_permissions":null,
            "nsfw":false},
           {"id":"7","application_id":"2","guild_id":"11","version":"42","type":3,
            "name":"Where bugs go","name_localizations":{"ru":"BUGS"},"description":"",
            "description_localizations":null,"default_member_permissions":null,"nsfw":false}]"#
            .replace("CODE", CODE_COMMAND.ru)
            .replace("GAMES", GAMES_COMMAND.ru)
            .replace("BUGS", BUGS_COMMAND.ru);
        let held: Vec<twilight_model::application::command::Command> =
            serde_json::from_str(&held).unwrap();
        assert_eq!(set_of(&held), set_of(&ours()));
    }

    #[test]
    fn any_word_of_it_changed_or_a_command_more_is_a_difference() {
        let same = ours();
        let mut described = ours();
        described[0].description.push('.');
        let mut untranslated = ours();
        untranslated[0].description_localizations = None;
        let mut extra = ours();
        extra.extend(ours());
        extra[3].name = "old".into();
        let mut optional = ours();
        optional[1].options[0].required = None;
        let mut longer = ours();
        longer[1].options[0].max_length = Some(13);
        let mut bare = ours();
        bare[1].options.clear();
        let mut unnamed = ours();
        unnamed[2].name_localizations = None;
        let held = [
            described,
            untranslated,
            extra,
            optional,
            longer,
            bare,
            unnamed,
            Vec::new(),
        ];
        for held in held {
            assert_ne!(set_of(&held), set_of(&same));
        }
    }
}
