//! The list of open games: what is read from the list server's answer, in which order it is
//! shown, and the answer's text in both languages.

use crate::foreign_text;
use crate::texts::{self, Lang};
use serde::Deserialize;
use serde_json::value::RawValue;
use std::cmp::Reverse;

/// Rows shown at most; the game's own browser has the whole list.
const SHOWN: usize = 15;
/// Discord's limit on one message, counted in UTF-16 units, which never counts short.
const LIMIT: usize = 2000;
/// No lobby of the game is larger; a larger number is not shown as it came.
const MOST_PEOPLE: u64 = 99;

/// One open game: the only four things that are read of it.
#[derive(Debug, PartialEq)]
pub struct Game {
    name: String,
    players: u64,
    seats: u64,
    locked: bool,
}

#[derive(Deserialize)]
struct Answer<'a> {
    #[serde(borrow)]
    lobbies: Vec<&'a RawValue>,
}

#[derive(Deserialize)]
struct Row {
    name: String,
    players_cur: u64,
    players_max: u64,
    locked: bool,
}

/// The games in the list server's answer, or `None` when it is not a list. A row that lacks a
/// field or has a wrong type is skipped; a list with rows of which none can be read is no list,
/// so that a changed format is never told as "nobody plays".
pub fn parse(body: &[u8]) -> Option<Vec<Game>> {
    let answer: Answer = serde_json::from_slice(body).ok()?;
    let games: Vec<Game> = answer
        .lobbies
        .iter()
        .filter_map(|raw| serde_json::from_str::<Row>(raw.get()).ok())
        .map(|row| Game {
            name: row.name,
            players: row.players_cur.min(MOST_PEOPLE),
            seats: row.players_max.min(MOST_PEOPLE),
            locked: row.locked,
        })
        .collect();
    (answer.lobbies.is_empty() || !games.is_empty()).then_some(games)
}

/// The answer to "which games are open".
pub fn render(games: &[Game], lang: Lang) -> String {
    render_within(games, lang, LIMIT)
}

fn render_within(games: &[Game], lang: Lang, limit: usize) -> String {
    if games.is_empty() {
        return texts::NONE.get(lang).to_string();
    }
    let mut order: Vec<&Game> = games.iter().collect();
    order.sort_by(|a, b| {
        (rank(a), Reverse(a.players), &a.name).cmp(&(rank(b), Reverse(b.players), &b.name))
    });
    let people = games
        .iter()
        .fold(0u64, |sum, g| sum.saturating_add(g.players));
    let head = head(games.len(), people, lang);
    let rows: Vec<String> = order.iter().take(SHOWN).map(|g| row(g, lang)).collect();

    // Too long a text loses whole rows from the end, and the last line counts them.
    let mut shown = rows.len();
    loop {
        let mut text = head.clone();
        for line in &rows[..shown] {
            text.push('\n');
            text.push_str(line);
        }
        if games.len() > shown {
            text.push('\n');
            text.push_str(
                &texts::REST
                    .get(lang)
                    .replace("{n}", &(games.len() - shown).to_string()),
            );
        }
        if shown == 0 || text.encode_utf16().count() <= limit {
            return text;
        }
        shown -= 1;
    }
}

/// A game one can walk into comes first, then a full one, then a locked one.
fn rank(game: &Game) -> u8 {
    match (game.locked, game.players >= game.seats) {
        (true, _) => 2,
        (false, true) => 1,
        (false, false) => 0,
    }
}

fn head(games: usize, people: u64, lang: Lang) -> String {
    let games_word = if games == 1 {
        texts::ONE_GAME
    } else {
        texts::MANY_GAMES
    };
    let people_word = if people == 1 {
        texts::ONE_PERSON
    } else {
        texts::MANY_PEOPLE
    };
    texts::HEAD
        .get(lang)
        .replace(
            "{games}",
            &games_word.get(lang).replace("{n}", &games.to_string()),
        )
        .replace(
            "{people}",
            &people_word.get(lang).replace("{n}", &people.to_string()),
        )
}

fn row(game: &Game, lang: Lang) -> String {
    let mut line = format!(
        "- {}, {}/{}",
        foreign_text::clean(&game.name, lang),
        game.players,
        game.seats
    );
    if game.players >= game.seats {
        line.push_str(texts::ROW_FULL.get(lang));
    }
    if game.locked {
        line.push_str(texts::ROW_LOCKED.get(lang));
    }
    line
}

#[cfg(test)]
mod tests {
    use super::{parse, render, render_within, Game, LIMIT};
    use crate::texts::{self, Lang};

    fn game(name: &str, players: u64, seats: u64, locked: bool) -> Game {
        Game {
            name: name.into(),
            players,
            seats,
            locked,
        }
    }

