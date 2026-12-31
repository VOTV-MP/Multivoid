//! The error codes of the mod with what each means, in both languages, from `codes.tsv` beside
//! the crate: a code, the English and the Russian, parted by tabs. The file is built into the
//! program, and a test holds it to the codes the mod itself can show.

use crate::texts::Pair;

const TABLE: &str = include_str!("../codes.tsv");

/// One code and what it means.
pub struct Row {
    pub code: &'static str,
    pub text: Pair,
}

pub struct CodeTable {
    rows: Vec<Row>,
}

impl CodeTable {
    /// `None` when a line of the file does not have its three fields.
    pub fn built_in() -> Option<Self> {
        Self::parse(TABLE)
    }

    fn parse(table: &'static str) -> Option<Self> {
        let row = |line: &'static str| {
            let mut fields = line.split('\t');
            let row = Row {
                code: fields.next()?,
                text: Pair {
                    en: fields.next()?,
                    ru: fields.next()?,
                },
            };
            fields.next().is_none().then_some(row)
        };
        let rows = table.lines().map(row).collect::<Option<Vec<_>>>()?;
        Some(CodeTable { rows })
    }

    /// The row of a code written as the table writes it, `MV-T01`.
    pub fn get(&self, code: &str) -> Option<&Row> {
        self.rows.iter().find(|row| row.code == code)
    }
}

#[cfg(test)]
mod tests {
    use super::CodeTable;
    use std::collections::BTreeSet;

    /// Where the mod names its codes.
    const MOD: &str = "../../src/votv-coop/src/coop/net/end_reason.cpp";
    const TEXT_MAX: usize = 400;

    fn is_code(text: &str) -> bool {
        matches!(text.as_bytes(), [b'M', b'V', b'-', b'J' | b'H' | b'T', a, b]
            if a.is_ascii_digit() && b.is_ascii_digit())
    }

    #[test]
    fn every_row_is_a_code_once_with_both_texts() {
        let table = CodeTable::built_in().expect("three fields in every row");
        let codes: BTreeSet<&str> = table.rows.iter().map(|row| row.code).collect();
        assert_eq!((table.rows.len(), codes.len()), (88, 88));
        for row in &table.rows {
            assert!(is_code(row.code), "{}", row.code);
            for text in [row.text.en, row.text.ru] {
                assert!(!text.trim().is_empty(), "{}", row.code);
                assert!(text.chars().count() <= TEXT_MAX, "{}", row.code);
            }
        }
    }

    // A code the mod gains fails here until it has its text.
    #[test]
    fn the_codes_are_the_mods_own() {
        let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join(MOD);
        let source = std::fs::read_to_string(path).expect("the mod's source is beside the crate");
        let theirs: BTreeSet<&str> = source
            .split('"')
            .filter(|literal| is_code(literal))
            .collect();
        let table = CodeTable::built_in().expect("three fields in every row");
        let ours: BTreeSet<&str> = table.rows.iter().map(|row| row.code).collect();
        assert_eq!(ours, theirs);
    }

    #[test]
    fn a_row_short_or_long_of_a_field_is_no_table() {
        assert!(CodeTable::parse("MV-J01\ta\tb\n").is_some());
        assert!(CodeTable::parse("MV-J01\ta\n").is_none());
        assert!(CodeTable::parse("MV-J01\ta\tb\tc\n").is_none());
    }
}
