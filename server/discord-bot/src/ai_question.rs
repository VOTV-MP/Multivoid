//! Whether a message is about AI and this mod: how it is made, which part of its commits is AI's,
//! or any word of slop and vibecoding. The plain "AI" counts beside a word of making or using,
//! because here it is often a creature's: that, and the asker's own use of AI, get silence.

use crate::code_finder::own_words;

/// A question longer than this is part of an argument, not a question to the project.
const MOST_WORDS: usize = 25;

/// Tools that write. A Russian stem stands for its word in every case.
const TOOLS: &[&str] = &["llm", "claude", "chatgpt", "gpt", "copilot", "codex"];
const TOOL_STEMS: &[&str] = &["нейросет", "нейронк", "нейронн", "клод"];

/// This mod and its code.
const MOD: &[&str] = &[
    "mod",
    "multivoid",
    "project",
    "code",
    "мод",
    "мода",
    "моде",
    "моду",
    "модом",
    "код",
    "кода",
    "проект",
    "проекта",
    "проекте",
    "мультивоид",
];

/// The game's creatures, whose AI is talked about here every day.
const CREATURES: &[&str] = &["существ", "существа", "существо", "существам"];
const CREATURE_STEMS: &[&str] = &[
    "npc",
    "kerf",
    "arir",
    "enem",
    "monster",
    "creature",
    "entit",
    "ghost",
    "wisp",
    "deer",
    "drone",
    "pathfind",
    "нпс",
    "нпц",
    "керф",
    "арир",
    "враг",
    "монстр",
    "моб",
    "призрак",
    "дрон",
    "олен",
];
/// Said of the game's own AI, not of how a mod is made.
const GAME_STEMS: &[&str] = &["sync", "host", "behav", "синхр", "хост", "туп", "умн"];
/// Whoever may use an AI to make this mod.
const MAKERS: &[&str] = &[
    "you",
    "guys",
    "they",
    "dev",
    "devs",
    "developers",
    "people",
    "this",
    "вы",
    "ты",
    "они",
];
const MAKER_STEMS: &[&str] = &["разраб"];

/// Mods in general, or the asker's own work.
const ELSEWHERE: &[&str] = &[
    "mods",
    "моды",
    "модов",
    "модах",
    "i",
    "me",
    "my",
    "your",
    "я",
    "мне",
    "меня",
    "мой",
    "моего",
];
/// "I heard this is made by AI" is about this mod again.
const HEARSAY: &[&str] = &[
    "heard",
    "think",
    "thought",
    "guess",
    "bet",
    "wrong",
    "слышал",
    "думал",
    "думаю",
];

const DONE: &[&str] = &[
    "generated",
    "written",
    "wrote",
    "made",
    "coded",
    "built",
    "created",
    "developed",
];
const MAKE: &[&str] = &["make", "write", "code", "build", "create", "develop"];
const USE: &[&str] = &["use", "used", "uses", "using"];
const MADE_STEMS: &[&str] = &[
    "написан",
    "писал",
    "написал",
    "пишет",
    "сделан",
    "сделал",
    "делал",
    "сгенерир",
    "кодил",
    "накодил",
    "созда",
];
const USE_STEMS: &[&str] = &["использ", "юза"];
/// Said after the end of what is meant.
const FILLERS: &[&str] = &[
    "lol", "lmao", "bro", "tho", "though", "right", "then", "да", "что", "ли",
];

const SHARE: &[&str] = &["half", "most", "majority", "percent"];
const SHARE_STEMS: &[&str] = &["половин", "большинств", "процент"];
/// The share stands at most so many words before the commits.
const SHARE_REACH: usize = 4;

/// Whole words, for "slope" and "слопал" are none of them.
const SLOP: &[&str] = &[
    "slop",
    "slops",
    "слоп",
    "слопа",
    "слопу",
    "слопом",
    "слопе",
    "слопы",
    "слопов",
    "слопам",
    "слопами",
    "слопах",
];
const SLOP_STEMS: &[&str] = &[
    "slopware",
    "slopcod",
    "aislop",
    "нейрослоп",
    "слопов",
    "слопкод",
];

/// What somebody wants to hear about.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum About {
    /// How the mod is made.
    Made,
    /// Whether it is vibecoded, and nothing more.
    Vibecoded,
}

