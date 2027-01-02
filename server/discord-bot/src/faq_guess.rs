//! A question of the FAQ put in words `questions.tsv` does not know. A table of numbers, learnt
//! from examples, weighs the pieces of the words. It speaks of a question, or of a trouble told
//! where the FAQ answers a trouble, and only when sure.

use crate::faq_question::Topic;

/// Learnt outside the bot: a scale and one number for each answer, then a row for each bucket.
const TABLE: &[u8] = include_bytes!("../faq_guess.bin");
const BUCKETS: usize = 1 << 14;
/// The table's answers in their order; the first is "none of them".
const ANSWERS: [Option<Topic>; 21] = [
    None,
    Some(Topic::Builds),
    Some(Topic::Button),
    Some(Topic::Connect),
    Some(Topic::Custom),
    Some(Topic::Desync),
    Some(Topic::Events),
    Some(Topic::Fps),
    Some(Topic::Install),
    Some(Topic::Mods),
    Some(Topic::MoreSkins),
    Some(Topic::Name),
    Some(Topic::Next),
    Some(Topic::Players),
    Some(Topic::Port),
    Some(Topic::Rules),
    Some(Topic::Skin),
    Some(Topic::Synced),
    Some(Topic::Things),
    Some(Topic::Unseen),
    Some(Topic::Voice),
];
const HEAD: usize = 4 * (1 + ANSWERS.len());
const _: () = assert!(TABLE.len() == HEAD + BUCKETS * ANSWERS.len());

const SURE: f32 = 0.6;
const WORDS_AT_LEAST: usize = 3;
const WORDS_AT_MOST: usize = 30;
const ASKED_WITHIN: usize = 9;

const ASKING: &[&str] = &[
    "how",
    "where",
    "wheres",
    "where's",
    "how's",
    "what",
    "whats",
    "what's",
    "which",
    "when",
    "why",
    "any",
    "anyone",
    "чем",
    "как",
    "где",
    "куда",
    "когда",
    "что",
    "чо",
    "че",
    "какой",
    "какую",
    "какая",
    "какие",
    "почему",
    "сколько",
    "помогите",
    "подскажите",
    "можно",
    "ли",
    "нужно",
    "надо",
];
const ASKING_FIRST: &[&str] = &[
    "does",
    "do",
    "is",
    "are",
    "can",
    "will",
    "should",
    "could",
    "would",
    "did",
    "has",
    "а",
    "есть",
    "будет",
    "кто",
    "может",
];
const TROUBLE: &[&str] = &[
    "no",
    "not",
    "cant",
    "can't",
    "cannot",
    "dont",
    "don't",
    "doesn't",
    "doesnt",
    "isnt",
    "isn't",
    "wont",
    "won't",
    "missing",
    "gone",
    "unable",
    "nothing",
    "нет",
    "не",
    "нету",
    "ничего",
    "пропала",
    "пропал",
    "исчезла",
];

/// The question of the FAQ that `text` most likely asks.
pub fn guess(text: &str) -> Option<Topic> {
    let words = words(text);
    if words.len() > WORDS_AT_MOST {
        return None;
    }
    let (topic, sure) = likeliest(&words)?;
    let asked = || text.split('\n').flat_map(sentences).any(|s| asks(s, topic));
    (sure >= SURE && asked()).then_some(topic)
}

/// Whether the sentence asks, or tells of a trouble where a trouble is what the FAQ answers.
fn asks(sentence: &str, topic: Topic) -> bool {
    let all = words(sentence);
    let said: Vec<&str> = all
        .iter()
        .map(String::as_str)
        .filter(|w| *w != "?")
        .collect();
    let told = matches!(
        topic,
        Topic::Button | Topic::Connect | Topic::Name | Topic::Rules | Topic::Unseen
    );
    said.len() >= WORDS_AT_LEAST
        && (said.len() < all.len()
            || said.iter().take(ASKED_WITHIN).any(|w| ASKING.contains(w))
            || ASKING_FIRST.contains(&said[0])
            || (told && said.iter().any(|w| TROUBLE.contains(w))))
}

