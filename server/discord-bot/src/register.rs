//! The commands as Discord holds them for each server, written only when they differ from the
//! bot's table. A command of a server is used in that server only.

use crate::commands::COMMANDS;
use crate::rest_error::{persist, Failure};
use std::collections::{BTreeMap, HashMap};
use twilight_http::Client;
use twilight_model::application::command::{Command, CommandType};
use twilight_model::id::marker::GuildMarker;
use twilight_model::id::Id;

/// The table as Discord's records.
fn ours() -> Vec<Command> {
    COMMANDS
        .iter()
        .map(|command| {
            #[allow(deprecated)]
            Command {
                application_id: None,
                contexts: None,
                default_member_permissions: None,
                description: command.description.en.to_string(),
                description_localizations: Some(HashMap::from([(
                    "ru".to_string(),
                    command.description.ru.to_string(),
                )])),
                dm_permission: None,
                guild_id: None,
                id: None,
                integration_types: None,
                kind: CommandType::ChatInput,
                name: command.name.to_string(),
                name_localizations: None,
                nsfw: None,
                options: Vec::new(),
                version: Id::new(1),
            }
        })
        .collect()
}

/// What of a command the bot sets. Discord's ids and versions are its own.
type Set<'a> = (
    &'a str,
    u8,
    &'a str,
    BTreeMap<&'a str, &'a str>,
    BTreeMap<&'a str, &'a str>,
    usize,
);

fn set_of(commands: &[Command]) -> Vec<Set<'_>> {
    fn words(map: &Option<HashMap<String, String>>) -> BTreeMap<&str, &str> {
        map.iter()
            .flatten()
            .map(|(k, v)| (k.as_str(), v.as_str()))
            .collect()
    }
    let mut set: Vec<Set> = commands
        .iter()
        .map(|c| {
            (
                c.name.as_str(),
                u8::from(c.kind),
                c.description.as_str(),
                words(&c.name_localizations),
                words(&c.description_localizations),
                c.options.len(),
            )
        })
        .collect();
    set.sort();
    set
}

/// Bring every server's commands to the table.
pub async fn register(http: &Client, guilds: &[Id<GuildMarker>]) {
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
    .await;
    let Some(application) = application else {
        return;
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
        .await;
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
        .await;
        if written.is_some() {
            eprintln!("PelBot: the commands of a server were written");
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{ours, set_of};

    #[test]
    fn what_discord_sends_back_for_our_table_is_no_difference() {
        let held = r#"[{"id":"9","application_id":"2","guild_id":"11","version":"42","type":1,
            "name":"games","name_localizations":null,"description":"Which games are open right now",
            "description_localizations":{"ru":"RU"},"default_member_permissions":null,"nsfw":false}]"#
            .replace("RU", crate::texts::GAMES_COMMAND.ru);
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
        extra[1].name = "old".into();
        for held in [described, untranslated, extra, Vec::new()] {
            assert_ne!(set_of(&held), set_of(&same));
        }
    }
}