pub fn asks(text: &str) -> Option<About> {
    let own: String = own_words(text).into_iter().collect();
    let said: Vec<(Vec<String>, bool)> = sentences(&own)
        .map(|sentence| (words(sentence), sentence.ends_with('?')))
        .collect();
    // Slop anywhere goes before a question beside it.
    let mut all = said.iter().flat_map(|(words, _)| words);
    if all.any(|w| is(w, SLOP, SLOP_STEMS)) {
        return Some(About::Made);
    }
    said.iter().find_map(|(words, question)| {
        let words: Vec<&str> = words.iter().map(String::as_str).collect();
        let has = |whole, stems| words.iter().any(|w| is(w, whole, stems));
        let creature = has(CREATURES, CREATURE_STEMS);
        let elsewhere = has(ELSEWHERE, &[]) && !has(HEARSAY, &[]);
        if vibecoded(&words) {
            let this = asks_about_this(&words, *question);
            return Some(if this { About::Vibecoded } else { About::Made });
        }
        let made = !creature
            && !elsewhere
            && words.len() <= MOST_WORDS
            && (made_with_ai(&words) || by_ai_in_russian(&words) || counts_commits(&words));
        made.then_some(About::Made)
    })
}

/// "Is this vibecoded", where the question mark is often left out. What stands before the question
/// itself, a greeting or an excuse, does not matter.
fn asks_about_this(words: &[&str], question: bool) -> bool {
    let opened = (0..words.len()).map(|at| &words[at..]).find(|asked| {
        matches!(asked, ["is" | "was", "this" | "it" | "the", ..]) && vibecoded(asked)
    });
    let asked = opened.unwrap_or(words);
    let has = |whole, stems| asked.iter().any(|w| is(w, whole, stems));
    (question || opened.is_some())
        && (has(MOD, &[]) || has(&["this", "it", "это"], &[]))
        && !has(ELSEWHERE, &[])
        && !has(CREATURES, CREATURE_STEMS)
}

fn vibecoded(words: &[&str]) -> bool {
    words
        .iter()
        .any(|w| w.starts_with("vibecod") || w.contains("вайбкод"))
        || words
            .windows(2)
            .any(|w| matches!(w[0], "vibe" | "вайб") && is(w[1], &[], &["cod", "код"]))
}

fn made_with_ai(words: &[&str]) -> bool {
    let has = |whole, stems| words.iter().any(|w| is(w, whole, stems));
    let this = words.contains(&"this");
    let of_this = this || has(MOD, &[]);
    let by_makers = of_this || has(MAKERS, MAKER_STEMS);
    let of_game = has(&[], GAME_STEMS);
    let pairs = words.windows(2).enumerate().any(|(at, w)| {
        // "The AI" is one that somebody meets in the game.
        let met = at > 0 && words[at - 1] == "the";
        // "AI-generated", "is AI used here", "an AI mod". Claude Code is a tool's own name.
        let after = ai(w[0])
            && !met
            && (DONE.contains(&w[1])
                || matches!(w[1], "used" | "involved")
                || (matches!(w[1], "mod" | "code") && (this || w != ["claude", "code"])));
        // "AI is used a lot".
        let used = at == 0
            && ai(w[0])
            && matches!(
                words[1..],
                ["is" | "was", "used"]
                    | ["is" | "was", "used", "here"]
                    | ["is" | "was", "used", "a", "lot"]
            );
        // "Did AI make this", "do you use AI", "how much AI is in this mod".
        let before = ai(w[1])
            && match w[0] {
                "did" => words.get(at + 2).is_some_and(|w| MAKE.contains(w)),
                // "How much AI" alone too.
                "much" => (of_this || words == ["how", "much", w[1]]) && !of_game,
                verb => USE.contains(&verb) && by_makers && !of_game,
            };
        after || used || before
    });
    // "Written by AI", "made with the help of Claude", "did you make this with AI".
    let done_by = words.iter().enumerate().any(|(at, w)| {
        let after = &words[at + 1..words.len().min(at + 7)];
        (DONE.contains(w) || *w == "done" || (MAKE.contains(w) && has(MAKERS, MAKER_STEMS)))
            && after.iter().position(|w| ai(w)).is_some_and(|ai| {
                after[..ai]
                    .iter()
                    .any(|w| matches!(*w, "by" | "with" | "using"))
            })
    });
    pairs || done_by || ends_on_ai(words, ai)
}

