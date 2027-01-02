//! The FAQ as the bot reads it: where the answer to each question stands in the server's own FAQ
//! rooms, and its first line. The bot has no answers of its own, so what is changed in the room
//! is changed in its replies.

use crate::faq_question::Topic;
use crate::texts::Lang;

/// The heading an answer stands under, by its beginning, in each language. The FAQ's text and
/// this list are changed together.
const HEADINGS: &[(Topic, &str, &str)] = &[
    (
        Topic::Builds,
        "Which build should I play",
        "На какой сборке играть",
    ),
    (
        Topic::Button,
        "There is no Join a game button",
        "Нет кнопки «Присоединиться к игре»",
    ),
    (Topic::Connect, "I can't connect", "Не могу подключиться"),
    (
        Topic::Custom,
        "Do custom posters, music and videos work",
        "Работают свои плакаты, музыка и видео",
    ),
    (
        Topic::Desync,
        "My friend and I see different things",
        "Мы с другом видим разное",
    ),
    (
        Topic::Events,
        "Why do so few events happen",
        "Почему в коопе мало событий",
    ),
    (Topic::Fps, "My FPS is low", "Низкий ФПС"),
    (Topic::Install, "How to install", "Как установить"),
    (
        Topic::Mods,
        "Does it work with other mods",
        "Работает с другими модами",
    ),
    (
        Topic::MoreSkins,
        "Where do I get more skins",
        "Где взять другие скины",
    ),
    (Topic::Name, "How do I change my name", "Как сменить имя"),
    (
        Topic::Next,
        "When is the next build",
        "Когда следующая сборка",
    ),
    (
        Topic::Players,
        "How many people can play",
        "Сколько человек может играть",
    ),
    (
        Topic::Port,
        "Do I need to open a port",
        "Нужно ли открывать порт",
    ),
    (
        Topic::Rules,
        "I changed the game rules and nothing happened",
        "Поменял правила игры, и ничего не изменилось",
    ),
    (Topic::Skin, "How do I change my skin", "Как сменить скин"),
    (Topic::Synced, "What works", "Что работает"),
    (
        Topic::Things,
        "Do I keep my things when I leave",
        "Вещи сохранятся, если я выйду",
    ),
    (
        Topic::Unseen,
        "Why don't others see my skin",
        "Почему другие не видят мой скин",
    ),
    (Topic::Voice, "Is there voice chat", "Есть голосовой чат"),
];

/// Two answers with their links stay within the 2000 characters of a message.
const HEADING_AT_MOST: usize = 100;
const LINE_AT_MOST: usize = 600;

/// One answer of the FAQ.
#[derive(Clone, Debug, PartialEq)]
pub struct Entry {
    pub topic: Topic,
    pub lang: Lang,
    pub heading: String,
    pub first_line: String,
    pub link: String,
}

/// The answers in one message of an FAQ room.
pub fn entries(text: &str, link: &str) -> Vec<Entry> {
    let mut lines = text.lines().map(str::trim).peekable();
    let mut found = Vec::new();
    while let Some(line) = lines.next() {
        let heading = line.trim_start_matches('#');
        if heading.len() == line.len() || !heading.starts_with(' ') {
            continue;
        }
        let heading = heading.trim();
        while lines.next_if(|line| line.is_empty()).is_some() {}
        // A heading right after a heading names a part of the page, not an answer.
        let Some(first_line) = lines.peek().filter(|line| !line.starts_with('#')) else {
            continue;
        };
        let named = HEADINGS.iter().find_map(|(topic, en, ru)| {
            let lang = [(Lang::En, en), (Lang::Ru, ru)]
                .into_iter()
                .find(|(_, name)| heading.starts_with(**name));
            lang.map(|(lang, _)| (*topic, lang))
        });
        if let Some((topic, lang)) = named {
            found.push(Entry {
                topic,
                lang,
                heading: cut(heading, HEADING_AT_MOST),
                first_line: cut(first_line, LINE_AT_MOST),
                link: link.to_string(),
            });
        }
    }
    found
}

fn cut(text: &str, at_most: usize) -> String {
    if text.chars().count() <= at_most {
        return text.to_string();
    }
    let kept: String = text.chars().take(at_most - 1).collect();
    kept + "\u{2026}"
}

/// The questions `entries` do not answer, by the heading that is looked for: in the languages
/// the room is written in, or in all of them when it has no answer at all.
pub fn missing(entries: &[Entry]) -> Vec<&'static str> {
    let written = |lang| entries.is_empty() || entries.iter().any(|e| e.lang == lang);
    let stands = |topic, lang| entries.iter().any(|e| e.topic == topic && e.lang == lang);
    let both = HEADINGS
        .iter()
        .flat_map(|(topic, en, ru)| [(*topic, Lang::En, *en), (*topic, Lang::Ru, *ru)]);
    both.filter(|(topic, lang, _)| written(*lang) && !stands(*topic, *lang))
        .map(|(_, _, heading)| heading)
        .collect()
}

#[cfg(test)]
mod tests {
    use super::{entries, missing, HEADINGS};
    use crate::faq_question::Topic;
    use crate::texts::Lang;

    #[test]
    fn an_answer_is_its_heading_and_first_line() {
        let page = "# Skins and other mods\n### How do I change my skin?\n\nOpen Skins.\nMore.\n\
                    ### Something else\nNot known.\n### Как сменить скин?\nОткройте «Скины».";
        let found = entries(page, "https://x/1");
        let said: Vec<_> = found
            .iter()
            .map(|e| (e.topic, e.lang, e.heading.as_str(), e.first_line.as_str()))
            .collect();
        assert_eq!(
            said,
            [
                (
                    Topic::Skin,
                    Lang::En,
                    "How do I change my skin?",
                    "Open Skins."
                ),
                (
                    Topic::Skin,
                    Lang::Ru,
                    "Как сменить скин?",
                    "Откройте «Скины»."
                ),
            ]
        );
        assert_eq!(found[0].link, "https://x/1");
    }

    #[test]
    fn a_heading_with_nothing_under_it_is_no_answer() {
        for page in [
            "# How to install",
            "# How to install\n### I can't connect",
            "How to install\nx",
            "- [How to install](https://x)",
            "",
        ] {
            assert!(entries(page, "l").is_empty(), "{page}");
        }
    }

    #[test]
    fn what_the_faq_lacks_is_named() {
        let found = entries("# What works in b421\nMost of it.", "l");
        let missing = missing(&found);
        assert_eq!(missing.len(), HEADINGS.len() - 1);
        assert!(!missing.contains(&"What works") && !missing.contains(&"Что работает"));
        assert_eq!(super::missing(&[]).len(), HEADINGS.len() * 2);
    }

    #[test]
    fn a_long_line_is_cut() {
        let page = format!("# How to install\n{}", "\u{44f}".repeat(700));
        let line = &entries(&page, "l")[0].first_line;
        assert_eq!(line.chars().count(), 600);
        assert!(line.ends_with('\u{2026}'));
    }
}
