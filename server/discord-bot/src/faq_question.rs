//! Which questions of the FAQ somebody asks, by the words alone. The rules are in
//! `questions.tsv`; what they do not know is left to `faq_guess`. Nobody asked the bot, so a doubt
//! ends in silence.

use crate::faq_guess::guess;
use std::collections::HashMap;

/// A question the FAQ answers.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Topic {
    Builds,
    Button,
    Connect,
    Custom,
    Desync,
    Events,
    Fps,
    Install,
    Mods,
    MoreSkins,
    Name,
    Next,
    Players,
    Port,
    Rules,
    Skin,
    Synced,
    Things,
    Unseen,
    Voice,
}

impl Topic {
    fn named(name: &str) -> Option<Topic> {
        Some(match name {
            "Builds" => Topic::Builds,
            "Button" => Topic::Button,
            "Connect" => Topic::Connect,
            "Custom" => Topic::Custom,
            "Desync" => Topic::Desync,
            "Events" => Topic::Events,
            "Fps" => Topic::Fps,
            "Install" => Topic::Install,
            "Mods" => Topic::Mods,
            "MoreSkins" => Topic::MoreSkins,
            "Name" => Topic::Name,
            "Next" => Topic::Next,
            "Players" => Topic::Players,
            "Port" => Topic::Port,
            "Rules" => Topic::Rules,
            "Skin" => Topic::Skin,
            "Synced" => Topic::Synced,
            "Things" => Topic::Things,
            "Unseen" => Topic::Unseen,
            "Voice" => Topic::Voice,
            _ => return None,
        })
    }
}

/// Words in a row; a `*` ends the beginning of a word.
type Phrase = Vec<String>;
type Group = Vec<Phrase>;

struct Rule {
    topic: Topic,
    all: Vec<Group>,
    not: Group,
}

pub struct Questions {
    rules: Vec<Rule>,
    asked: Group,
    elsewhere: Group,
    programs: Group,
}

/// A longer message is a story or an answer, not a question.
const MESSAGE_AT_MOST: usize = 90;
/// The mark of its end is counted too.
const SENTENCE_AT_MOST: usize = 41;
const ASKED_WITHIN: usize = 9;

impl Questions {
    /// The table the bot was built with. `None` when a line of it is not a rule.
    pub fn built_in() -> Option<Self> {
        Self::parse(include_str!("../questions.tsv"))
    }

    fn parse(table: &str) -> Option<Self> {
        let mut shared: HashMap<&str, Group> = HashMap::new();
        let mut rules = Vec::new();
        for line in table.lines().filter(|l| !l.starts_with('#')) {
            let (name, groups) = line.split_once('\t')?;
            if name.starts_with('@') {
                let group = group(groups, &shared)?;
                shared.insert(name, group);
                continue;
            }
            let (all, not) = match groups.split_once("\tnot\t") {
                Some((all, not)) => (all, group(not, &shared)?),
                None => (groups, Group::new()),
            };
            let all = all.split('\t').map(|words| group(words, &shared));
            rules.push(Rule {
                topic: Topic::named(name)?,
                all: all.collect::<Option<_>>()?,
                not,
            });
        }
        Some(Questions {
            rules,
            asked: shared.remove("@asked")?,
            elsewhere: shared.remove("@elsewhere")?,
            programs: shared.remove("@programs")?,
        })
    }

    /// The questions of the FAQ asked in `text`, each once, in the order they were asked.
    pub fn asked_in(&self, text: &str) -> Vec<Topic> {
        let sentences = sentences(text);
        let mut asked = Vec::new();
        let words: usize = sentences.iter().map(Vec::len).sum();
        if text.contains("```") || words > MESSAGE_AT_MOST {
            return asked;
        }
        let mut ruled_out = Vec::new();
        for sentence in &sentences {
            if sentence.len() > SENTENCE_AT_MOST || has_one(sentence, &self.elsewhere) {
                continue;
            }
            let start = &sentence[..sentence.len().min(ASKED_WITHIN)];
            let question = sentence.iter().any(|w| w == "?") || has_one(start, &self.asked);
            for rule in &self.rules {
                // Told as a trouble, not asked: the button is not there, nobody can join, the radars
                // differ, nobody sees the skin.
                let told = matches!(
                    rule.topic,
                    Topic::Button
                        | Topic::Connect
                        | Topic::Desync
                        | Topic::Events
                        | Topic::Fps
                        | Topic::Unseen
                );
                if !(question || told) || !rule.all.iter().all(|group| has_one(sentence, group)) {
                    continue;
                }
                if has_one(sentence, &rule.not) {
                    ruled_out.push(rule.topic);
                } else if !asked.contains(&rule.topic) {
                    asked.push(rule.topic);
                }
            }
        }
        if asked.is_empty() && !self.names_another(&sentences) {
            asked.extend(guess(text).filter(|topic| !ruled_out.contains(topic)));
        }
        asked
    }