/// "Is this AI", "the whole mod is AI", "это ИИ?": the AI is the last word and stands right after
/// what it is said of.
fn ends_on_ai(words: &[&str], is_ai: impl Fn(&str) -> bool) -> bool {
    const THIS: &[&str] = &["this", "it", "its", "s", "это"];
    const WHOLE: &[&str] = &[
        "mod",
        "multivoid",
        "project",
        "code",
        "мод",
        "код",
        "мультивоид",
    ];
    let end = words.iter().rposition(|w| !FILLERS.contains(w));
    let Some(end) = end.filter(|&end| end > 0 && is_ai(words[end])) else {
        return false;
    };
    let before = |back: usize| end.checked_sub(back).map_or("", |at| words[at]);
    let (last, second) = (before(1), before(2));
    match last {
        "this" => matches!(second, "is" | "was" | "isnt" | "t" | "made"),
        "is" | "was" => words[..end - 1]
            .iter()
            .any(|w| THIS.contains(w) || is(w, MOD, &[])),
        "all" | "fully" | "entirely" | "from" | "всё" | "все" => {
            THIS.contains(&second) || second == "is" || WHOLE.contains(&second)
        }
        "полностью" | "чисто" | "на" | "от" => {
            THIS.contains(&second) || is(second, MOD, &[])
        }
        _ => THIS.contains(&last) || WHOLE.contains(&last),
    }
}

fn by_ai_in_russian(words: &[&str]) -> bool {
    let has = |whole, stems| words.iter().any(|w| is(w, whole, stems));
    let it = |w: &str| w == "ии" || ai(w) || is(w, &[], TOOL_STEMS);
    let made = |w: &str| is(w, &[], MADE_STEMS);
    let of_game = has(&[], GAME_STEMS);
    // "Кто писал ИИ в моде", "как сделан ИИ" are about the game's own.
    let own = of_game || has(&["кто", "как"], &[]);
    let end = words.iter().rposition(|w| !FILLERS.contains(w));
    let pairs = words.windows(2).enumerate().any(|(at, w)| {
        let last = end == Some(at + 1);
        // "Написан ИИ", "это писал клод".
        let after = made(w[0]) && it(w[1]) && (last || w[1] != "ии");
        // "ИИ писал мод"; but "ИИ сделан плохо" is about the game's.
        let passive = is(w[1], &[], &["написан", "сделан"]);
        let before = it(w[0]) && made(w[1]) && (last || w[0] != "ии" || !passive);
        // "ИИ мод"; "клод код" is a tool's own name.
        let named = matches!(w[1], "мод" | "код") && !w[0].starts_with("клод") && !ai(w[0]);
        (!own && (after || before)) || (!of_game && it(w[0]) && named)
    });
    // "Сделан с помощью ИИ", "мод через нейронку", "делали с ИИ".
    let making = words.iter().any(|w| made(w));
    let with = words.windows(2).any(|w| {
        it(w[1])
            && match w[0] {
                "помощью" | "через" => making || has(MOD, &[]),
                "с" => making && !of_game,
                _ => false,
            }
    });
    // "Используете ли вы ИИ", "вы ИИ юзаете".
    let near = |at: usize| &words[at.saturating_sub(3)..words.len().min(at + 4)];
    let uses = words.iter().enumerate().any(|(at, w)| {
        is(w, &[], USE_STEMS)
            && near(at).iter().any(|w| it(w))
            && (w.ends_with("те") || has(MAKERS, MAKER_STEMS) || has(MOD, &[]))
    });
    pairs || with || (uses && !of_game) || ends_on_ai(words, it)
}

