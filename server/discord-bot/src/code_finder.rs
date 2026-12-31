//! Error codes in what a person wrote: `MV`, one of J, H, T and two digits as a whole word, in
//! any case, with a dash or a blank between the parts or none. Cyrillic letters that look like
//! the Latin ones count. Nothing is read from a link, a mention or a quoted line.

use crate::code_table::{CodeTable, Row};

/// A message is read up to here.
const READ: usize = 4000;

pub struct Found<'t> {
    /// The known codes in the order written, each once.
    pub codes: Vec<&'t Row>,
    /// The person's own words without those codes, for telling their language.
    pub rest: String,
}

pub fn find<'t>(text: &str, table: &'t CodeTable) -> Found<'t> {
    let chars = own_words(text);
    let mut codes: Vec<&Row> = Vec::new();
    let mut rest = String::new();
    let mut at = 0;
    while at < chars.len() {
        let known =
            code_at(&chars, at).and_then(|(end, code)| table.get(&code).map(|row| (end, row)));
        if let Some((end, row)) = known {
            if !codes.iter().any(|held| held.code == row.code) {
                codes.push(row);
            }
            rest.push(' ');
            at = end;
        } else {
            rest.push(chars[at]);
            at += 1;
        }
    }
    Found { codes, rest }
}

/// The text without the lines that quote somebody else and with a blank in each link's place.
pub fn own_words(text: &str) -> Vec<char> {
    let read: String = text.chars().take(READ).collect();
    let lines: Vec<&str> = read
        .split('\n')
        // This one quotes all that follows it.
        .take_while(|l| !l.starts_with(">>> "))
        .filter(|l| !l.starts_with('>'))
        .collect();
    let chars: Vec<char> = lines.join("\n").chars().collect();
    let mut own = Vec::with_capacity(chars.len());
    let mut at = 0;
    while at < chars.len() {
        if let Some(end) = link_end(&chars, at) {
            own.push(' ');
            at = end;
        } else {
            own.push(chars[at]);
            at += 1;
        }
    }
    own
}

/// Where the link, or Discord's `<...>` form of a channel, a person or an emoji, that starts at
/// `at` ends.
fn link_end(chars: &[char], at: usize) -> Option<usize> {
    if chars[at] == '<' {
        let first = *chars.get(at + 1)?;
        if !(matches!(first, '#' | '@' | ':') || first.is_ascii_alphabetic()) {
            return None;
        }
        let close = chars[at + 2..].iter().position(|&c| c == '>')?;
        return Some(at + 2 + close + 1);
    }
    let host = ["https://", "http://"].iter().find_map(|scheme| {
        let end = at + scheme.len();
        let here = chars.get(at..end)?;
        let same = here
            .iter()
            .zip(scheme.chars())
            .all(|(c, s)| c.eq_ignore_ascii_case(&s));
        same.then_some(end)
    })?;
    let length = chars[host..]
        .iter()
        .position(|c| c.is_whitespace())
        .unwrap_or(chars.len() - host);
    (length > 0).then_some(host + length)
}

fn is_word(c: char) -> bool {
    c.is_alphanumeric() || c == '_'
}

/// The Cyrillic em, te and en, both cases, as the Latin letters they look like.
fn latin(c: char) -> char {
    match c {
        '\u{41c}' | '\u{43c}' => 'M',
        '\u{422}' | '\u{442}' => 'T',
        '\u{41d}' | '\u{43d}' => 'H',
        _ => c,
    }
}