    fn names_another(&self, sentences: &[Vec<String>]) -> bool {
        let groups = [&self.elsewhere, &self.programs];
        let mut each = sentences
            .iter()
            .flat_map(|s| groups.map(|group| (s, group)));
        each.any(|(sentence, group)| has_one(sentence, group))
    }
}

/// The words between ` | `, with the shared groups taken in.
fn group(words: &str, shared: &HashMap<&str, Group>) -> Option<Group> {
    let mut group = Group::new();
    for phrase in words.split(" | ") {
        if phrase.starts_with('@') {
            group.extend(shared.get(phrase)?.iter().cloned());
        } else if phrase.trim() != phrase
            || phrase.is_empty()
            || phrase.contains(['|', '\t'])
            || phrase == "not"
        {
            return None;
        } else {
            group.push(phrase.split(' ').map(str::to_string).collect());
        }
    }
    Some(group)
}

fn has_one(sentence: &[String], group: &Group) -> bool {
    group.iter().any(|phrase| has(sentence, phrase))
}

/// Whether the phrase stands in the sentence.
fn has(sentence: &[String], phrase: &Phrase) -> bool {
    let same = |(said, word): (&String, &String)| match word.strip_suffix('*') {
        Some(beginning) => said.starts_with(beginning),
        None => said == word,
    };
    sentence
        .windows(phrase.len())
        .any(|said| said.iter().zip(phrase).all(same))
}

/// The sentences of `text` as words, the end of each a word of its own: `?` or `.`.
fn sentences(text: &str) -> Vec<Vec<String>> {
    let text = text
        .to_lowercase()
        .replace('\u{451}', "\u{435}")
        .replace('\u{2019}', "'");
    let mut sentences = vec![Vec::new()];
    for line in text.lines() {
        for piece in line.split_whitespace() {
            let word = piece.trim_matches(|c: char| !c.is_alphanumeric() && c != '.');
            let word = word.trim_end_matches('.');
            let parts = word.split(|c: char| !c.is_alphanumeric() && !"'.-".contains(c));
            let sentence = sentences.last_mut().expect("never empty");
            sentence.extend(parts.filter(|p| !p.is_empty()).map(str::to_string));
            if piece.contains('?') {
                sentence.push("?".to_string());
            }
            if piece.ends_with(['.', '!', '?']) {
                sentences.push(Vec::new());
            }
        }
        sentences.push(Vec::new());
    }
    sentences.retain(|sentence| !sentence.is_empty());
    for sentence in &mut sentences {
        if sentence.last().is_some_and(|word| word != "?") {
            sentence.push(".".to_string());
        }
    }
    sentences
}

#[cfg(test)]
mod tests {
    use super::{Questions, Topic};

    fn asks(text: &str) -> Vec<Topic> {
        Questions::built_in().unwrap().asked_in(text)
    }