/// "Over half of all commits", at the end of what is said, or a share of them that names AI.
fn counts_commits(words: &[&str]) -> bool {
    let named = words
        .iter()
        .any(|w| ai(w) || *w == "ии" || is(w, &[], TOOL_STEMS));
    words.iter().enumerate().any(|(at, word)| {
        let before = &words[at.saturating_sub(SHARE_REACH)..at];
        let share = |w: &&str| is(w, SHARE, SHARE_STEMS) || (w.ends_with('%') && w.len() > 1);
        let whole = before.last().is_some_and(|w| matches!(*w, "all" | "всех"));
        is(word, &["commits"], &["коммит"])
            && before.iter().any(share)
            && (named || (whole && at + 1 == words.len()))
    })
}

fn ai(word: &str) -> bool {
    word == "ai" || TOOLS.contains(&word)
}

fn is(word: &str, whole: &[&str], stems: &[&str]) -> bool {
    whole.contains(&word) || stems.iter().any(|stem| word.starts_with(stem))
}

/// Cut after an end mark that a blank or the end follows, so that "4.5" stays whole.
fn sentences(text: &str) -> impl Iterator<Item = &str> {
    text.split_inclusive(char::is_whitespace)
        .scan(0, |end, piece| {
            let start = *end;
            *end += piece.len();
            Some((start, *end, piece))
        })
        .filter(|(_, end, piece)| {
            piece.ends_with('\n')
                || piece.trim_end().ends_with(['.', '!', '?'])
                || *end == text.len()
        })
        .scan(0, |from, (_, end, _)| {
            let sentence = text[*from..end].trim();
            *from = end;
            Some(sentence)
        })
}

fn words(sentence: &str) -> Vec<String> {
    let mut words: Vec<String> = sentence
        .to_lowercase()
        .split(|c: char| !(c.is_alphanumeric() || c == '%'))
        .filter(|w| !w.is_empty())
        .map(str::to_string)
        .collect();
    // "This mods code": the apostrophe is often left out.
    for at in 1..words.len() {
        if words[at] == "mods" && words[at - 1] == "this" {
            words[at].pop();
        }
    }
    words
}

#[cfg(test)]
mod tests {
    use super::{asks, About};

    #[test]
    fn a_question_about_how_this_mod_is_made() {
        for text in [
            "how much of this mods code is AI-generated?",
            "How much of this mod's code is AI generated?",
            "how much of the code is AI?",
            "oh. that's over half of all commits.",
            "70% of the commits are Claude lol",
            "is this mod AI?",
            "was this mod made with claude 4.5?",
            "is the mod written with the help of ChatGPT?",
            "they're still using ai?",
            "did Claude write the code?",
            "did you use AI to make this mod?",
            "have you guys used ai for the mod?",
            "этот мод через нейронку сделан?",
            "мод написан ИИ?",
            "мод сделан с помощью ИИ?",
            "вы использовали ИИ для мода?",
            "разрабы использовали ИИ?",
            "сколько кода тут писал клод?",
            "это ИИ мод?",
            "больше половины коммитов от клода",
        ] {
            assert_eq!(asks(text), Some(About::Made), "{text}");
        }
    }

    #[test]
    fn whether_it_is_vibecoded_is_its_own_question() {
        for text in [
            "is this vibecoded",
            "is this vibecoded?",
            "is this mod vibe-coded?",
            "hi all. was the mod vibecoded? looks nice",
            "so is it vibecoded?",
            "yo is this vibecoded",
            "sorry if i missed it, is this vibecoded",
            "это вайб-код мод?",
            "это вайбкод?",
            "мод навайбкодили?",
            "этот мод вайбкод?",
        ] {
            assert_eq!(asks(text), Some(About::Vibecoded), "{text}");
        }
    }

    /// The same question without a word for the mod, as people write it.
    #[test]
    fn made_with_ai_is_told_by_the_words_beside_it() {
        for text in [
            "is this made by ai",
            "is this ai?",
            "its ai bro",
            "this was made by AI",
            "ai generated?",
            "did ai make this",
            "do you guys use AI?",
            "the whole mod is ai",
            "the code is AI",
            "how much ai is in this mod",
            "How much ai",
            "Ai is used a lot",
            "Нейронный мод ?",
            "i heard the mod is AI generated, is that true?",
            "is this mod made with AI or am i wrong?",
            "claude made this",
            "did you make this with AI?",
            "is this done with AI?",
            "мод делали с ИИ?",
            "это ии?",
            "это сделано ии",
            "это писал ии?",
            "сделано с помощью ии?",
            "вы ии используете?",
            "нейронкой делали?",
            "ии мод",
            "весь код мода от клода",
        ] {
            assert_eq!(asks(text), Some(About::Made), "{text}");
        }
    }

