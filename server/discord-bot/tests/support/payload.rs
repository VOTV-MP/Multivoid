//! Events in the shapes Discord publishes, with invented ids and names.

use serde_json::{json, Value};
use twilight_model::guild::Permissions;
use twilight_model::util::Timestamp;

pub const HOME: u64 = 11;

fn user(id: u64) -> Value {
    json!({"id": id.to_string(), "username": "u", "discriminator": "0", "avatar": null})
}

fn member(roles: &[u64]) -> Value {
    let roles: Vec<String> = roles.iter().map(u64::to_string).collect();
    json!({"roles": roles, "joined_at": null, "deaf": false, "mute": false, "flags": 0})
}

/// A person's plain message in the home server.
pub fn message(id: u64, room: u64, author: u64, content: &str) -> Value {
    let epoch = Timestamp::from_secs(0).unwrap().iso_8601().to_string();
    json!({"id": id.to_string(), "channel_id": room.to_string(), "guild_id": HOME.to_string(),
           "type": 0, "content": content, "author": user(author), "member": member(&[]),
           "attachments": [], "embeds": [], "mentions": [], "mention_roles": [],
           "mention_everyone": false, "pinned": false, "tts": false,
           "timestamp": epoch, "edited_timestamp": null})
}

/// The same message, sent as a reply to somebody.
pub fn as_a_reply(mut message: Value) -> Value {
    message["type"] = json!(19);
    message
}

pub fn by_bot(mut message: Value) -> Value {
    message["author"]["bot"] = json!(true);
    message
}

pub fn by_webhook(message: Value, webhook: u64) -> Value {
    let mut message = by_bot(message);
    message["webhook_id"] = json!(webhook.to_string());
    message
}

pub fn holding(mut message: Value, role: u64) -> Value {
    message["member"] = member(&[role]);
    message
}

pub fn elsewhere(mut message: Value, guild: u64) -> Value {
    message["guild_id"] = json!(guild.to_string());
    message
}

fn interaction(id: u64, person: u64, locale: &str, data: Value) -> Value {
    let writes = Permissions::SEND_MESSAGES.bits().to_string();
    let mut member = member(&[]);
    member["user"] = user(person);
    member["permissions"] = json!(writes);
    json!({"id": id.to_string(), "application_id": "2", "type": 2,
           "token": format!("token-{id}"), "version": 1, "attachment_size_limit": 1,
           "authorizing_integration_owners": {}, "entitlements": [],
           "guild_id": HOME.to_string(), "channel": {"id": "20", "type": 0},
           "locale": locale, "member": member, "data": data})
}

/// `/name`, with what was typed for it.
pub fn slash(id: u64, person: u64, locale: &str, name: &str, typed: Option<&str>) -> Value {
    let options: Vec<Value> = typed
        .map(|text| json!({"name": name, "type": 3, "value": text}))
        .into_iter()
        .collect();
    let data = json!({"id": "3", "name": name, "type": 1, "options": options});
    interaction(id, person, locale, data)
}

/// "Where bugs go" on a message.
pub fn tap(id: u64, person: u64, locale: &str, message: Value) -> Value {
    let target = message["id"].clone();
    let key = target.as_str().unwrap_or_default().to_string();
    let data = json!({"id": "3", "name": "Where bugs go", "type": 3, "target_id": target,
                      "resolved": {"messages": {key: message}}});
    interaction(id, person, locale, data)
}

/// The same tap by one who may not write where the message is.
pub fn without_the_right(mut interaction: Value) -> Value {
    interaction["member"]["permissions"] = json!("0");
    interaction
}

/// The same tap on a message in a thread that was locked.
pub fn in_a_locked_thread(mut interaction: Value) -> Value {
    let epoch = Timestamp::from_secs(0).unwrap().iso_8601().to_string();
    let may = Permissions::SEND_MESSAGES_IN_THREADS.bits().to_string();
    interaction["member"]["permissions"] = json!(may);
    interaction["channel"] = json!({"id": "25", "type": 11, "thread_metadata": {
        "archived": false, "locked": true, "auto_archive_duration": 60,
        "archive_timestamp": epoch}});
    interaction
}