    #[test]
    fn a_question_in_the_words_people_use() {
        for (text, topic) in [
            ("chat how to change skin in Multivoid?", Topic::Skin),
            ("а как модельку сменить", Topic::Skin),
            ("how do you convert a .mdl into a skin", Topic::MoreSkins),
            ("hey do yall know how to use the voice chat?", Topic::Voice),
            ("как войс врубить?", Topic::Voice),
            (
                "how do i change the world settings for multiplayer",
                Topic::Rules,
            ),
            ("how do i change my username", Topic::Name),
            ("i dont have the multiplayer button", Topic::Button),
            ("how do i install this mod", Topic::Install),
            ("how to install", Topic::Install),
            ("А где гайд на установку я тупой", Topic::Install),
            ("Как скин надеть?", Topic::Skin),
            ("Где скины надевать как надеть", Topic::Skin),
            ("скины где?", Topic::Skin),
            ("Сколькл человек играть ?", Topic::Players),
            ("На какую кнопку говорить?", Topic::Voice),
            ("is the voice chat only push to talk?", Topic::Voice),
            ("wait is krampus synced?", Topic::Synced),
            ("чо по синхронизации у мода", Topic::Synced),
            ("wait do posters transfer", Topic::Custom),
            ("Why is the world settings not saving??", Topic::Rules),
            (
                "че делать если мы с другом не можем зайти к друг другу",
                Topic::Connect,
            ),
            ("Do custom posters work for other players/", Topic::Custom),
            (
                "how to fix an issue where only the host can see the entities?",
                Topic::Desync,
            ),
            ("почему на радаре разное количество точек", Topic::Desync),
            ("как пофиксить рассинхрон?", Topic::Desync),
            ("энтити поломаны", Topic::Desync),
            ("something is not syncing", Topic::Desync),
            ("is multivoid compatible with other mods?", Topic::Mods),
            ("what is the player limit for the mod btw", Topic::Players),
            ("what port do I have to use", Topic::Port),
            ("разраб, когда обнова?", Topic::Next),
            ("на 0.10 уже работает мультиплеер?", Topic::Next),
            (
                "whats the difference between multivoid and wotv",
                Topic::Builds,
            ),
            (
                "Where can I download the experimental version?",
                Topic::Builds,
            ),
            ("чем отличается форк гезры", Topic::Builds),
            ("do events properly sync now?", Topic::Synced),
            ("сохраняются ли вещи после выхода?", Topic::Things),
            ("why cant i connect to my friend", Topic::Connect),
            ("почему я к другу зайти не могу", Topic::Connect),
            ("How does one get access to experimental?", Topic::Builds),
            (
                "is there any way to make building available for everyone",
                Topic::Synced,
            ),
            ("а ассеты в моде работают?", Topic::Custom),
            ("why can't guests break the crates?", Topic::Desync),
            ("14 in game days and almost nothing occured", Topic::Events),
            ("nothing happens when i play with my friends", Topic::Events),
            ("в коопе мало ивентов", Topic::Events),
            ("у кого фпс скачет?", Topic::Fps),
            ("the mod keeps freezing in co-op", Topic::Fps),
            (
                "anyone having trouble getting to see guest player skins?",
                Topic::Unseen,
            ),
            (
                "почему кастом скины отображаются только у хоста?",
                Topic::Unseen,
            ),
            ("my friends don't see my skin", Topic::Unseen),
        ] {
            assert_eq!(asks(text), [topic], "{text}");
        }
    }

    #[test]
    fn two_questions_in_their_order_and_each_once() {
        let text = "how do you change names? and how do i change my skin? how change skin";
        assert_eq!(asks(text), [Topic::Name, Topic::Skin]);
    }

    #[test]
    fn talk_with_the_same_words_is_no_question() {
        for text in [
            "",
            "nice skin",
            // The guess alone would answer these.
            "how do i change my skin in terraria",
            "как поменять ник в discord-сервере?",
            "how many players are online tonight?",
            "кто нибудь знает как в кс сменить скин",
            "how to install radmin",
            "рассинхрон пофиксили в новой сборке, круто",
            "i fixed the desync with the radar yesterday",
            "what are the dots on the radar?",
            "the radar is syncing perfectly",
            "events don't sync yet, it's planned",
            "nothing is out of sync for me",
            "что-то клавиатура сломалась",
            "как тебе сказать, это мод не мой?",
            "можно сказать какой у тебя билд?",
            "у меня столько слотов, что делать?",
            "помогите шкаф поставить.",
            "как антенну установить?",
            "как говорить по английски?",
            "is there up to 8 gb of ram needed?",
            "сколько людей можно забанить?",
            "is your sleep schedule synced?",
            "the poster synced fine",
            "you can change the skin in the menu",
            "i love that the host can see my skin now",
            "my fps is fine now with the mod",
            "what fps do you get?",
            "what event was that?",
            "when i press f1 in multiplayer nothing happens",
            "voice chat is too quiet",
            "G is push to talk",
            "i put the experimental build on github",
            "which build are you on?",
            "my friend cant join my terraria world",
            "people keep asking when 0.10 lol",
            "i cant connect the drive to the reel",
            "новая версия гезры ломает вещи",
            "```\nhow do i install this mod\n```",
        ] {
            assert_eq!(asks(text), [], "{text}");
        }
        let story = format!("how do i change my skin? {}", "word ".repeat(100));
        assert_eq!(asks(&story), [], "a long message");
    }

    #[test]
    fn a_line_that_is_not_a_rule_breaks_the_table() {
        let shared = "@asked\thow\n@elsewhere\tx\n@programs\tx\n";
        for bad in [
            "Nothing\thow",
            "Skin",
            "Skin\t",
            "Skin\t@nobody",
            "Skin\thow\tnot",
            "Skin\thow |  | where",
            "Skin\thow |",
            "Skin\thow|where",
            "Skin\thow\tnot\ta\tb",
        ] {
            assert!(
                Questions::parse(&format!("{shared}{bad}")).is_none(),
                "{bad}"
            );
        }
        assert!(Questions::parse("Skin\thow").is_none(), "no shared groups");
        assert!(Questions::parse(&format!("{shared}Skin\t@asked | where\tnot\ta b*")).is_some());
    }
}
