//! A stranger's lobby name made harmless before the bot says it: one short line of visible
//! characters that cannot mention, link, format or turn the text around it.

use crate::texts::{self, Lang};

const MAX_CHARS: usize = 40;
/// Words Discord turns into links with no scheme written. A blank after the dot stops it.
const LINK_WORDS: [&str; 4] = ["discord.gg", "discord.com", "discordapp.com", "www."];

/// The name as it may be shown. A name with nothing visible in it reads as "no name".
pub fn clean(name: &str, lang: Lang) -> String {
    let line = one_line(name);
    if line.is_empty() {
        return texts::NO_NAME.get(lang).to_string();
    }
    let line = unlink(&cut(line));
    // The isolate pair keeps a right-to-left name from reordering the numbers after it.
    let mut out = String::from('\u{2068}');
    for c in line.chars() {
        if c.is_ascii_punctuation() {
            out.push('\\');
        }
        out.push(c);
    }
    out.push('\u{2069}');
    out
}

/// Blanks of every kind joined into one and trimmed, invisible characters out, and at most one
/// combining mark on a character.
fn one_line(name: &str) -> String {
    let mut out = String::new();
    let mut blank_owed = false;
    let mut can_mark = false;
    for c in name.chars() {
        if c.is_whitespace() || c.is_control() {
            blank_owed = !out.is_empty();
            can_mark = false;
        } else if hidden(c) {
            continue;
        } else if combining(c) {
            if can_mark {
                out.push(c);
                can_mark = false;
            }
        } else {
            if blank_owed {
                out.push(' ');
                blank_owed = false;
            }
            out.push(c);
            can_mark = true;
        }
    }
    out
}

/// Invisible, direction-changing, filler, private-use and oversized characters.
fn hidden(c: char) -> bool {
    matches!(c,
        '\u{00AD}' | '\u{034F}' | '\u{061C}' | '\u{115F}' | '\u{1160}' | '\u{180B}'..='\u{180F}'
        | '\u{200B}'..='\u{200F}' | '\u{202A}'..='\u{202E}' | '\u{2060}'..='\u{206F}' | '\u{2800}'
        | '\u{3164}' | '\u{E000}'..='\u{F8FF}' | '\u{FDFA}' | '\u{FDFB}' | '\u{FE00}'..='\u{FE0F}'
        | '\u{FEFF}' | '\u{FFA0}' | '\u{FFF9}'..='\u{FFFB}' | '\u{12000}'..='\u{1254F}'
        | '\u{E0000}'..='\u{E0FFF}' | '\u{F0000}'..='\u{10FFFF}')
}

fn combining(c: char) -> bool {
    matches!(c,
        '\u{0300}'..='\u{036F}' | '\u{0483}'..='\u{0489}' | '\u{1AB0}'..='\u{1AFF}'
        | '\u{1DC0}'..='\u{1DFF}' | '\u{20D0}'..='\u{20FF}' | '\u{FE20}'..='\u{FE2F}')
}

/// At most `MAX_CHARS` characters, the last an ellipsis when something was cut.
fn cut(line: String) -> String {
    if line.chars().count() <= MAX_CHARS {
        return line;
    }
    let mut out: String = line.chars().take(MAX_CHARS - 1).collect();
    out.push('…');
    out
}

fn unlink(line: &str) -> String {
    let mut out = line.replace("://", ": //");
    // ASCII lowering keeps every byte offset.
    let lower = out.to_ascii_lowercase();
    let mut blanks: Vec<usize> = LINK_WORDS
        .iter()
        .flat_map(|word| {
            let after_dot = word.find('.').map_or(word.len(), |dot| dot + 1);
            lower.match_indices(word).map(move |(at, _)| at + after_dot)
        })
        .collect();
    blanks.sort_unstable();
    blanks.dedup();
    for at in blanks.into_iter().rev() {
        out.insert(at, ' ');
    }
    out
}

#[cfg(test)]
mod tests {
    use super::clean;
    use crate::texts::{self, Lang};

    /// The cleaned name without the isolate pair around it.
    fn shown(name: &str) -> String {
        let out = clean(name, Lang::En);
        let inner = out
            .strip_prefix('\u{2068}')
            .and_then(|s| s.strip_suffix('\u{2069}'));
        inner.map(str::to_string).unwrap_or(out)
    }

    #[test]
    fn exact_outputs() {
        for (name, want) in [
            ("# Hi", r"\# Hi"),
            ("[free](https://x.y)", r"\[free\]\(https\: \/\/x\.y\)"),
            ("<@123>", r"\<\@123\>"),
            ("discord.gg/abc", r"discord\. gg\/abc"),
            ("1. x", r"1\. x"),
        ] {
            assert_eq!(shown(name), want, "{name}");
        }
    }

    #[test]
    fn every_markup_character_is_escaped() {
        for c in r"\*_~|>#-[]()<@:`".chars() {
            assert_eq!(shown(&format!("a{c}b")), format!("a\\{c}b"));
        }
    }

    #[test]
    fn mentions_and_links_are_broken() {
        assert_eq!(shown("@everyone"), r"\@everyone");
        assert_eq!(shown("<@&7>"), r"\<\@\&7\>");
        assert_eq!(shown("WWW.a.b"), r"WWW\. a\.b");
        assert_eq!(shown("Discord.Com/x"), r"Discord\. Com\/x");
        assert_eq!(shown("discordapp.com"), r"discordapp\. com");
        assert_eq!(shown("steam://x"), r"steam\: \/\/x");
    }

    #[test]
    fn invisible_and_turning_characters_go() {
        assert_eq!(
            shown("a\u{202E}b\u{2066}c\u{200B}d\u{FEFF}e\u{E0041}f\u{E000}"),
            "abcdef"
        );
        assert_eq!(shown("  a \n\t\u{3000} b  "), "a b");
        assert_eq!(shown("a \u{200B} b"), "a b");
        assert_eq!(shown("a\u{FDFD}\u{12000}b"), "a\u{FDFD}b");
    }

    #[test]
    fn one_combining_mark_on_a_character() {
        assert_eq!(shown("e\u{0301}\u{0301}\u{0301}x"), "e\u{0301}x");
        assert_eq!(shown("\u{0301}a \u{0301}b"), "a b");
    }

    #[test]
    fn nothing_visible_reads_as_no_name() {
        for empty in ["", "   \n ", "\u{200B}\u{2800}\u{3164}", "\u{0301}"] {
            assert_eq!(clean(empty, Lang::En), texts::NO_NAME.en, "{empty:?}");
            assert_eq!(clean(empty, Lang::Ru), texts::NO_NAME.ru, "{empty:?}");
        }
    }

    #[test]
    fn long_names_are_cut_on_a_character_edge() {
        assert_eq!(shown(&"a".repeat(40)), "a".repeat(40));
        assert_eq!(shown(&"a".repeat(41)), format!("{}…", "a".repeat(39)));
        let pizza = "\u{1F355}";
        assert_eq!(shown(&pizza.repeat(50)), format!("{}…", pizza.repeat(39)));
        // Cyrillic, two bytes a letter.
        assert_eq!(
            shown(&"\u{0436}".repeat(41)),
            format!("{}…", "\u{0436}".repeat(39))
        );
    }
}
