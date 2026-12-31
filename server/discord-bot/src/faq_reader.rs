//! Reads the FAQ rooms when the gateway connects and again when something in them changes. The
//! gateway says when, so nothing is asked by the clock.

use crate::clock::Clock;
use crate::faq_page::{entries, missing, Entry};
use crate::rest_error::{once, persist, Failure, Refused};
use std::time::Duration;
use tokio::sync::mpsc;
use twilight_http::Client;
use twilight_model::id::marker::ChannelMarker;
use twilight_model::id::Id;

/// Discord's most in one page. An FAQ longer than that is not read whole, and the start says so.
const PAGE: u16 = 100;
/// The FAQ is posted message by message: a change is read this long after it, with what followed.
const SETTLES_IN: Duration = Duration::from_secs(5);

/// One FAQ room as read.
pub struct Page {
    pub room: u64,
    pub guild: u64,
    pub entries: Vec<Entry>,
}

/// Reads the rooms after each word on `changed`; each one read goes to `read`. Of a room that
/// Discord will not show nothing goes there, so what was read of it before stands.
pub async fn keep_reading(
    http: &Client,
    rooms: &[u64],
    clock: &Clock,
    mut changed: mpsc::Receiver<()>,
    read: mpsc::Sender<Page>,
) -> Result<(), Refused> {
    while changed.recv().await.is_some() {
        clock.sleep(SETTLES_IN).await;
        while changed.try_recv().is_ok() {}
        for room in rooms {
            let Some(page) = read_room(http, *room, clock).await? else {
                continue;
            };
            let lacks = missing(&page.entries);
            if !lacks.is_empty() {
                eprintln!("PelBot: FAQ room {room} lacks: {}", lacks.join("; "));
            }
            if read.send(page).await.is_err() {
                return Ok(());
            }
        }
    }
    Ok(())
}

/// A room's answers. `None` when Discord will not show it.
async fn read_room(http: &Client, room: u64, clock: &Clock) -> Result<Option<Page>, Refused> {
    let id: Id<ChannelMarker> = Id::new(room);
    let unread = |_| Failure::Unread("an answer that could not be read");
    let read = persist(&format!("reading FAQ room {room}"), clock, || async {
        let channel = once(http.channel(id))
            .await?
            .model()
            .await
            .map_err(unread)?;
        let messages = once(http.channel_messages(id).limit(PAGE)).await?;
        Ok((channel, messages.models().await.map_err(unread)?))
    })
    .await?;
    let Some((channel, messages)) = read else {
        return Ok(None);
    };
    let Some(guild) = channel.guild_id else {
        eprintln!("PelBot: FAQ room {room} is in no server");
        return Ok(None);
    };
    if messages.len() == usize::from(PAGE) {
        eprintln!("PelBot: FAQ room {room} may hold more than was read");
    }
    // Discord lists the newest first; of two answers under one heading the older is the FAQ's.
    let found = messages.iter().rev().flat_map(|message| {
        let link = format!("https://discord.com/channels/{guild}/{room}/{}", message.id);
        entries(&message.content, &link)
    });
    Ok(Some(Page {
        room,
        guild: guild.get(),
        entries: found.collect(),
    }))
}
