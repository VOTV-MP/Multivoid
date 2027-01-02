//! Every word the bot says to a person, English and Russian side by side, so that neither half
//! can be written without the other. `{n}`, `{games}` and `{people}` are filled in where the
//! text is used.

/// The language of one answer.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Lang {
    En,
    Ru,
}

impl Lang {
    /// Discord sends the asker's own language with a command: `ru` is Russian, anything else,
    /// or nothing, is English.
    pub fn from_locale(locale: Option<&str>) -> Lang {
        match locale {
            Some("ru") => Lang::Ru,
            _ => Lang::En,
        }
    }

    /// The language of a message, which comes with no locale: any Russian letter makes it
    /// Russian; with no letter at all the room's own language stands.
    pub fn of_words(words: &str, russian_room: bool) -> Lang {
        let cyrillic = |c| ('\u{400}'..='\u{4ff}').contains(&c);
        let wordless = !words.chars().any(char::is_alphabetic);
        if words.chars().any(cyrillic) || (wordless && russian_room) {
            Lang::Ru
        } else {
            Lang::En
        }
    }
}

/// One text in both languages.
pub struct Pair {
    pub en: &'static str,
    pub ru: &'static str,
}

impl Pair {
    pub fn get(&self, lang: Lang) -> &'static str {
        match lang {
            Lang::En => self.en,
            Lang::Ru => self.ru,
        }
    }
}

macro_rules! texts {
    ($($name:ident: $en:literal, $ru:literal;)+) => {
        $(pub const $name: Pair = Pair { en: $en, ru: $ru };)+
        /// Every pair above, for the test that refuses an empty half.
        #[cfg(test)]
        const ALL: &[(&str, &Pair)] = &[$((stringify!($name), &$name)),+];
    };
}

texts! {
    GAMES_COMMAND: "Which games are open right now", "Какие игры сейчас открыты";
    HEAD: "**{games} open, {people} playing.**", "**Открыто игр: {games}. Играют: {people}.**";
    // The counted words of HEAD. Russian is worded so that no word changes with the number.
    ONE_GAME: "{n} game", "{n}";
    MANY_GAMES: "{n} games", "{n}";
    ONE_PERSON: "{n} person", "{n}";
    MANY_PEOPLE: "{n} people", "{n}";
    ROW_FULL: ", full", ", мест нет";
    ROW_LOCKED: ", password", ", пароль";
    REST: "...and {n} more. The whole list is in the game: main menu, Join a game.",
          "...и ещё {n}. Весь список в игре: главное меню, Присоединиться к игре.";
    NONE: "Nobody has a game open right now.", "Сейчас нет ни одной открытой игры.";
    SILENT: "The game list isn't answering. Try again in a minute.",
            "Список игр не отвечает. Попробуйте через минуту.";
    SLOW: "Too many commands, wait a minute.", "Слишком много команд, подождите минуту.";
    NO_NAME: "(no name)", "(без названия)";
    CODE_COMMAND: "What an error code means", "Что значит код ошибки";
    // The entry of a message's Apps menu, and what it says under that message and to whoever
    // tapped it. The menu words are the game's own.
    BUGS_COMMAND: "Where bugs go", "Куда писать о багах";
    BUGS: "Did you try it without other mods? If it still happens, please report it on GitHub, \
           in chat it gets lost: <https://github.com/VOTV-MP/Multivoid/issues/new/choose>\n\
           In the game, `Settings > Multiplayer: Help > Report a bug` makes a zip to attach.",
          "Пробовали без других модов? Если без них тоже ломается, напишите на GitHub, в чате это \
           потеряется: <https://github.com/VOTV-MP/Multivoid/issues/new/choose>\n\
           В игре `Настройки > Мультиплеер: Справка > Сообщить об ошибке` делает zip, приложите его.";
    // Before the link to the FAQ, over the first line of the answer there. The bot goes by the
    // words of the question and may be wrong.
    IN_THE_FAQ: "This may be in the FAQ:", "Возможно, это есть в FAQ:";
    // Said unasked to whoever asks whether the mod is made with AI.
    AI: "AI is used as a tool here. Most of the code is written with AI tools, Claude and others, \
         and we don't hide it. But it's not \"make multiplayer no mistakes pls\": the ideas and \
         decisions are people's, people test it and send the reports, and it's been more than half \
         a year of work. At the end of the day, it's a mod made by people for people. If you don't \
         like that, that's fine, find something else.",
        "ИИ здесь инструмент. Большая часть кода написана с его помощью, это Claude и другие \
         модели, мы этого не скрываем. Но это не «сделай мультиплеер без ошибок плиз»: идеи и \
         решения за людьми, люди тестируют и присылают репорты, и работают над модом уже больше \
         полугода. В итоге это мод, который люди делают для людей. Если вам не нравится, это \
         нормально, найдите что-нибудь другое.";
    // Said to whoever asks only whether it is vibecoded.
    VIBECODED: "Kinda yes, depends on the definition of vibecoding. But I think what we are doing \
                is called agentic coding, not vibe coding.",
               "Типа да, смотря что называть вайбкодингом. Но я думаю, то, чем мы занимаемся, \
                называется agentic coding, а не вайбкодинг.";
    DONE: "Done.", "Готово.";
    ALREADY: "Somebody already answered that one.", "На это уже ответили.";
    NOT_HERE: "Not here.", "Здесь не нужно.";
    CANNOT_WRITE: "I can't write in this channel.", "Я не могу писать в этом канале.";
    NO_CODE: "There is no code like that. They look like `MV-T01`.",
             "Такого кода нет. Коды выглядят так: `MV-T01`.";
}

#[cfg(test)]
mod tests {
    use super::{Lang, ALL};

    #[test]
    fn no_text_has_an_empty_half() {
        for (name, pair) in ALL {
            assert!(!pair.en.trim().is_empty(), "{name} has no English");
            assert!(!pair.ru.trim().is_empty(), "{name} has no Russian");
        }
    }

    // A placeholder present in one language only would print as braces in the other.
    #[test]
    fn both_halves_fill_the_same_places() {
        for (name, pair) in ALL {
            for place in ["{n}", "{games}", "{people}"] {
                assert_eq!(
                    pair.en.contains(place),
                    pair.ru.contains(place),
                    "{name}: {place}"
                );
            }
        }
    }

    #[test]
    fn only_ru_is_russian() {
        assert_eq!(Lang::from_locale(Some("ru")), Lang::Ru);
        for other in [Some("en-US"), Some("uk"), Some("tlh"), Some(""), None] {
            assert_eq!(Lang::from_locale(other), Lang::En);
        }
    }
}
