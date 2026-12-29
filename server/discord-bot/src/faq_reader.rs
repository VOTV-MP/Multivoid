//! Reads the FAQ rooms: once at the start and again when something in them changes. The gateway
//! says when, so nothing is asked by the clock.

use crate::clock::Clock;
use crate::faq_page::{entries, missing, Entry};
use crate::rest_error::{once, persist, Failure, Refused};
use std::collections::HashMap;
use std::time::Duration;
use tokio::sync::mpsc;
use twilight_http::Client;
use twilight_model::id::marker::ChannelMarker;
use twilight_model::id::Id;

/// Discord's most in one page. An FAQ longer than that is not read whole, and the start says so.
const PAGE: u16 = 100;
/// The FAQ is posted message by message: one reading after the last of them.
const SETTLES_IN: Duration = Duration::from_secs(5);

pub type Pages = HashMap<u64, Vec<Entry>>;

/// Reads the rooms at the start and after each word on `changed`; what was read goes to `read`.
pub async fn keep_reading(
    http: &Client,
    rooms: &[u64],
    clock: &Clock,
    mut changed: mpsc::Receiver<()>,
    read: mpsc::Sender<Pages>,
) -> Result<(), Refused> {
    loop {
        let mut pages = Pages::new();
        for room in rooms {
            if let Some((guild, found)) = read_room(http, *room, clock).await? {
                pages.entry(guild).or_default().extend(found);
            }
        }
        for (guild, page) in &pages {
            let lacks = missing(page);
            if !lacks.is_empty() {
                eprintln!(
                    "PelBot: the FAQ of server {guild} lacks: {}",
                    lacks.join("; ")
                );
            }
        }
        if read.send(pages).await.is_err() || changed.recv().await.is_none() {
            return Ok(());
        }
        clock.sleep(SETTLES_IN).await;
        while changed.try_recv().is_ok() {}
    }
}

/// The server a room is in and the answers it holds. `None` when Discord will not show it.
async fn read_room(
    http: &Client,
    room: u64,
    clock: &Clock,
) -> Result<Option<(u64, Vec<Entry>)>, Refused> {
    let id: Id<ChannelMarker> = Id::new(room);
    let unread = |_| Failure::Unread("an answer that could not be read");
    let read = persist("reading the FAQ", clock, || async {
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
    let found = messages.iter().flat_map(|message| {
        let link = format!("https://discord.com/channels/{guild}/{room}/{}", message.id);
        entries(&message.content, &link)
    });
    Ok(Some((guild.get(), found.collect())))
}