    // Most are kept from the server's own talk.
    #[test]
    fn any_word_of_slop_and_vibecoding() {
        for text in [
            "vibecoded slop",
            "vibe-coded slop lol",
            "is this vibecoded slop?",
            "because i wasted my time even installing this russian slop",
            "this mod is vibecoded",
            "vibecoded or not, it is the only one open for download",
            "it's such a shame that this was vibe-coded by an AI",
            "why are so many mods vibecoded now?",
            "are vibecoded mods allowed on this project?",
            "The slop comes from the human imo, not the ai hehe",
            "is this vibecoded? because it looks like slop.",
            "опять эти слопы",
            "нейрослоп",
            "очередной ии слоп",
            "Продвинутые нейрослоперы всё делают на клоде",
            "вайб кодинг деградирует",
            "keep in mind that this is ai generated code",
            "this is an AI mod",
        ] {
            assert_eq!(asks(text), Some(About::Made), "{text}");
        }
        for text in [
            "he fell down the slope",
            "sorry for my sloppy english",
            "кот слопал еду",
        ] {
            assert_eq!(asks(text), None, "{text}");
        }
    }

    #[test]
    fn talk_of_commits_is_left_alone() {
        for text in [
            "There are 100+ commits after b208 which fixes a lot of that",
            "im lowk dumb what does commits mean",
            "the most recent commits fix that crash",
            "most of the new commits are server stuff",
            "wait for the next release, most commits aren't in it yet",
            "half of my commits got lost after the rebase",
            "half of all commits are bug fixes",
            "half the time he commits war crimes",
            "at most 3 commits behind",
            "большинство коммитов уже в релизе",
            "половина последних коммитов это фиксы крашей",
            "а разработка мода идёт? на гитхабе коммитов нет уже почти месяц",
        ] {
            assert_eq!(asks(text), None, "{text}");
        }
    }

    #[test]
    fn a_creatures_ai_is_left_alone() {
        for text in [
            "is the kerfur AI broken in this mod?",
            "does this mod make the kerfur ai smarter?",
            "does this mod make the ai smarter?",
            "can the kerfur AI use doors in this mod?",
            "do the NPCs use AI, or are they scripted?",
            "will the mod make the ariral ai attack both players?",
            "is the ai synced in this mod?",
            "how does the mod sync AI?",
            "is the mod going to sync the AI?",
            "is this mod compatible with custom AI?",
            "does the mod use AI for the ghosts?",
            "this ai is dumb",
            "how good is AI?",
            "does the host control all AI?",
            "did they fix this AI?",
            "how much AI is synced?",
            "how much AI do the kerfurs have?",
            "the AI is used by the kerfurs",
            "this is how AI is used in most projects",
            "AI is used everywhere now",
            "that's too much AI",
            "do the deer use AI?",
            "как сделан ИИ в моде?",
            "мод влияет на ИИ?",
            "ИИ сделан плохо",
            "мод использует ИИ для нпс?",
            "ии тупит в этом моде",
            "i just wish more of the ai were synced",
            "ии керфура в моде делает что хочет?",
            "а ии ариралов в моде писали заново?",
            "кто писал ии в моде?",
        ] {
            assert_eq!(asks(text), None, "{text}");
        }
    }

    #[test]
    fn opinions_and_other_work_are_left_alone() {
        for text in [
            "",
            "?",
            "AI is okay up until a certain point",
            "which version of Claude are you using, if you don't mind me asking?",
            "can I use AI for my mod?",
            "is Claude Code good?",
            "а клод код нормальный?",
            "Claude is telling me that is a bug of the mod",
            "> is this mod vibecoded?\nno idea",
            ">>> look\nis this mod vibecoded?",
            "https://a.b/is-this-mod-ai-generated?",
            "\"it would be closer to reality to say that the starting point or skeleton of the mod was \
             written by claude\" is this not the same as having used ai as a starting point?",
            "у кого круче ии, тот и про",
        ] {
            assert_eq!(asks(text), None, "{text}");
        }
    }
}