/// The most likely question and how likely it is, against all the others and none.
fn likeliest(words: &[String]) -> Option<(Topic, f32)> {
    let number = |at: usize| f32::from_le_bytes([0, 1, 2, 3].map(|i| TABLE[4 * at + i]));
    let buckets = buckets(words);
    let weight = number(0) / (buckets.len().max(1) as f32).sqrt();
    let mut scores: [f32; ANSWERS.len()] = std::array::from_fn(|answer| number(1 + answer));
    for bucket in buckets {
        let row = HEAD + bucket * ANSWERS.len();
        for (score, learnt) in scores.iter_mut().zip(&TABLE[row..]) {
            *score += weight * f32::from(*learnt as i8);
        }
    }
    let most = scores.iter().copied().fold(f32::MIN, f32::max);
    let all: f32 = scores.iter().map(|score| (score - most).exp()).sum();
    let topics = ANSWERS.iter().zip(scores);
    topics
        .filter_map(|(topic, score)| topic.map(|topic| (topic, (score - most).exp() / all)))
        .max_by(|a, b| a.1.total_cmp(&b.1))
}

/// The words, the pairs of them and their pieces of two to five letters, each as a bucket's number.
fn buckets(words: &[String]) -> Vec<usize> {
    let mut found = Vec::new();
    for word in words {
        let framed: Vec<char> = format!("_{word}_").chars().collect();
        for long in 2..=5 {
            found.extend(
                framed
                    .windows(long)
                    .map(|piece| bucket('c', piece.iter().copied())),
            );
        }
        found.push(bucket('w', word.chars()));
    }
    let framed = || {
        let words = words.iter().map(String::as_str);
        std::iter::once("^")
            .chain(words)
            .chain(std::iter::once("$"))
    };
    for (first, second) in framed().zip(framed().skip(1)) {
        found.push(bucket('b', format!("{first} {second}").chars()));
    }
    found.sort_unstable();
    found.dedup();
    found
}

/// FNV-1a over the UTF-8 of the kind and the text.
fn bucket(kind: char, text: impl Iterator<Item = char>) -> usize {
    let mut hash: u32 = 0x811c_9dc5;
    for letter in std::iter::once(kind).chain(text) {
        for byte in letter.encode_utf8(&mut [0; 4]).bytes() {
            hash = (hash ^ u32::from(byte)).wrapping_mul(0x0100_0193);
        }
    }
    (hash ^ (hash >> 15)) as usize % BUCKETS
}

fn sentences(line: &str) -> impl Iterator<Item = &str> {
    let mut before = ' ';
    line.split(move |c: char| {
        let end = c.is_whitespace() && matches!(before, '.' | '!' | '?');
        before = c;
        end
    })
}

/// Words in lower case, with an apostrophe or a dot inside kept; a question mark is one too.
fn words(text: &str) -> Vec<String> {
    let text = text
        .to_lowercase()
        .replace('ё', "е")
        .replace('\u{2019}', "'");
    let mut words = Vec::new();
    let mut word = String::new();
    let mut letters = text.chars().peekable();
    while let Some(c) = letters.next() {
        let inside = !word.is_empty() && matches!(c, '\'' | '.');
        if c.is_alphanumeric()
            || (inside && letters.peek().is_some_and(|next| next.is_alphanumeric()))
        {
            word.push(c);
            continue;
        }
        if !word.is_empty() {
            words.push(std::mem::take(&mut word));
        }
        if c == '?' {
            words.push("?".to_string());
        }
    }
    if !word.is_empty() {
        words.push(word);
    }
    words
}

#[cfg(test)]
mod tests {
    use super::{guess, words, Topic};

    #[test]
    fn a_question_in_words_the_other_table_does_not_know() {
        for (text, topic) in [
            ("how many people cna be in one save?", Topic::Players),
            ("i cant change my name :[", Topic::Name),
            ("это же обновление 0.10 выйдет вообще?", Topic::Next),
            (
                "почему письмо на компе пришло только хосту а мне нет",
                Topic::Desync,
            ),
        ] {
            assert_eq!(guess(text), Some(topic), "{text}");
        }
    }

    #[test]
    fn talk_is_no_question() {
        for text in [
            "",
            "?",
            "voice",
            "items are synced",
            "G is push to talk",
            "if you want, i can make some custom skins",
            "как тебе сказать, это мод не мой?",
        ] {
            assert_eq!(guess(text), None, "{text}");
        }
        let long = format!(
            "how many people cna be in one save? {}",
            "слово ".repeat(30)
        );
        assert_eq!(guess(&long), None, "a story");
    }

    #[test]
    fn words_as_the_table_was_taught_them() {
        let said = words("Don\u{2019}t v0.10?? Ёж_a 'b' end.");
        assert_eq!(said, ["don't", "v0.10", "?", "?", "еж", "a", "b", "end"]);
    }
}