    fn many(n: usize) -> Vec<Game> {
        (0..n)
            .map(|i| game(&format!("g{i:03}"), 1, 4, false))
            .collect()
    }

    fn rows(text: &str) -> Vec<String> {
        text.lines()
            .filter(|l| l.starts_with("- "))
            .map(|l| l.replace(['\u{2068}', '\u{2069}'], ""))
            .collect()
    }

    #[test]
    fn open_then_full_then_locked_each_by_players_then_name() {
        let list = [
            game("locked small", 1, 4, true),
            game("full", 4, 4, false),
            game("open b", 2, 4, false),
            game("locked full", 4, 4, true),
            game("open big", 3, 4, false),
            game("open a", 2, 4, false),
        ];
        assert_eq!(
            rows(&render(&list, Lang::En)),
            [
                "- open big, 3/4",
                "- open a, 2/4",
                "- open b, 2/4",
                "- full, 4/4, full",
                "- locked full, 4/4, full, password",
                "- locked small, 1/4, password",
            ]
        );
        let ru = render(&list, Lang::Ru);
        assert!(rows(&ru)[4].ends_with(&format!("{}{}", texts::ROW_FULL.ru, texts::ROW_LOCKED.ru)));
    }

    #[test]
    fn row_counts_and_the_last_line() {
        assert_eq!(render(&[], Lang::En), texts::NONE.en);
        assert_eq!(render(&[], Lang::Ru), texts::NONE.ru);
        for (n, shown) in [(1, 1), (15, 15), (16, 15), (90, 15)] {
            let text = render(&many(n), Lang::En);
            assert_eq!(rows(&text).len(), shown, "{n} games");
            let rest = texts::REST.en.replace("{n}", &(n - shown).to_string());
            assert_eq!(text.ends_with(&rest), n > shown, "{n} games");
            assert_eq!(text.contains("more."), n > shown, "{n} games");
        }
    }

    #[test]
    fn the_head_counts_games_and_people() {
        let head = |list: &[Game], lang| render(list, lang).lines().next().unwrap().to_string();
        assert_eq!(
            head(&many(1), Lang::En),
            "**1 game open, 1 person playing.**"
        );
        assert_eq!(
            head(&many(90), Lang::En),
            "**90 games open, 90 people playing.**"
        );
        // One wording serves every number in Russian.
        for people in [1u64, 2, 5, 11, 21] {
            let want = texts::HEAD
                .ru
                .replace("{games}", "1")
                .replace("{people}", &people.to_string());
            assert_eq!(head(&[game("a", people, 30, false)], Lang::Ru), want);
        }
    }

    #[test]
    fn a_text_over_the_limit_loses_whole_rows() {
        let worst: Vec<Game> = (0..15)
            .map(|_| game(&"*".repeat(60), 99, 99, true))
            .collect();
        for lang in [Lang::En, Lang::Ru] {
            let whole = render(&worst, lang);
            assert!(whole.encode_utf16().count() <= LIMIT);
            assert_eq!(rows(&whole).len(), 15);

            let cut = render_within(&worst, lang, 600);
            let kept = rows(&cut);
            assert!(cut.encode_utf16().count() <= 600);
            assert!(!kept.is_empty() && kept.len() < 15);
            assert!(kept.iter().all(|r| r == &rows(&whole)[0]), "a row was cut");
            assert!(cut.ends_with(
                &texts::REST
                    .get(lang)
                    .replace("{n}", &(15 - kept.len()).to_string())
            ));
        }
    }

    #[test]
    fn only_the_four_fields_are_read_and_a_bad_row_is_skipped() {
        let body = br#"{"lobbies":[
            {"name":"ok","players_cur":2,"players_max":4,"locked":false,"identity":"x","link":"y"},
            {"name":"no lock","players_cur":2,"players_max":4},
            {"name":"text count","players_cur":"2","players_max":4,"locked":false},
            {"name":"negative","players_cur":-1,"players_max":4,"locked":false},
            7,
            {"name":"huge","players_cur":18446744073709551615,"players_max":500,"locked":true}
        ]}"#;
        assert_eq!(
            parse(body).unwrap(),
            [game("ok", 2, 4, false), game("huge", 99, 99, true)]
        );
    }

    #[test]
    fn what_is_no_list() {
        for body in [
            "",
            "<html>502</html>",
            "[]",
            "{}",
            r#"{"lobbies":null}"#,
            r#"{"lobbies":{}}"#,
            r#"{"error":"rate"}"#,
            r#"{"lobbies":[{"title":"the format changed"}]}"#,
        ] {
            assert_eq!(parse(body.as_bytes()), None, "{body}");
        }
        assert_eq!(parse(br#"{"lobbies":[]}"#), Some(Vec::new()));
    }
}
