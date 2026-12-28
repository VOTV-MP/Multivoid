//! Everything that goes out to Discord in answer to an event. Each send is a task of its own,
//! so the gateway's loop waits for nothing, and only so many of a kind are under way at once.

use crate::bug_pointer::Answered;
use crate::commands::{self, Pointing};
use crate::games;
use crate::list_source::ListSource;
use crate::rest_error::{once, Failure};
use crate::settings::Picture;
use crate::texts::{self, Lang};
use crate::Fatal;
use hyper::Uri;
use std::sync::Arc;
use std::time::Duration;
use tokio::sync::Semaphore;
use twilight_http::Client;
use twilight_model::application::interaction::Interaction;
use twilight_model::channel::message::{AllowedMentions, MessageFlags};
use twilight_model::http::attachment::Attachment;
use twilight_model::http::interaction::InteractionResponse;
use twilight_model::id::marker::{ChannelMarker, MessageMarker};
use twilight_model::id::Id;

/// Of each kind; past it, what is new is dropped or told the bot is busy.
const AT_ONCE: usize = 16;
/// Discord waits three seconds for an interaction's first answer.
const FIRST_ANSWER_WITHIN: Duration = Duration::from_millis(2500);

pub struct Desk {
    pub http: Client,
    list: ListSource,
    /// The messages already pointed to GitHub.
    answered: Answered,
    /// Answers that take longer than Discord waits: the list, a post.
    work: Arc<Semaphore>,
    /// Answers given at once: a code, "slow down".
    at_once: Arc<Semaphore>,
    /// Replies to messages.
    replies: Arc<Semaphore>,
}

impl Desk {
    pub fn new(http: Client, list: ListSource, answered: Answered) -> Arc<Self> {
        Arc::new(Desk {
            http,
            list,
            answered,
            work: Arc::new(Semaphore::new(AT_ONCE)),
            at_once: Arc::new(Semaphore::new(AT_ONCE)),
            replies: Arc::new(Semaphore::new(AT_ONCE)),
        })
    }

    /// An answer given at once. Past the bound the asker hears nothing: a flood costs no more
    /// than that.
    pub fn say(self: &Arc<Self>, interaction: Interaction, text: String) {
        let Ok(permit) = self.at_once.clone().try_acquire_owned() else {
            return;
        };
        let desk = self.clone();
        tokio::spawn(async move {
            let _permit = permit;
            let response = commands::say(&text);
            desk.first_answer(&interaction, &response).await;
        });
    }

    /// The reply under a message, with a picture where the room allows one.
    pub fn reply_to(
        self: &Arc<Self>,
        room: Id<ChannelMarker>,
        to: Id<MessageMarker>,
        text: String,
        picture: Option<Arc<Picture>>,
    ) {
        let Ok(permit) = self.replies.clone().try_acquire_owned() else {
            return;
        };
        let desk = self.clone();
        tokio::spawn(async move {
            let _permit = permit;
            let mut sent = desk.reply(room, to, &text, picture.as_deref()).await;
            // Discord refuses the whole message where the bot may not attach files.
            if picture.is_some() && sent == Err(Failure::Status(403)) {
                sent = desk.reply(room, to, &text, None).await;
            }
            if let Err(failure) = sent {
                eprintln!("PelBot: answering a message: {failure}");
            }
        });
    }

    /// The list, for the one who asked for it.
    pub fn give_list(self: &Arc<Self>, interaction: Interaction, lang: Lang) {
        let Ok(permit) = self.work.clone().try_acquire_owned() else {
            self.say(interaction, texts::SLOW.get(lang).to_string());
            return;
        };
        let desk = self.clone();
        tokio::spawn(async move {
            let _permit = permit;
            if !desk.think(&interaction).await {
                return;
            }
            let text = list_text(&desk.list, lang).await;
            desk.complete(&interaction, &text).await;
        });
    }

    /// The post under a tapped message, and then whether it went out to the one who tapped.
    pub fn point(self: &Arc<Self>, interaction: Interaction, pointing: Pointing) {
        let Ok(permit) = self.work.clone().try_acquire_owned() else {
            self.answered.forget(pointing.message);
            self.say(interaction, texts::SLOW.get(pointing.lang).to_string());
            return;
        };
        let desk = self.clone();
        tokio::spawn(async move {
            let _permit = permit;
            if !desk.think(&interaction).await {
                desk.answered.forget(pointing.message);
                return;
            }
            let (room, to) = (Id::new(pointing.room), Id::new(pointing.message));
            let told = match desk.reply(room, to, pointing.text, None).await {
                Ok(()) => texts::DONE,
                Err(failure) => {
                    eprintln!("PelBot: answering a message: {failure}");
                    desk.answered.forget(pointing.message);
                    texts::CANNOT_WRITE
                }
            };
            desk.complete(&interaction, told.get(pointing.lang)).await;
        });
    }

    /// A reply under a message. It pings nobody, shows no link preview, and is sent as a plain
    /// message if the one it answers is gone by now.
    async fn reply(
        &self,
        room: Id<ChannelMarker>,
        to: Id<MessageMarker>,
        text: &str,
        picture: Option<&Picture>,
    ) -> Result<(), Failure> {
        let mentions = AllowedMentions::default();
        let files: Vec<Attachment> = picture
            .map(|p| Attachment::from_bytes(p.name.clone(), p.bytes.clone(), 1))
            .into_iter()
            .collect();
        let call = self
            .http
            .create_message(room)
            .content(text)
            .attachments(&files)
            .reply(to)
            .fail_if_not_exists(false)
            .flags(MessageFlags::SUPPRESS_EMBEDS)
            .allowed_mentions(Some(&mentions));
        once(call).await.map(|_| ())
    }

    /// "Thinking" at once, for an answer that takes longer. False when that failed, and then
    /// there is nothing to complete.
    async fn think(&self, interaction: &Interaction) -> bool {
        self.first_answer(interaction, &commands::later()).await
    }

    /// An interaction's first answer. False when it did not go through.
    async fn first_answer(&self, interaction: &Interaction, answer: &InteractionResponse) -> bool {
        let request = self.http.interaction(interaction.application_id);
        let call = once(request.create_response(interaction.id, &interaction.token, answer));
        let sent = tokio::time::timeout(FIRST_ANSWER_WITHIN, call)
            .await
            .unwrap_or(Err(Failure::Unread("no answer in time")));
        if let Err(failure) = &sent {
            eprintln!("PelBot: answering a command: {failure}");
        }
        sent.is_ok()
    }

    /// The text in the place of "thinking".
    async fn complete(&self, interaction: &Interaction, text: &str) {
        let mentions = AllowedMentions::default();
        let request = self.http.interaction(interaction.application_id);
        let call = request
            .update_response(&interaction.token)
            .content(Some(text))
            .allowed_mentions(Some(&mentions))
            .flags(MessageFlags::SUPPRESS_EMBEDS);
        if let Err(failure) = once(call).await {
            eprintln!("PelBot: completing an answer: {failure}");
        }
    }
}

async fn list_text(list: &ListSource, lang: Lang) -> String {
    match list.list().await {
        Some(games) => games::render(&games, lang),
        None => texts::SILENT.get(lang).to_string(),
    }
}

/// The answer `/games` would give, for `--print-list`: `lang` is `ru` or anything else.
pub async fn list_answer(url: Uri, lang: &str) -> Result<String, Fatal> {
    let list = ListSource::new(url, Default::default(), false)
        .ok_or_else(|| Fatal("no TLS client could be built".to_string()))?;
    Ok(list_text(&list, Lang::from_locale(Some(lang))).await)
}