/// A code that starts at `at`: where it ends, and the code as the table writes it.
fn code_at(chars: &[char], at: usize) -> Option<(usize, String)> {
    // Not inside a longer word, a path, a channel's name or a hyphenated one.
    if at > 0 && (is_word(chars[at - 1]) || matches!(chars[at - 1], '/' | '#' | '<' | '-')) {
        return None;
    }
    let letter = |i: usize| chars.get(i).map(|&c| latin(c).to_ascii_uppercase());
    let gap = |i: usize| i + usize::from(matches!(chars.get(i), Some('-' | ' ')));
    let digit = |i: usize| chars.get(i).copied().filter(char::is_ascii_digit);
    if letter(at)? != 'M' || letter(at + 1)? != 'V' {
        return None;
    }
    let at_kind = gap(at + 2);
    let kind = letter(at_kind).filter(|c| matches!(c, 'J' | 'H' | 'T'))?;
    let digits = gap(at_kind + 1);
    let (first, second) = (digit(digits)?, digit(digits + 1)?);
    let end = digits + 2;
    if chars.get(end).is_some_and(|&c| is_word(c)) {
        return None;
    }
    Some((end, format!("MV-{kind}{first}{second}")))
}

#[cfg(test)]
mod tests {
    use super::{find, READ};
    use crate::code_table::CodeTable;

    fn found(text: &str) -> Vec<&'static str> {
        let table = CodeTable::built_in().unwrap();
        find(text, &table)
            .codes
            .iter()
            .map(|row| row.code)
            .collect()
    }

    // The Russian ones are written as escapes: what a look-alike letter is must show.
    #[test]
    fn what_is_read_as_a_code() {
        let cases: &[(&str, &[&str])] = &[
            ("MV-T01", &["MV-T01"]),
            (
                "\u{43f}\u{438}\u{448}\u{435}\u{442} mv-t01 \u{438} \u{432}\u{441}\u{451}",
                &["MV-T01"],
            ),
            ("\u{41c}V-\u{422}01", &["MV-T01"]),
            ("mv t01??", &["MV-T01"]),
            ("MVT01", &["MV-T01"]),
            ("(MV-J08)", &["MV-J08"]),
            (
                "MV-J08, \u{43f}\u{43e}\u{442}\u{43e}\u{43c} MV-T01, \u{43e}\u{43f}\u{44f}\u{442}\u{44c} MV-J08",
                &["MV-J08", "MV-T01"],
            ),
            ("mv-\u{43f}\u{440}\u{438}\u{43c}\u{435}\u{440}", &[]),
            ("mv-example", &[]),
            ("mv-faq", &[]),
            ("\u{441}\u{43c}\u{43e}\u{442}\u{440}\u{438} mv-error-codes", &[]),
            ("MV-T99", &[]),
            ("MV-T011", &[]),
            ("MV-X01", &[]),
            ("xmv-t01", &[]),
            ("https://a.b/MV-T01", &[]),
            ("<#123> mv-general", &[]),
            ("> MV-T01\n\u{443} \u{43c}\u{435}\u{43d}\u{44f} \u{442}\u{43e}\u{436}\u{435}", &[]),
            (">>> a log\nMV-T01", &[]),
            ("mv j", &[]),
            ("mv 01", &[]),
            ("mv-h", &[]),
            ("mv-h264", &[]),
            ("mv h26 codec", &["MV-H26"]),
            ("move-t01", &[]),
            ("`MV-H18`", &["MV-H18"]),
            ("**MV-T05**", &["MV-T05"]),
            ("error MV-J20.", &["MV-J20"]),
        ];
        assert_eq!(cases.len(), 28);
        for (text, codes) in cases {
            assert_eq!(found(text), *codes, "{text:?}");
        }
    }

    #[test]
    fn the_rest_is_the_persons_own_words_without_the_codes() {
        let table = CodeTable::built_in().unwrap();
        let rest = |text| find(text, &table).rest.trim().to_string();
        assert_eq!(rest("MV-T01"), "");
        assert_eq!(rest("MV-T01 https://a.b/c <@5>"), "");
        assert_eq!(rest("> quoted words\nMV-T01 help"), "help");
        assert_eq!(rest("MV-T99"), "MV-T99", "an unknown one stays");
    }

    #[test]
    fn only_the_first_of_a_long_message_is_read() {
        let inside = format!("{} MV-T01", " ".repeat(READ - 7));
        assert_eq!(found(&inside), ["MV-T01"]);
        let outside = format!("{} MV-T01", " ".repeat(READ));
        assert!(found(&outside).is_empty());
    }
}
